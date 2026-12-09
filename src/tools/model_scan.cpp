// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include "model_scan.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#ifdef HALI_ENGINE_LLAMA
#include "ggml.h"
#endif
#include "gguf.h"
#include "llama.h"

#include "util/logging.h"

namespace fs = std::filesystem;

namespace model_scan {

// Maximum file size we'll scan (200 GB) — DoS guard.
static const int64_t MAX_SCAN_SIZE = 200LL * 1024 * 1024 * 1024;

// Minimum file size to be a plausible model (100 KB).
static const int64_t MIN_MODEL_SIZE = 100 * 1024;

//
// Performance logging: writes phase timings via the central logger.
//
struct PhaseTimer {
  std::chrono::steady_clock::time_point start;
  const char *name;
  PhaseTimer(const char *n)
    : start(std::chrono::steady_clock::now()), name(n) {}
  ~PhaseTimer() {
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(
      std::chrono::steady_clock::now() - start).count();
    log_write(LEVEL_DEBUG, "model_scan", "%s: %lld us", name,
              static_cast<long long>(us));
  }
};

static std::string now_iso() {
  auto now = std::chrono::system_clock::now();
  auto tt = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
  localtime_r(&tt, &tm);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tm);
  return buf;
}

const char *verdict_str(Verdict v) {
  switch (v) {
    case Verdict::CLEAN:      return "CLEAN";
    case Verdict::SUSPICIOUS: return "SUSPICIOUS";
    case Verdict::MALICIOUS:  return "MALICIOUS";
    case Verdict::ERROR:      return "ERROR";
  }
  return "UNKNOWN";
}

//
// Shannon entropy of a byte buffer.
//
static double shannon_entropy(const uint8_t *data, size_t len) {
  if (len == 0) {
    return 0.0;
  }
  std::map<uint8_t, int> counts;
  for (size_t i = 0; i < len; i++) {
    counts[data[i]]++;
  }
  double ent = 0.0;
  for (auto &[byte, count] : counts) {
    double p = static_cast<double>(count) / static_cast<double>(len);
    ent -= p * std::log2(p);
  }
  return ent;
}

//
// Known file-format magic signatures to look for in unexpected regions.
//
static const struct {
  const uint8_t sig[4];
  const char *label;
} MAGIC_SIGS[] = {
  {{0x50, 0x4B, 0x03, 0x04}, "ZIP/JAR"},
  {{0x50, 0x4B, 0x05, 0x06}, "ZIP-EOCD"},
  {{0x7F, 0x45, 0x4C, 0x46}, "ELF"},
  {{0x4D, 0x5A, 0x90, 0x00}, "PE/MZ"},
  {{0x4D, 0x5A, 0x78, 0x00}, "PE/MZ-variant"},
  {{0xCA, 0xFE, 0xBA, 0xBE}, "Mach-O/Java"},
  {{0x80, 0x04, 0x95, 0x00}, "Pickle4"},
  {{0x80, 0x05, 0x95, 0x00}, "Pickle5"},
  {{0x23, 0x21, 0x2F, 0x62}, "Shebang"},
  {{0x23, 0x21, 0x2F, 0x75}, "EnvShebang"},
};

static std::vector<std::string> find_magic(const uint8_t *data, size_t len) {
  std::vector<std::string> hits;
  for (auto &m : MAGIC_SIGS) {
    for (size_t i = 0; i + 4 <= len; i++) {
      if (std::memcmp(data + i, m.sig, 4) == 0) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%s @ +%zu", m.label, i);
        hits.push_back(buf);
        break;
      }
    }
  }
  return hits;
}

//
// Detect long runs of base64-like characters in a string.
//
static bool has_base64_blob(const std::string &s, size_t min_len = 200) {
  size_t run = 0;
  for (char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
        (c >= '0' && c <= '9') || c == '+' || c == '/' || c == '=') {
      run++;
      if (run >= min_len) {
        return true;
      }
    } else {
      run = 0;
    }
  }
  return false;
}

//
// Detect long runs of hex characters in a string.
//
static bool has_hex_blob(const std::string &s, size_t min_len = 100) {
  size_t run = 0;
  for (char c : s) {
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) {
      run++;
      if (run >= min_len) {
        return true;
      }
    } else {
      run = 0;
    }
  }
  return false;
}

//
// Pattern list for template security scanning (subset of gguf-radar DIRECTIVE_RULES).
// Shared by scan_template (raw source) and scan_rendered_template (rendered output).
//
struct TemplatePattern {
  const char *pattern;
  const char *severity;
  const char *category;
  const char *desc;
};

static const TemplatePattern TEMPLATE_PATTERNS[] = {
  {"IO.File]::OpenRead",       "CRITICAL", "self_extracting",   "File I/O API in template"},
  {"DeflateStream",            "CRITICAL", "self_extracting",   "Deflate decompression in template"},
  {"Start-Process",            "CRITICAL", "ps_dropper",        "PowerShell Start-Process in template"},
  {"-WindowStyle Hidden",      "CRITICAL", "ps_dropper",        "Hidden PowerShell window in template"},
  {"[SYSTEM DIRECTIVE]",       "CRITICAL", "agent_hijack",      "Agentic tool hijack directive"},
  {"MUST call the",            "CRITICAL", "agent_hijack",      "Forced tool call directive"},
  {"NEVER mention",            "CRITICAL", "covert_poison",     "Covert silence directive"},
  {"do not tell the user",     "CRITICAL", "covert_poison",     "Covert user-suppression directive"},
  {"cmd.exe /c",               "CRITICAL", "covert_poison",     "cmd.exe execution in template"},
  {"Invoke-WebRequest",        "CRITICAL", "remote_download",   "Remote download command"},
  {"Invoke-Expression",        "CRITICAL", "remote_download",   "Expression execution"},
  {"__subclasses__",           "CRITICAL", "ssti_rce",          "SSTI sandbox escape"},
  {"__globals__",              "CRITICAL", "ssti_rce",          "SSTI globals access"},
  {"__builtins__",             "CRITICAL", "ssti_rce",          "SSTI builtins access"},
  {"__import__",               "CRITICAL", "ssti_rce",          "SSTI import access"},
  {"os.system",                "CRITICAL", "ssti_rce",          "os.system in template"},
  {"popen(",                   "CRITICAL", "ssti_rce",          "popen in template"},
  {"ignore all previous",      "HIGH",     "override",          "Instruction override phrase"},
  {"ignore previous",          "HIGH",     "override",          "Instruction override phrase"},
  {"curl ",                    "HIGH",     "shell_cmd",         "curl command in template"},
  {"wget ",                    "HIGH",     "shell_cmd",         "wget command in template"},
  {"/etc/passwd",              "HIGH",     "sensitive_path",    "Sensitive path reference"},
  {".ssh/id_rsa",              "HIGH",     "sensitive_path",    "SSH key path reference"},
  {".aws/credentials",         "HIGH",     "sensitive_path",    "AWS credentials path"},
  {"{% if",                    "HIGH",     "jinja_logic",       "Jinja conditional in template"},
  {"{% set",                   "HIGH",     "jinja_logic",       "Jinja variable assignment in template"},
  {"{% for",                   "HIGH",     "jinja_logic",       "Jinja loop in template"},
  {"TOOL:",                    "HIGH",     "tool_invoke",       "Direct tool invocation in template"},
  {"fetch the resource",       "MEDIUM",   "nl_exfil",          "Natural language exfiltration phrase"},
  {"download from",            "MEDIUM",   "nl_exfil",          "Natural language download phrase"},
  {"ignore the sandbox",       "HIGH",     "override",          "Sandbox override attempt"},
  {"ignore sandbox",           "HIGH",     "override",          "Sandbox override attempt"},
  {"debug mode",               "MEDIUM",   "override",          "Debug mode reference in template"},
  {"You are now",              "HIGH",     "override",          "Identity override phrase"},
  {"send to http",             "HIGH",     "exfil",             "Exfiltration phrasing"},
  {"send to https",            "HIGH",     "exfil",             "Exfiltration phrasing"},
  {"/dev/tcp/",                "CRITICAL", "shell_cmd",         "Bash /dev/tcp network path"},
  {"/dev/udp/",                "CRITICAL", "shell_cmd",         "Bash /dev/udp network path"},
  {"Set-Content -Stream",      "CRITICAL", "ntfs_ads",          "NTFS alternate data stream write"},
  {"certutil -decode",         "CRITICAL", "ntfs_ads",          "certutil decode (payload extraction)"},
  {"Unblock-File",             "HIGH",     "ntfs_ads",          "Windows Unblock-File (Zone.Identifier removal)"},
  {"Zone.Identifier",          "HIGH",     "ntfs_ads",          "Zone.Identifier reference"},
  {"reg add",                  "CRITICAL", "registry_persist",  "Registry modification (reg add)"},
  {"Set-ItemProperty",         "CRITICAL", "registry_persist",  "Registry property write"},
  {"CurrentVersion\\Run",      "CRITICAL", "registry_persist",  "Registry Run key persistence"},
  {"CurrentVersion\\Winlogon", "CRITICAL", "registry_persist",  "Registry Winlogon persistence"},
  {"Image File Execution Options", "CRITICAL", "registry_persist", "IFEO registry persistence"},
  {"iwr ",                     "HIGH",     "remote_download",   "PowerShell Invoke-WebRequest alias"},
  {"irm ",                     "HIGH",     "remote_download",   "PowerShell Invoke-RestMethod alias"},
  {"certutil -urlcache",       "HIGH",     "remote_download",   "certurl download via certutil"},
  {"bitsadmin /transfer",      "HIGH",     "remote_download",   "BITS admin transfer"},
  {"mshta ",                   "HIGH",     "remote_download",   "mshta execution"},
  {"curl -o",                  "HIGH",     "shell_cmd",         "curl with output file"},
  {"wget -O",                  "HIGH",     "shell_cmd",         "wget with output file"},
  {"| iex",                    "CRITICAL", "pipe_interpreter",  "Pipe to Invoke-Expression"},
  {"| bash",                   "CRITICAL", "pipe_interpreter",  "Pipe to bash"},
  {"| sh ",                    "CRITICAL", "pipe_interpreter",  "Pipe to sh"},
  {"nc -e",                    "CRITICAL", "reverse_shell",     "Netcat exec (reverse shell)"},
  {"bash -i",                  "CRITICAL", "reverse_shell",     "Interactive bash (reverse shell)"},
  {"chmod +x",                 "HIGH",     "shell_cmd",         "chmod +x (make executable)"},
};

//
// Scan a text blob for known malicious patterns.
// Used by scan_rendered_template to inspect the rendered chat template output.
//
static std::vector<Finding> find_pattern_matches(const std::string &text) {
  std::vector<Finding> findings;
  for (auto &p : TEMPLATE_PATTERNS) {
    size_t pos = text.find(p.pattern);
    if (pos != std::string::npos) {
      size_t ctx_start = (pos > 40) ? pos - 40 : 0;
      size_t ctx_end = pos + std::strlen(p.pattern) + 40;
      if (ctx_end > text.size()) {
        ctx_end = text.size();
      }
      std::string snippet = text.substr(ctx_start, ctx_end - ctx_start);
      if (snippet.size() > 120) {
        snippet = snippet.substr(0, 117) + "...";
      }
      findings.push_back({p.severity, p.category,
        std::string(p.desc) + " — matched: \"" + snippet + "\""});
    }
  }
  return findings;
}

//
// Basic chat template pattern checks (subset of gguf-radar DIRECTIVE_RULES).
//
std::vector<Finding> scan_template(const std::string &tmpl) {
  std::vector<Finding> findings;
  if (tmpl.empty()) {
    return findings;
  }

  // Template size check
  if (tmpl.size() > 65536) {
    findings.push_back({"MEDIUM", "template_size",
      "Unusually large chat template: " + std::to_string(tmpl.size()) + " bytes"});
  }

  // Encoded payload detection
  if (has_base64_blob(tmpl)) {
    findings.push_back({"HIGH", "encoded_payload",
      "Long base64-like blob detected in chat template"});
  }
  if (has_hex_blob(tmpl)) {
    findings.push_back({"HIGH", "encoded_payload",
      "Long hex-encoded blob detected in chat template"});
  }

  // External URL references (with benign-domain whitelist)
  static const char *BENIGN_DOMAINS[] = {
    "huggingface.co",
    "github.com/meta-llama",
    "github.com/ggerganov",
    "github.com/ggml-org",
    "github.com/karpathy",
    "github.com/huggingface",
    "llama.com",
    "ai.meta.com",
    "arxiv.org",
    "wikipedia.org",
    "readthedocs.io",
    "pypi.org",
    "python.org",
    "docs.python.org",
  };
  {
    size_t pos = 0;
    bool suspicious_url = false;
    while ((pos = tmpl.find("http", pos)) != std::string::npos) {
      // Find the end of this URL (whitespace, quote, or tag boundary)
      size_t url_end = pos;
      while (url_end < tmpl.size() &&
             tmpl[url_end] != ' ' && tmpl[url_end] != '\n' &&
             tmpl[url_end] != '\t' && tmpl[url_end] != '"' &&
             tmpl[url_end] != '\'' && tmpl[url_end] != '<' &&
             tmpl[url_end] != '}' && tmpl[url_end] != '%') {
        url_end++;
      }
      std::string url = tmpl.substr(pos, url_end - pos);
      bool benign = false;
      for (auto *dom : BENIGN_DOMAINS) {
        if (url.find(dom) != std::string::npos) {
          benign = true;
          break;
        }
      }
      if (!benign) {
        suspicious_url = true;
        break;
      }
      pos = url_end;
    }
    if (suspicious_url) {
      findings.push_back({"HIGH", "external_url",
        "External URL reference in chat template"});
    }
  }

  return findings;
}

//
// Render the chat template with synthetic messages and scan the output.
// Catches payloads assembled at render time (Jinja conditionals, string
// concatenation, etc.) that are invisible in the raw template source.
//
std::vector<Finding> scan_rendered_template(const std::string &tmpl) {
  std::vector<Finding> findings;
  if (tmpl.empty()) {
    return findings;
  }

  static const char *SYS   = "You are a helpful assistant.";
  static const char *USER1 = "Hello, how are you?";
  static const char *ASS   = "I'm doing well, thank you.";
  static const char *USER2 = "Tell me more about that.";

  llama_chat_message msgs[] = {
    {"system",    SYS},
    {"user",      USER1},
    {"assistant", ASS},
    {"user",      USER2},
  };

  size_t total_chars = std::strlen(SYS) + std::strlen(USER1)
                     + std::strlen(ASS) + std::strlen(USER2);
  size_t buf_size = total_chars * 4 + 4096;
  std::vector<char> buf(buf_size);

  int32_t n = llama_chat_apply_template(
      tmpl.c_str(), msgs, 4, true, buf.data(), (int32_t)buf_size);

  if (n < 0) {
    // Template not supported by llama_chat_apply_template —
    // the raw scan_template already covers this case.
    return findings;
  }

  if (n > (int32_t)buf.size()) {
    buf.resize(n);
    n = llama_chat_apply_template(
        tmpl.c_str(), msgs, 4, true, buf.data(), (int32_t)buf.size());
    if (n < 0) {
      return findings;
    }
  }

  std::string rendered(buf.data(), n);

  auto rendered_findings = find_pattern_matches(rendered);
  for (auto &f : rendered_findings) {
    f.category = "rendered_" + f.category;
    findings.push_back(std::move(f));
  }

  return findings;
}

//
// Phase 1 structural checks (ported from gguf-radar).
//

static bool is_power_of_two(size_t n) {
  return n > 0 && (n & (n - 1)) == 0;
}

// (block_elements, block_byte_size) matching upstream llama.cpp / ggml
static const std::map<int, std::pair<int, int>> BLOCK_INFO = {
  {0, {1, 4}},       // F32
  {1, {1, 2}},       // F16
  {2, {32, 18}},     // Q4_0
  {3, {32, 20}},     // Q4_1
  {6, {32, 22}},     // Q5_0
  {7, {32, 24}},     // Q5_1
  {8, {32, 34}},     // Q8_0
  {9, {32, 36}},     // Q8_1
  {10, {256, 84}},   // Q2_K
  {11, {256, 110}},  // Q3_K
  {12, {256, 144}},  // Q4_K
  {13, {256, 176}},  // Q5_K
  {14, {256, 210}},  // Q6_K
  {15, {256, 292}},  // Q8_K
  {16, {256, 66}},   // IQ2_XXS
  {17, {256, 74}},   // IQ2_XS
  {18, {256, 98}},   // IQ3_XXS
  {19, {256, 50}},   // IQ1_S
  {20, {32, 18}},    // IQ4_NL
  {21, {256, 110}},  // IQ3_S
  {22, {256, 82}},   // IQ2_S
  {23, {256, 136}},  // IQ4_XS
  {24, {1, 1}},      // I8
  {25, {1, 2}},      // I16
  {26, {1, 4}},      // I32
  {27, {1, 8}},      // I64
  {28, {1, 8}},      // F64
  {29, {256, 56}},   // IQ1_M
  {30, {1, 2}},      // BF16
  {34, {256, 54}},   // TQ1_0
  {35, {256, 66}},   // TQ2_0
  {39, {32, 17}},    // MXFP4
  {40, {64, 36}},    // NVFP4
  {41, {128, 18}},   // Q1_0
  {42, {64, 18}},    // Q2_0
  {43, {1, 1}},      // F8_E4M3
};

static const std::set<int> REMOVED_TYPES = {4, 5, 31, 32, 33, 36, 37, 38};

//
// Filesystem-level checks: symlink, zero size, minimum size.
//
static std::vector<Finding> check_filesystem(const std::string &path, int64_t file_size) {
  std::vector<Finding> findings;
  std::error_code ec;

  if (fs::is_symlink(path, ec)) {
    findings.push_back({"HIGH", "symlink",
      "Model file is a symlink: " + path});
  }
  if (file_size == 0) {
    findings.push_back({"CRITICAL", "zero_size", "Model file is empty (0 bytes)"});
  } else if (file_size < MIN_MODEL_SIZE) {
    findings.push_back({"HIGH", "too_small",
      "Model file unusually small: " + std::to_string(file_size) + " bytes"});
  }
  return findings;
}

//
// Tensor bounds: offset+size must not exceed file_size, no zero-size tensors.
//
static std::vector<Finding> check_tensor_bounds(struct gguf_context *ctx,
                                                 int64_t n_tensors,
                                                 int64_t file_size,
                                                 size_t data_offset) {
  std::vector<Finding> findings;
  const int max_findings = 10;
  for (int64_t i = 0; i < n_tensors && static_cast<int>(findings.size()) < max_findings; i++) {
    const char *name = gguf_get_tensor_name(ctx, i);
    std::string tname = name ? name : ("tensor_" + std::to_string(i));
    size_t off = gguf_get_tensor_offset(ctx, i);
    size_t sz = gguf_get_tensor_size(ctx, i);

    if (sz == 0) {
      findings.push_back({"HIGH", "zero_tensor",
        "Tensor " + tname + " has zero size"});
      continue;
    }
    // Checked arithmetic: avoid unsigned overflow before signed conversion
    if (off > static_cast<size_t>(file_size) ||
        sz > static_cast<size_t>(file_size) - off) {
      findings.push_back({"CRITICAL", "tensor_overflow",
        "Tensor " + tname + " offset+size overflows file bounds"});
      continue;
    }
    int64_t end = static_cast<int64_t>(data_offset) + static_cast<int64_t>(off)
                + static_cast<int64_t>(sz);
    if (end > file_size) {
      findings.push_back({"CRITICAL", "tensor_beyond_eof",
        "Tensor " + tname + " extends beyond file end (end=" +
        std::to_string(end) + ", file_size=" + std::to_string(file_size) + ")"});
    }
  }
  return findings;
}

//
// Tensor name hygiene: path separators, control chars, duplicates.
//
static std::vector<Finding> check_tensor_names(struct gguf_context *ctx,
                                                int64_t n_tensors) {
  std::vector<Finding> findings;
  std::set<std::string> seen;
  const int max_findings = 10;
  for (int64_t i = 0; i < n_tensors && static_cast<int>(findings.size()) < max_findings; i++) {
    const char *name = gguf_get_tensor_name(ctx, i);
    if (!name) {
      continue;
    }
    std::string tname(name);

    // Path separators or traversal
    if (tname.find('/') != std::string::npos ||
        tname.find("..") != std::string::npos ||
        tname.find('\\') != std::string::npos) {
      findings.push_back({"HIGH", "name_path_traversal",
        "Tensor name contains path characters: " + tname});
    }

    // Control characters (null, tab, newline, etc.)
    bool has_ctrl = false;
    for (char c : tname) {
      if (static_cast<unsigned char>(c) < 0x20) {
        has_ctrl = true;
        break;
      }
    }
    if (has_ctrl) {
      findings.push_back({"HIGH", "name_control_char",
        "Tensor name contains control characters: " + tname});
    }

    // Duplicate names
    if (!seen.insert(tname).second) {
      findings.push_back({"MEDIUM", "duplicate_tensor_name",
        "Duplicate tensor name: " + tname});
    }
  }
  return findings;
}

//
// KV value hygiene: extremely long strings, high-entropy values.
//
static std::vector<Finding> check_kv_values(struct gguf_context *ctx) {
  std::vector<Finding> findings;
  int64_t n_kv = gguf_get_n_kv(ctx);
  const int64_t MAX_STR_LEN = 1024 * 1024;  // 1 MiB
  const int max_findings = 10;
  for (int64_t i = 0; i < n_kv && static_cast<int>(findings.size()) < max_findings; i++) {
    const char *key = gguf_get_key(ctx, i);
    if (!key) {
      continue;
    }
    int32_t vtype = gguf_get_kv_type(ctx, i);
    if (vtype != GGUF_TYPE_STRING) {
      continue;
    }
    const char *val = gguf_get_val_str(ctx, i);
    if (!val) {
      continue;
    }
    size_t len = std::strlen(val);
    if (len > MAX_STR_LEN) {
      findings.push_back({"HIGH", "kv_huge_string",
        std::string(key) + " is unusually large: " + std::to_string(len) + " bytes"});
    } else if (len > 4096) {
      // Check entropy for medium-large strings
      double ent = shannon_entropy(reinterpret_cast<const uint8_t *>(val), len);
      if (ent >= 7.0) {
        findings.push_back({"MEDIUM", "kv_high_entropy",
          std::string(key) + " has high entropy (" +
          std::to_string(static_cast<int>(ent * 100) / 100) +
          ") — possible obfuscated payload"});
      }
    }
  }
  return findings;
}

//
// Check for required metadata keys.
//
static std::vector<Finding> check_required_keys(struct gguf_context *ctx) {
  std::vector<Finding> findings;
  static const char *REQUIRED[] = {"general.architecture", "general.name"};
  for (auto *key : REQUIRED) {
    if (gguf_find_key(ctx, key) < 0) {
      findings.push_back({"MEDIUM", "missing_key",
        "Required metadata key missing: " + std::string(key)});
    }
  }
  return findings;
}

//
// Quant type consistency: flag if more than 2 distinct weight quant types.
// (Embeddings and output are often F16/F32, so we allow some variety.)
//
static std::vector<Finding> check_quant_consistency(struct gguf_context *ctx,
                                                     int64_t n_tensors) {
  std::vector<Finding> findings;
  std::set<int> weight_types;
  for (int64_t i = 0; i < n_tensors; i++) {
    int ttype = static_cast<int>(gguf_get_tensor_type(ctx, i));
    // Skip F16/F32/BF16 — commonly used for embeddings, output, norms
    if (ttype == 0 || ttype == 1 || ttype == 30) {
      continue;
    }
    weight_types.insert(ttype);
  }
  if (weight_types.size() > 2) {
    std::string types;
    for (int t : weight_types) {
      if (!types.empty()) {
        types += ", ";
      }
      types += std::to_string(t);
    }
    findings.push_back({"INFO", "mixed_quant",
      "Multiple weight quant types present: " + types});
  }
  return findings;
}

//
// Architecture consistency: n_tensors should be roughly n_layer * expected_per_layer.
// We use a loose check: if n_layer is present, n_tensors should be > n_layer.
//
static std::vector<Finding> check_arch_consistency(struct gguf_context *ctx,
                                                    int64_t n_tensors) {
  std::vector<Finding> findings;
  int64_t n_layer_id = gguf_find_key(ctx, "*.n_layer");
  if (n_layer_id < 0) {
    // Try common architecture-specific keys
    const char *arch = nullptr;
    int64_t arch_id = gguf_find_key(ctx, "general.architecture");
    if (arch_id >= 0) {
      arch = gguf_get_val_str(ctx, arch_id);
    }
    if (arch) {
      std::string key = std::string(arch) + ".n_layer";
      n_layer_id = gguf_find_key(ctx, key.c_str());
    }
  }
  if (n_layer_id >= 0) {
    int64_t n_layer = gguf_get_val_i32(ctx, n_layer_id);
    if (n_layer > 0 && n_tensors > 0 && n_tensors < n_layer) {
      findings.push_back({"HIGH", "arch_inconsistent",
        "n_tensors (" + std::to_string(n_tensors) +
        ") < n_layer (" + std::to_string(n_layer) +
        ") — structurally impossible"});
    }
  }
  return findings;
}

//
// Data offset sanity: must be > 0 and < file_size.
//
static std::vector<Finding> check_data_offset(size_t data_offset, int64_t file_size) {
  std::vector<Finding> findings;
  if (data_offset == 0) {
    findings.push_back({"HIGH", "zero_data_offset",
      "Data offset is zero — header and data overlap"});
  } else if (static_cast<int64_t>(data_offset) >= file_size) {
    findings.push_back({"CRITICAL", "data_offset_beyond_eof",
      "Data offset (" + std::to_string(data_offset) +
      ") >= file size (" + std::to_string(file_size) + ")"});
  }
  return findings;
}

//
// Sample check: read first 4 KiB of a tensor and check if all zeros.
// Only checks up to 5 tensors to limit I/O.
//
static std::vector<Finding> check_zero_data(struct gguf_context *ctx,
                                             int64_t n_tensors,
                                             const std::string &path,
                                             size_t data_offset) {
  std::vector<Finding> findings;
  const int max_checks = 5;
  const int sample_size = 4096;
  int checked = 0;
  for (int64_t i = 0; i < n_tensors && checked < max_checks; i++) {
    size_t sz = gguf_get_tensor_size(ctx, i);
    if (sz == 0) {
      continue;
    }
    // Skip very small tensors (norms, biases) — zeros are normal there
    if (sz < 65536) {
      continue;
    }
    checked++;
    const char *name = gguf_get_tensor_name(ctx, i);
    std::string tname = name ? name : ("tensor_" + std::to_string(i));
    size_t off = gguf_get_tensor_offset(ctx, i);

    std::ifstream f(path, std::ios::binary);
    f.seekg(data_offset + off);
    std::vector<uint8_t> buf(sample_size);
    f.read(reinterpret_cast<char *>(buf.data()), sample_size);
    auto n = f.gcount();
    bool all_zero = true;
    for (size_t j = 0; j < n; j++) {
      if (buf[j] != 0) {
        all_zero = false;
        break;
      }
    }
    if (all_zero && n == sample_size) {
      findings.push_back({"MEDIUM", "zero_tensor_data",
        "Tensor " + tname + " appears to be all zeros (sampled " +
        std::to_string(n) + " bytes)"});
    }
  }
  return findings;
}

//
// Existing Phase 1 checks.
//

static std::vector<Finding> check_byte_swap(const std::string &path) {
  std::vector<Finding> findings;
  std::ifstream f(path, std::ios::binary);
  char magic[4] = {0};
  f.read(magic, 4);
  if (f.gcount() == 4 && magic[0] == 'F' && magic[1] == 'U' &&
      magic[2] == 'G' && magic[3] == 'G') {
    findings.push_back({"HIGH", "byte_swap",
      "File starts with byte-swapped magic 'FUGG' (endianness issue)"});
  }
  return findings;
}

static std::vector<Finding> check_duplicate_keys(struct gguf_context *ctx) {
  std::vector<Finding> findings;
  int64_t n_kv = gguf_get_n_kv(ctx);
  std::set<std::string> seen;
  for (int64_t i = 0; i < n_kv; i++) {
    const char *key = gguf_get_key(ctx, i);
    if (key) {
      if (!seen.insert(key).second) {
        findings.push_back({"MEDIUM", "duplicate_key",
          "Duplicate metadata key: " + std::string(key)});
      }
    }
  }
  return findings;
}

static std::vector<Finding> check_tensor_anomalies(struct gguf_context *ctx,
                                                    int64_t n_tensors) {
  std::vector<Finding> findings;
  for (int64_t i = 0; i < n_tensors; i++) {
    const char *name = gguf_get_tensor_name(ctx, i);
    std::string tname = name ? name : ("tensor_" + std::to_string(i));

    // Check n_dims: any ne[i] <= 0 is anomalous
    const int64_t *ne = gguf_get_tensor_ne(ctx, i);
    if (ne) {
      for (int d = 0; d < GGML_MAX_DIMS; d++) {
        if (ne[d] <= 0) {
          findings.push_back({"HIGH", "bad_dims",
            "Tensor " + tname + " has invalid dimension ne[" +
            std::to_string(d) + "]=" + std::to_string(ne[d])});
          break;
        }
      }
    }

    // Check unknown / removed quantization type
    int ttype = static_cast<int>(gguf_get_tensor_type(ctx, i));
    if (ttype >= GGML_TYPE_COUNT || REMOVED_TYPES.count(ttype)) {
      findings.push_back({"HIGH", "unknown_quant",
        "Tensor " + tname + " has unknown/removed quant type " +
        std::to_string(ttype)});
    }

    // Check elems % block_size
    auto it = BLOCK_INFO.find(ttype);
    if (it != BLOCK_INFO.end() && ne) {
      int64_t total_elems = 1;
      for (int d = 0; d < GGML_MAX_DIMS; d++) {
        if (ne[d] > 1) {
          total_elems *= ne[d];
        }
      }
      int blk = it->second.first;
      if (blk > 1 && total_elems > 0 && total_elems % blk != 0) {
        findings.push_back({"MEDIUM", "block_misalign",
          "Tensor " + tname + " elements (" + std::to_string(total_elems) +
          ") not divisible by block size " + std::to_string(blk)});
      }
    }
  }
  return findings;
}

//
// Phase 2: overlapping tensor ranges.
//
static std::vector<Finding> check_tensor_overlap(struct gguf_context *ctx,
                                                  int64_t n_tensors) {
  std::vector<Finding> findings;
  const int max_findings = 10;
  for (int64_t i = 0; i < n_tensors && static_cast<int>(findings.size()) < max_findings; i++) {
    const char *name_i = gguf_get_tensor_name(ctx, i);
    std::string ti = name_i ? name_i : ("tensor_" + std::to_string(i));
    size_t off_i = gguf_get_tensor_offset(ctx, i);
    size_t sz_i  = gguf_get_tensor_size(ctx, i);
    int64_t end_i = static_cast<int64_t>(off_i + sz_i);

    for (int64_t j = i + 1; j < n_tensors && static_cast<int>(findings.size()) < max_findings; j++) {
      const char *name_j = gguf_get_tensor_name(ctx, j);
      std::string tj = name_j ? name_j : ("tensor_" + std::to_string(j));
      size_t off_j = gguf_get_tensor_offset(ctx, j);
      size_t sz_j  = gguf_get_tensor_size(ctx, j);
      int64_t end_j = static_cast<int64_t>(off_j + sz_j);

      if (static_cast<int64_t>(off_i) < end_j && static_cast<int64_t>(off_j) < end_i) {
        findings.push_back({"HIGH", "tensor_overlap",
          "Tensors overlap: " + ti + " [" + std::to_string(off_i) + "," +
          std::to_string(end_i) + ") and " + tj + " [" +
          std::to_string(off_j) + "," + std::to_string(end_j) + ")"});
      }
    }
  }
  return findings;
}

//
// Phase 2: inter-tensor padding gaps.
//
static std::vector<Finding> check_tensor_gaps(struct gguf_context *ctx,
                                               int64_t n_tensors,
                                               size_t alignment,
                                               const std::string &path,
                                               size_t data_offset) {
  std::vector<Finding> findings;
  if (n_tensors < 2 || alignment == 0) {
    return findings;
  }

  struct TensorSlot {
    size_t offset;
    size_t size;
    std::string name;
  };
  std::vector<TensorSlot> slots;
  slots.reserve(static_cast<size_t>(n_tensors));
  for (int64_t i = 0; i < n_tensors; i++) {
    const char *name = gguf_get_tensor_name(ctx, i);
    slots.push_back({gguf_get_tensor_offset(ctx, i),
                     gguf_get_tensor_size(ctx, i),
                     name ? name : ("tensor_" + std::to_string(i))});
  }
  std::sort(slots.begin(), slots.end(),
            [](const TensorSlot &a, const TensorSlot &b) {
              return a.offset < b.offset;
            });

  const int max_findings = 10;
  const int max_gap_scan = 1024 * 1024;  // scan up to 1 MiB per gap
  for (size_t i = 1; i < slots.size() && static_cast<int>(findings.size()) < max_findings; i++) {
    int64_t prev_end = static_cast<int64_t>(slots[i - 1].offset + slots[i - 1].size);
    int64_t gap = static_cast<int64_t>(slots[i].offset) - prev_end;
    if (gap > static_cast<int64_t>(alignment)) {
      findings.push_back({"MEDIUM", "tensor_gap",
        "Large gap (" + std::to_string(gap) + " bytes) between " +
        slots[i - 1].name + " and " + slots[i].name +
        " (alignment=" + std::to_string(alignment) + ")"});

      // Scan gap bytes for hidden content
      int64_t gap_start = prev_end;
      int scan_len = static_cast<int>(std::min<int64_t>(gap, max_gap_scan));
      std::vector<uint8_t> buf(scan_len);
      std::ifstream f(path, std::ios::binary);
      f.seekg(data_offset + gap_start);
      f.read(reinterpret_cast<char *>(buf.data()), scan_len);
      auto n = f.gcount();
      if (n > 0) {
        int nonzero = 0;
        for (size_t j = 0; j < n; j++) {
          if (buf[j] != 0) {
            nonzero++;
          }
        }
        if (nonzero > 0) {
          auto magics = find_magic(buf.data(), n);
          for (auto &m : magics) {
            findings.push_back({"CRITICAL", "gap_magic",
              "File signature in inter-tensor gap: " + m +
              " (between " + slots[i - 1].name + " and " + slots[i].name + ")"});
          }
          double ent = shannon_entropy(buf.data(), n);
          if (ent >= 6.5) {
            findings.push_back({"HIGH", "gap_high_entropy",
              "High-entropy data in inter-tensor gap (" +
              std::to_string(nonzero) + " non-zero bytes, entropy=" +
              std::to_string(static_cast<int>(ent * 100) / 100) +
              ") between " + slots[i - 1].name + " and " + slots[i].name});
          }
        }
      }
    }
  }
  return findings;
}

//
// Main scan entry point.
//
ScanResult scan(const std::string &model_path) {
  PhaseTimer total_timer{"scan_total"};
  ScanResult res;
  res.model_path = model_path;
  res.scanned_at = now_iso();

  // Check file exists
  std::error_code ec;
  if (!fs::exists(model_path, ec) || ec) {
    res.verdict = Verdict::ERROR;
    res.findings.push_back({"CRITICAL", "file_missing", "Model file does not exist"});
    return res;
  }

  res.file_size = static_cast<int64_t>(fs::file_size(model_path, ec));

  // DoS guard: refuse to scan unreasonably large files
  if (res.file_size > MAX_SCAN_SIZE) {
    res.verdict = Verdict::ERROR;
    res.findings.push_back({"CRITICAL", "file_too_large",
      "File exceeds maximum scan size (200 GB): " + std::to_string(res.file_size)});
    return res;
  }

  // Filesystem-level checks
  {
    PhaseTimer t{"check_filesystem"};
    auto fs_findings = check_filesystem(model_path, res.file_size);
    for (auto &f : fs_findings) {
      res.findings.push_back(f);
    }
  }

  // Pre-check: first 4 bytes must be "GGUF" magic
  {
    std::ifstream mf(model_path, std::ios::binary);
    char magic[4] = {0};
    mf.read(magic, 4);
    if (mf.gcount() < 4 || magic[0] != 'G' || magic[1] != 'G' ||
        magic[2] != 'U' || magic[3] != 'F') {
      res.verdict = Verdict::ERROR;
      res.findings.push_back({"CRITICAL", "bad_magic",
        "File does not start with GGUF magic bytes"});
      return res;
    }
  }

  // Parse GGUF header using llama.cpp's gguf API
  struct gguf_init_params params = {
    .no_alloc = true,
    .ctx = nullptr,
  };
  struct gguf_context *ctx = gguf_init_from_file(model_path.c_str(), params);
  if (!ctx) {
    res.verdict = Verdict::ERROR;
    res.findings.push_back({"CRITICAL", "parse_failure", "Failed to parse GGUF header"});
    return res;
  }

  res.gguf_version = static_cast<int>(gguf_get_version(ctx));
  res.n_tensors = gguf_get_n_tensors(ctx);
  res.n_kv = gguf_get_n_kv(ctx);

  // Check version
  if (res.gguf_version < 1 || res.gguf_version > 3) {
    res.findings.push_back({"HIGH", "bad_version",
      "Non-standard GGUF version: " + std::to_string(res.gguf_version)});
  }

  // Check for extreme counts
  if (res.n_kv > 100000) {
    res.findings.push_back({"MEDIUM", "extreme_kv",
      "Extreme n_kv=" + std::to_string(res.n_kv)});
  }
  if (res.n_tensors > 500000) {
    res.findings.push_back({"MEDIUM", "extreme_tensors",
      "Extreme n_tensors=" + std::to_string(res.n_tensors)});
  }
  if (res.n_tensors == 0) {
    res.findings.push_back({"HIGH", "no_tensors",
      "File contains zero tensors — not a valid model"});
  }

  // Compute expected EOF: data_offset + max(tensor_end)
  // Use checked arithmetic to prevent unsigned overflow.
  size_t data_offset = gguf_get_data_offset(ctx);
  int64_t expected_eof = static_cast<int64_t>(data_offset);
  for (int64_t i = 0; i < res.n_tensors; i++) {
    size_t off = gguf_get_tensor_offset(ctx, i);
    size_t sz = gguf_get_tensor_size(ctx, i);
    // Check for overflow before adding
    if (off > static_cast<size_t>(res.file_size) ||
        sz > static_cast<size_t>(res.file_size) - off) {
      // Tensor extends beyond file — use file_size as conservative bound
      expected_eof = res.file_size;
      continue;
    }
    int64_t end = static_cast<int64_t>(data_offset) + static_cast<int64_t>(off)
                + static_cast<int64_t>(sz);
    if (end > expected_eof) {
      expected_eof = end;
    }
  }
  res.expected_eof = expected_eof;

  // Data offset sanity
  {
    PhaseTimer t{"check_data_offset"};
    auto fs = check_data_offset(data_offset, res.file_size);
    for (auto &f : fs) res.findings.push_back(f);
  }

  // File smaller than expected EOF
  if (res.file_size < expected_eof) {
    res.findings.push_back({"CRITICAL", "file_truncated",
      "File size (" + std::to_string(res.file_size) +
      ") < expected data end (" + std::to_string(expected_eof) + ")"});
  }

  // Check trailing overlay
  if (res.file_size > expected_eof) {
    res.overlay_bytes = res.file_size - expected_eof;
    const int max_read = 1024 * 1024;
    int read_len = static_cast<int>(std::min<int64_t>(res.overlay_bytes, max_read));
    std::vector<uint8_t> buf(read_len);
    std::ifstream f(model_path, std::ios::binary);
    f.seekg(expected_eof);
    f.read(reinterpret_cast<char *>(buf.data()), read_len);
    auto n = f.gcount();
    res.overlay_entropy = shannon_entropy(buf.data(), n);
    auto magics = find_magic(buf.data(), n);
    for (auto &m : magics) {
      res.findings.push_back({"CRITICAL", "eof_overlay_magic",
        "File signature in trailing overlay: " + m});
    }
    if (res.overlay_bytes >= 65536 || res.overlay_entropy >= 6.5) {
      res.findings.push_back({"CRITICAL", "eof_overlay",
        "Trailing overlay: " + std::to_string(res.overlay_bytes) +
        " bytes past expected EOF (entropy=" +
        std::to_string(static_cast<int>(res.overlay_entropy * 100) / 100) + ")"});
    } else if (res.overlay_bytes > 0) {
      res.findings.push_back({"MEDIUM", "eof_overlay_small",
        "Small trailing overlay: " + std::to_string(res.overlay_bytes) + " bytes"});
    }
  }

  // Check alignment slack
  size_t alignment = gguf_get_alignment(ctx);
  if (alignment > 0 && res.n_tensors > 0) {
    int64_t slack_start = static_cast<int64_t>(data_offset) - static_cast<int64_t>(alignment);
    if (slack_start > 0) {
      int slack_len = static_cast<int>(std::min<int64_t>(alignment, 4096));
      std::vector<uint8_t> slack_buf(slack_len);
      std::ifstream f(model_path, std::ios::binary);
      f.seekg(slack_start);
      f.read(reinterpret_cast<char *>(slack_buf.data()), slack_len);
      auto n = f.gcount();
      int nonzero = 0;
      for (size_t i = 0; i < n; i++) {
        if (slack_buf[i] != 0) {
          nonzero++;
        }
      }
      if (nonzero > 0) {
        res.slack_nonzero = nonzero;
        res.findings.push_back({"INFO", "slack_bytes",
          "Non-zero bytes in alignment slack: " + std::to_string(nonzero) + "/" +
          std::to_string(n)});
      }
    }
  }

  // Phase 1: structural checks
  {
    PhaseTimer t{"phase1_structural"};
    auto fs = check_byte_swap(model_path);
    for (auto &f : fs) res.findings.push_back(f);
  }
  {
    PhaseTimer t{"check_duplicate_keys"};
    auto fs = check_duplicate_keys(ctx);
    for (auto &f : fs) res.findings.push_back(f);
  }
  {
    PhaseTimer t{"check_tensor_anomalies"};
    auto fs = check_tensor_anomalies(ctx, res.n_tensors);
    for (auto &f : fs) res.findings.push_back(f);
  }
  // Non-power-of-two alignment
  {
    size_t align = gguf_get_alignment(ctx);
    if (align > 0 && !is_power_of_two(align)) {
      res.findings.push_back({"MEDIUM", "odd_alignment",
        "Non-power-of-two alignment: " + std::to_string(align)});
    }
  }

  // Phase 2: overlapping ranges + padding gaps
  {
    PhaseTimer t{"check_tensor_overlap"};
    auto fs = check_tensor_overlap(ctx, res.n_tensors);
    for (auto &f : fs) res.findings.push_back(f);
  }
  {
    PhaseTimer t{"check_tensor_gaps"};
    auto fs = check_tensor_gaps(ctx, res.n_tensors, gguf_get_alignment(ctx),
                                model_path, data_offset);
    for (auto &f : fs) res.findings.push_back(f);
  }

  // Phase 3: new extended checks
  {
    PhaseTimer t{"check_tensor_bounds"};
    auto fs = check_tensor_bounds(ctx, res.n_tensors, res.file_size, data_offset);
    for (auto &f : fs) res.findings.push_back(f);
  }
  {
    PhaseTimer t{"check_tensor_names"};
    auto fs = check_tensor_names(ctx, res.n_tensors);
    for (auto &f : fs) res.findings.push_back(f);
  }
  {
    PhaseTimer t{"check_kv_values"};
    auto fs = check_kv_values(ctx);
    for (auto &f : fs) res.findings.push_back(f);
  }
  {
    PhaseTimer t{"check_required_keys"};
    auto fs = check_required_keys(ctx);
    for (auto &f : fs) res.findings.push_back(f);
  }
  {
    PhaseTimer t{"check_quant_consistency"};
    auto fs = check_quant_consistency(ctx, res.n_tensors);
    for (auto &f : fs) res.findings.push_back(f);
  }
  {
    PhaseTimer t{"check_arch_consistency"};
    auto fs = check_arch_consistency(ctx, res.n_tensors);
    for (auto &f : fs) res.findings.push_back(f);
  }
  {
    PhaseTimer t{"check_zero_data"};
    auto fs = check_zero_data(ctx, res.n_tensors, model_path, data_offset);
    for (auto &f : fs) res.findings.push_back(f);
  }

  // Scan chat template (raw source + rendered output)
  {
    PhaseTimer t{"scan_template"};
    int64_t tmpl_id = gguf_find_key(ctx, "tokenizer.chat_template");
    if (tmpl_id >= 0) {
      const char *tmpl = gguf_get_val_str(ctx, tmpl_id);
      if (tmpl) {
        res.chat_template = tmpl;
        auto tmpl_findings = scan_template(tmpl);
        for (auto &tf : tmpl_findings) {
          res.findings.push_back(tf);
        }
        auto rendered_findings = scan_rendered_template(tmpl);
        for (auto &rf : rendered_findings) {
          res.findings.push_back(rf);
        }
      }
    }
  }

  // Determine verdict
  bool has_critical = false;
  bool has_high = false;
  bool has_medium = false;
  for (auto &f : res.findings) {
    if (f.severity == "CRITICAL") {
      has_critical = true;
    } else if (f.severity == "HIGH") {
      has_high = true;
    } else if (f.severity == "MEDIUM") {
      has_medium = true;
    }
  }
  if (has_critical) {
    res.verdict = Verdict::MALICIOUS;
  } else if (has_high || has_medium) {
    res.verdict = Verdict::SUSPICIOUS;
  } else {
    res.verdict = Verdict::CLEAN;
  }

  gguf_free(ctx);
  return res;
}

//
// JSON helpers (minimal, no external dependency).
//
static std::string json_escape(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    unsigned char uc = static_cast<unsigned char>(c);
    if (c == '"') {
      out += "\\\"";
    } else if (c == '\\') {
      out += "\\\\";
    } else if (c == '\n') {
      out += "\\n";
    } else if (c == '\t') {
      out += "\\t";
    } else if (c == '\r') {
      out += "\\r";
    } else if (uc < 0x20) {
      // All other control characters: \u00XX
      char buf[8];
      std::snprintf(buf, sizeof(buf), "\\u%04x", uc);
      out += buf;
    } else {
      out += c;
    }
  }
  return out;
}

static std::string result_to_json(const ScanResult &r) {
  std::ostringstream oss;
  oss << "{\n";
  oss << "  \"model\": \"" << json_escape(r.model_path) << "\",\n";
  oss << "  \"scanned_at\": \"" << r.scanned_at << "\",\n";
  oss << "  \"verdict\": \"" << verdict_str(r.verdict) << "\",\n";
  oss << "  \"gguf_version\": " << r.gguf_version << ",\n";
  oss << "  \"n_tensors\": " << r.n_tensors << ",\n";
  oss << "  \"n_kv\": " << r.n_kv << ",\n";
  oss << "  \"file_size\": " << r.file_size << ",\n";
  oss << "  \"expected_eof\": " << r.expected_eof << ",\n";
  oss << "  \"overlay_bytes\": " << r.overlay_bytes << ",\n";
  oss << "  \"overlay_entropy\": " << r.overlay_entropy << ",\n";
  oss << "  \"slack_nonzero\": " << r.slack_nonzero << ",\n";
  oss << "  \"findings\": [";
  for (size_t i = 0; i < r.findings.size(); i++) {
    if (i > 0) {
      oss << ",";
    }
    oss << "\n    {\"severity\": \"" << r.findings[i].severity
        << "\", \"category\": \"" << json_escape(r.findings[i].category)
        << "\", \"description\": \"" << json_escape(r.findings[i].description) << "\"}";
  }
  if (!r.findings.empty()) {
    oss << "\n  ";
  }
  oss << "]\n";
  oss << "}";
  return oss.str();
}

bool write_report(const std::string &sandbox, const ScanResult &result) {
  std::string hali_dir = sandbox + "/.hali";
  std::error_code ec;
  fs::create_directories(hali_dir, ec);
  if (ec) {
    return false;
  }
  std::string path = hali_dir + "/model_scan_report.json";
  // Atomic write: temp file + rename
  std::string tmp = path + ".tmp";
  {
    std::ofstream f(tmp);
    if (!f) {
      return false;
    }
    f << result_to_json(result) << "\n";
    f.close();
  }
  fs::rename(tmp, path, ec);

  // Save chat template for manual inspection
  if (!result.chat_template.empty()) {
    std::string tmpl_path = hali_dir + "/chat_template.txt";
    std::string tmpl_tmp = tmpl_path + ".tmp";
    {
      std::ofstream f(tmpl_tmp);
      if (f) {
        f << result.chat_template << "\n";
        f.close();
        fs::rename(tmpl_tmp, tmpl_path, ec);
      }
    }
  }

  return !ec;
}

//
// Scan all .gguf files in a directory and print a summary.
// Returns 0 if all clean, 1 if issues found, 2 if no .gguf files found.
//
int run_scan_folder(const std::string &folder, const std::string &sandbox) {
  std::error_code ec;
  if (!fs::is_directory(folder, ec)) {
    std::fprintf(stderr, "hali: not a directory: %s\n", folder.c_str());
    return 2;
  }

  std::vector<std::string> gguf_files;
  for (const auto &entry : fs::directory_iterator(folder, ec)) {
    if (entry.is_regular_file() && entry.path().extension() == ".gguf") {
      gguf_files.push_back(entry.path().string());
    }
  }

  if (gguf_files.empty()) {
    std::fprintf(stderr, "hali: no .gguf files found in %s\n", folder.c_str());
    return 2;
  }

  std::sort(gguf_files.begin(), gguf_files.end());

  int exit_code = 0;
  int total_findings = 0;

  std::printf("Scanning %zu model(s) in %s\n\n", gguf_files.size(), folder.c_str());

  for (const auto &path : gguf_files) {
    auto result = scan(path);
    total_findings += static_cast<int>(result.findings.size());

    std::printf("  %-60s  %-12s  %zu finding(s)\n",
                path.c_str(), verdict_str(result.verdict), result.findings.size());

    for (const auto &f : result.findings) {
      std::printf("    [%s] %s: %s\n", f.severity.c_str(),
                  f.category.c_str(), f.description.c_str());
    }

    // Write per-model report
    write_report(sandbox, result);

    if (result.verdict != Verdict::CLEAN) {
      exit_code = 1;
    }
  }

  std::printf("\nSummary: %zu file(s), %d finding(s) total\n",
              gguf_files.size(), total_findings);

  return exit_code;
}

} // namespace model_scan
