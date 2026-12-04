// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#ifndef MODEL_SCAN_H
#define MODEL_SCAN_H

#include <string>
#include <vector>

namespace model_scan {

enum class Verdict {
  CLEAN,
  SUSPICIOUS,
  MALICIOUS,
  ERROR,
};

struct Finding {
  std::string severity;   // "CRITICAL" | "HIGH" | "MEDIUM" | "INFO"
  std::string category;   // e.g. "eof_overlay", "slack_bytes", "template_directive"
  std::string description;
};

struct ScanResult {
  std::string model_path;
  std::string scanned_at;
  Verdict     verdict = Verdict::CLEAN;
  int         gguf_version = 0;
  int64_t     n_tensors = 0;
  int64_t     n_kv = 0;
  int64_t     file_size = 0;
  int64_t     expected_eof = 0;
  int64_t     overlay_bytes = 0;
  double      overlay_entropy = 0.0;
  int64_t     slack_nonzero = 0;
  std::string chat_template;
  std::vector<Finding> findings;
};

//
// Scan a GGUF model file without loading it into a llama context.
// Uses gguf_init_from_file to parse the header, then inspects
// trailing bytes, alignment slack, and the chat template.
//
ScanResult scan(const std::string &model_path);

//
// Write the latest scan report to <sandbox>/.hali/model_scan_report.json.
// Overwrites on each call — no accumulation, no authentication.
//
bool write_report(const std::string &sandbox, const ScanResult &result);

//
// Human-readable verdict string.
//
const char *verdict_str(Verdict v);

//
// Scan all .gguf files in a directory, print a summary, and return
// an exit code (0 = all clean, 1 = issues found, 2 = no files found).
//
int run_scan_folder(const std::string &folder, const std::string &sandbox);

//
// Scan a chat template string for suspicious patterns.
// Exposed for unit testing.
//
std::vector<Finding> scan_template(const std::string &tmpl);

//
// Render a chat template with synthetic messages and scan the output.
// Catches payloads assembled at render time that are invisible in the
// raw template source. Exposed for unit testing.
//
std::vector<Finding> scan_rendered_template(const std::string &tmpl);

} // namespace model_scan

#endif
