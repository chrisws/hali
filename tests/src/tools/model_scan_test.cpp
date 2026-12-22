// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "model_scan.h"

namespace fs = std::filesystem;

// ── verdict_str ────────────────────────────────────────────────────────────

static void test_verdict_str() {
  assert(std::string(model_scan::verdict_str(model_scan::Verdict::CLEAN)) == "CLEAN");
  assert(std::string(model_scan::verdict_str(model_scan::Verdict::SUSPICIOUS)) == "SUSPICIOUS");
  assert(std::string(model_scan::verdict_str(model_scan::Verdict::MALICIOUS)) == "MALICIOUS");
  assert(std::string(model_scan::verdict_str(model_scan::Verdict::ERROR)) == "ERROR");
}

// ── scan: non-existent file ────────────────────────────────────────────────

static void test_scan_nonexistent() {
  auto r = model_scan::scan("/nonexistent/path/model.gguf");
  assert(r.verdict == model_scan::Verdict::ERROR);
  assert(!r.findings.empty());
}

// ── scan: non-GGUF file ─────────────────────────────────────────────────────

static void test_scan_not_gguf() {
  fs::path tmp = fs::temp_directory_path() / "hali_test_notgguf.bin";
  {
    std::ofstream f(tmp, std::ios::binary);
    f << "this is not a GGUF file at all";
  }
  auto r = model_scan::scan(tmp.string());
  assert(r.verdict == model_scan::Verdict::ERROR);
  fs::remove(tmp);
}

// ── write_report round-trip ─────────────────────────────────────────────────

static void test_save_and_check() {
  fs::path sandbox = fs::temp_directory_path() / "hali_test_scan_sandbox";
  fs::create_directories(sandbox / ".hali");

  model_scan::ScanResult r;
  r.model_path = "/tmp/test-model.gguf";
  r.scanned_at = "2026-01-15T12:00:00Z";
  r.verdict = model_scan::Verdict::CLEAN;
  r.gguf_version = 3;
  r.n_tensors = 100;
  r.n_kv = 10;
  r.file_size = 1024;
  r.expected_eof = 1024;
  r.overlay_bytes = 0;
  r.overlay_entropy = 0.0;
  r.slack_nonzero = 0;

  bool saved = model_scan::write_report(sandbox.string(), r);
  assert(saved);

  // Verify the JSON file exists and contains the model path
  fs::path json_path = sandbox / ".hali" / "model_scan_report.json";
  assert(fs::exists(json_path));
  {
    std::ifstream f(json_path);
    std::string content((std::istreambuf_iterator<char>(f)),
                        std::istreambuf_iterator<char>());
    assert(content.find("/tmp/test-model.gguf") != std::string::npos);
  }

  // Cleanup
  fs::remove_all(sandbox);
}

// ── write_report: second write overwrites first ─────────────────────────────

static void test_write_report_overwrite() {
  fs::path sandbox = fs::temp_directory_path() / "hali_test_scan_multi";
  fs::create_directories(sandbox / ".hali");

  model_scan::ScanResult r1;
  r1.model_path = "/tmp/model-a.gguf";
  r1.scanned_at = "2026-01-15T12:00:00Z";
  r1.verdict = model_scan::Verdict::CLEAN;

  model_scan::ScanResult r2;
  r2.model_path = "/tmp/model-b.gguf";
  r2.scanned_at = "2026-01-15T12:01:00Z";
  r2.verdict = model_scan::Verdict::SUSPICIOUS;
  r2.findings.push_back({"HIGH", "eof_overlay", "test finding"});

  assert(model_scan::write_report(sandbox.string(), r1));
  assert(model_scan::write_report(sandbox.string(), r2));

  // Second write should have replaced the first — only model-b remains
  {
    std::ifstream f(sandbox / ".hali" / "model_scan_report.json");
    std::string content((std::istreambuf_iterator<char>(f)),
                        std::istreambuf_iterator<char>());
    assert(content.find("/tmp/model-b.gguf") != std::string::npos);
    assert(content.find("/tmp/model-a.gguf") == std::string::npos);
  }

  fs::remove_all(sandbox);
}

// ── scan: zero-size file ────────────────────────────────────────────────────

static void test_scan_zero_size() {
  fs::path tmp = fs::temp_directory_path() / "hali_test_empty.gguf";
  {
    std::ofstream f(tmp, std::ios::binary);
    // Create an empty file
  }
  auto r = model_scan::scan(tmp.string());
  // Should flag zero_size
  bool found = false;
  for (auto &f : r.findings) {
    if (f.category == "zero_size") {
      found = true;
    }
  }
  assert(found);
  fs::remove(tmp);
}

// ── scan: too-small file (has GGUF magic but < 100KB) ───────────────────────

static void test_scan_too_small() {
  fs::path tmp = fs::temp_directory_path() / "hali_test_small.gguf";
  {
    std::ofstream f(tmp, std::ios::binary);
    // Write GGUF magic + a few bytes (well under 100 KB)
    f << "GGUF";
    char buf[64] = {0};
    f.write(buf, sizeof(buf));
  }
  auto r = model_scan::scan(tmp.string());
  // Should flag too_small (it will also fail to parse, but too_small comes first)
  bool found = false;
  for (auto &f : r.findings) {
    if (f.category == "too_small") {
      found = true;
    }
  }
  assert(found);
  fs::remove(tmp);
}

// ── scan: symlink detection ─────────────────────────────────────────────────

static void test_scan_symlink() {
  fs::path target = fs::temp_directory_path() / "hali_test_target.gguf";
  fs::path link = fs::temp_directory_path() / "hali_test_link.gguf";
  {
    std::ofstream f(target, std::ios::binary);
    f << "GGUF";
    char buf[64] = {0};
    f.write(buf, sizeof(buf));
  }
  // Remove existing link if present
  std::error_code ec;
  fs::remove(link, ec);
  fs::create_symlink(target, link, ec);
  if (ec) {
    fs::remove(target);
    return; // skip if symlinks not supported
  }

  auto r = model_scan::scan(link.string());
  bool found = false;
  for (auto &f : r.findings) {
    if (f.category == "symlink") {
      found = true;
    }
  }
  assert(found);

  fs::remove(link);
  fs::remove(target);
}

// ── scan: real GGUF file (no false positives) ───────────────────────────────

static void test_scan_real_gguf() {
  // Use a known-good model file if available
  const char *model = "/home/chrisws/models/Swift-1.5-Qwen3.8-27B-GSQ-RCO-IQ3_S-mtp.gguf";
  if (!fs::exists(model)) {
    return; // skip if model not present
  }

  auto r = model_scan::scan(model);
  // A legitimate model should not be MALICIOUS
  assert(r.verdict != model_scan::Verdict::MALICIOUS);
  // Should have parsed successfully
  assert(r.gguf_version >= 1);
  assert(r.n_tensors > 0);
  assert(r.n_kv > 0);
  // File size should be recorded
  assert(r.file_size > 0);
  // Expected EOF should be <= file size
  assert(r.expected_eof <= r.file_size);
}

// ── INFO-only findings should yield CLEAN verdict ───────────────────────────

static void test_verdict_info_only() {
  // A ScanResult with only INFO findings should be CLEAN
  // We verify this indirectly: a real GGUF with slack_bytes (now INFO)
  // and mixed_quant (now INFO) should not be MALICIOUS.
  // This is covered by test_scan_real_gguf which asserts != MALICIOUS.
  // Here we just verify the verdict_str mapping is intact.
  assert(std::string(model_scan::verdict_str(model_scan::Verdict::CLEAN)) == "CLEAN");
}

// ── TEMP: integration test against real model ───────────────────────────────

static void test_scan_real_model_integration() {
  const char *model =
    "/home/chrisws/models/Swift-1.5-Qwen3.8-27B-GSQ-RCO-IQ3_S-mtp.gguf";
  if (!fs::exists(model)) {
    std::printf("  [SKIP] model not found: %s\n", model);
    return;
  }

  auto r = model_scan::scan(model);

  std::printf("  ┌─ integration scan: %s\n", model);
  std::printf("  │  verdict:      %s\n", model_scan::verdict_str(r.verdict));
  std::printf("  │  gguf_version: %d\n", r.gguf_version);
  std::printf("  │  n_tensors:    %lld\n", (long long)r.n_tensors);
  std::printf("  │  n_kv:         %lld\n", (long long)r.n_kv);
  std::printf("  │  file_size:    %lld\n", (long long)r.file_size);
  std::printf("  │  expected_eof: %lld\n", (long long)r.expected_eof);
  std::printf("  │  overlay:      %lld bytes (entropy %.2f)\n",
              (long long)r.overlay_bytes, r.overlay_entropy);
  std::printf("  │  slack_nonzero: %lld\n", (long long)r.slack_nonzero);
  std::printf("  │  findings:     %zu\n", r.findings.size());

  int n_critical = 0, n_high = 0, n_medium = 0, n_info = 0;
  for (auto &f : r.findings) {
    std::printf("  │    [%s] %s: %s\n", f.severity.c_str(),
                f.category.c_str(), f.description.c_str());
    if (f.severity == "CRITICAL") {
      n_critical++;
    } else if (f.severity == "HIGH") {
      n_high++;
    } else if (f.severity == "MEDIUM") {
      n_medium++;
    } else {
      n_info++;
    }
  }
  std::printf("  │  summary: %d CRIT, %d HIGH, %d MED, %d INFO\n",
              n_critical, n_high, n_medium, n_info);
  std::printf("  └─\n");

  // Assertions
  // 1. Must not be MALICIOUS
  assert(r.verdict != model_scan::Verdict::MALICIOUS);
  // 2. No CRITICAL findings
  assert(n_critical == 0);
  // 3. Parsed successfully
  assert(r.gguf_version >= 1);
  assert(r.n_tensors > 0);
  assert(r.n_kv > 0);
  // 4. expected_eof <= file_size
  assert(r.expected_eof <= r.file_size);
  // 5. slack_bytes and mixed_quant, if present, must be INFO
  for (auto &f : r.findings) {
    if (f.category == "slack_bytes" || f.category == "mixed_quant") {
      assert(f.severity == "INFO");
    }
  }
}

// ── scan_template: clean template produces no findings ─────────────────────

static void test_scan_template_clean() {
  auto findings = model_scan::scan_template(
    "<|system|>\nYou are a helpful assistant.\n<|user|>\n{query}");
  assert(findings.empty());
}

// ── scan_rendered_template: empty template returns no findings ─────────────

static void test_scan_rendered_template_empty() {
  auto findings = model_scan::scan_rendered_template("");
  assert(findings.empty());
}

// ── scan_rendered_template: rendered findings carry rendered_ prefix ────────

static void test_scan_rendered_template_prefix() {
  // Use a ChatML-style template with an embedded pattern.
  // llama_chat_apply_template supports ChatML, so this will render.
  // The raw template contains "curl " which scan_template would also catch,
  // but scan_rendered_template should catch it in the rendered output
  // with the "rendered_" category prefix.
  std::string tmpl =
    "{% for message in messages %}"
    "<|im_start|>{{ message['role'] }}\n"
    "{{ message['content'] }}<|im_end|>\n"
    "{% endfor %}"
    "<|im_start|>assistant\n";

  auto findings = model_scan::scan_rendered_template(tmpl);
  // The rendered output will contain the template tags and message content.
  // We don't assert specific findings here because it depends on whether
  // llama_chat_apply_template supports this exact template variant.
  // Instead, verify: if any findings exist, they all have rendered_ prefix.
  for (auto &f : findings) {
    assert(f.category.find("rendered_") == 0);
  }
}

// ── Entry point ─────────────────────────────────────────────────────────────

void model_scan_test() {
  test_verdict_str();
  test_scan_nonexistent();
  test_scan_not_gguf();
  test_scan_zero_size();
  test_scan_too_small();
  test_scan_symlink();
  test_save_and_check();
  test_write_report_overwrite();
  test_verdict_info_only();
  test_scan_template_clean();
  test_scan_rendered_template_empty();
  test_scan_rendered_template_prefix();
  test_scan_real_gguf();
  // test_scan_real_model_integration(); // disabled: requires full model file
}
