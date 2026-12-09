// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// strata_stubs.cpp - no-op stubs for symbols normally provided by
// the llama backend. Linked only when HALI_ENGINE=strata.
#include "engine.h"
#include "rag.h"
#include "tools/model_scan.h"
#include <string>
#include <vector>
// ---------------------------------------------------------------------------
// engine.h
// ---------------------------------------------------------------------------
void engine_set_abort_callback(void (*)(const char *)) {
  // no-op: strata child process handles its own errors
}
// ---------------------------------------------------------------------------
// model_scan (GGUF scanner — llama-only)
// ---------------------------------------------------------------------------
namespace model_scan {
ScanResult scan(const std::string &) {
  ScanResult r;
  r.verdict = Verdict::CLEAN;
  return r;
}
bool write_report(const std::string &, const ScanResult &) {
  return true;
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
int run_scan_folder(const std::string &, const std::string &) {
  return 0; // success: nothing to scan
}
std::vector<Finding> scan_template(const std::string &) {
  return {};
}
} // namespace model_scan
// ---------------------------------------------------------------------------
// RagDB (RAG storage — llama backend provides the real impl)
// ---------------------------------------------------------------------------
bool RagDB::load(const std::string &) { return false; }
bool RagDB::load_mmap(const std::string &) { return false; }
bool RagDB::save(const std::string &) const { return false; }
bool RagDB::init_file(const std::string &) const { return false; }
bool RagDB::append_chunks(const std::string &) { return false; }
bool RagDB::finalize_file(const std::string &, uint32_t) { return false; }
int  RagDB::repair(const std::string &) { return -1; }
std::vector<RagValidationIssue> RagDB::validate() const {
  return {};
}
std::vector<std::string> prose_chunk_split(const std::string &) {
  return {};
}
// ---------------------------------------------------------------------------
// RagLibrary
// ---------------------------------------------------------------------------
bool RagLibrary::add(const std::string &, RagDB &&) { return false; }
bool RagLibrary::remove(const std::string &) { return false; }
RagDB *RagLibrary::get(const std::string &) { return nullptr; }
const RagDB *RagLibrary::get(const std::string &) const { return nullptr; }
std::vector<std::string> RagLibrary::names() const { return {}; }
int  RagLibrary::total_chunks() const { return 0; }
int  RagLibrary::load_dir(const std::string &) { return 0; }
bool RagLibrary::save_dir(const std::string &) const { return false; }
