// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#ifndef AGENT_UTILS_H
#define AGENT_UTILS_H

#include <functional>
#include <string>
#include <vector>

struct Tui;

//
// Run a callable in a background thread, ticking the TUI spinner while waiting.
// Use for any tool operation that may block for >2 seconds.
//
std::string run_with_spinner(Tui &tui, const std::function<std::string()> &fn);

bool hasDangerousPatterns(const std::string &command, const std::vector<std::string> &run_allowed);

//
// Tool argument splitting
//
struct ToolArgs {
  std::string arg1;
  std::string arg2;
};

ToolArgs split_tool_args(const std::string &rest);

//
// TOOL:SEARCH
//
struct SearchFlags {
  bool recursive = false;
  bool line_numbers = false;
  bool count = false;
  bool line_count = false;
  bool files_only = false;
  bool name = false;
  std::vector<std::string> include_globs;
  int context = 0;
  int lines_start = 0;
  int lines_end = 0;
  // Non-empty when flag parsing failed (e.g. an invalid --context/--lines value).
  std::string error;
};

struct SearchArgs {
  std::string pattern;
  std::string path_and_flags;
};

SearchArgs parse_search_args(const std::string &arg1, const std::string &arg2);
SearchFlags parse_search_flags(const std::string &flags_str);
bool matches_include(const std::string &filename, const std::vector<std::string> &globs);
std::string search_single_file(const std::string &filepath, const std::string &pattern, const SearchFlags &flags);
std::string tool_search(const std::string &sandbox, const std::string &pattern, const std::string &path_arg, const std::string &flags_str, const std::vector<std::string> &extra_dirs = {});

//
// TOOL:LIST
//
struct ListFlags {
  bool long_format = false;
  bool all = false;
  std::string sort_by = "name"; // name | size | time
  int max_entries = 200;        // default cap to bound output size
  std::string error;            // non-empty on parse failure
};

ListFlags parse_list_flags(const std::string &flags_str);

//
// TOOL:REPLACE
//
struct ReplaceArgs {
  std::string find_str;
  std::string replace_str;
  bool all = false;
  bool count = false;
};

ReplaceArgs parse_replace_args(const std::string &arg2);
std::string tool_replace(const std::string &sandbox, const std::string &file, const std::string &arg2);

//
// Strip markdown code fences from source text (for TOOL:WRITE).
//
std::string strip_code_fences(const std::string &filename, const std::string &src);

//
// Sanitize a tool name: strip <function= prefix and trailing > if present.
// Handles models that emit OpenAI-style function call tags.
//
std::string sanitize_tool_name(const std::string &op);

//
// Extract the tool call from a model output buffer.
// Handles: trailing content after HALI_END_TOOL, multiple tool calls in one buffer.
// Returns the clean tool call string (without HALI_END_TOOL delimiter).
//
std::string extract_tool_call(const std::string &buffer);

//
// Strip a trailing </function> tag (and surrounding whitespace) from a tool
// call string. Handles models that emit OpenAI-style function call wrappers.
//
void strip_function_close(std::string &tool);

//
// Strip a trailing '>' character from an argument string. Handles the case
// where a model emits <function=TOOL:NAME arg> and the '>' lands on the arg.
//
void strip_gt_remnant(std::string &arg);

//
// Centralized sanitizer for tool calls emitted by models that wrap them in
// OpenAI/Anthropic-style XML tags (<function=, </function>, </parameter>,
// </invoke>, <parameter=...>, etc.).
//
class ToolCallSanitizer {
public:
  // Full sanitization of a raw tool call string.
  // Removes: <function= prefix, all artifact tags, trailing >, extra whitespace.
  static void sanitize(std::string &tool);

  // Sanitize just the tool name (op) portion.
  static std::string sanitize_name(const std::string &op);

  // Sanitize an argument string.
  static void sanitize_arg(std::string &arg);

private:
  // Remove all known XML artifact tags and collapse leftover blank lines.
  static void strip_artifact_tags(std::string &s);
};

//
// Detect a malformed tool call: the buffer contains a function-tag wrapper
// but no session key, meaning the model emitted a tool call in the wrong
// format. Returns a correction message for the model, or empty string if
// the buffer is clean.
//
std::string detect_malformed_tool_call(const std::string &buffer, const std::string &session_key);

//
// Shared constants
//
inline constexpr const char *SESSION_MD = ".hali/SESSION.md";

//
// TOOL:RUN / backup / broadcast helpers
//
struct HaliConfig;
std::string tool_run(HaliConfig &cfg, Tui &tui, const std::string &arg1, const std::string &arg2);
void backup_file(const HaliConfig &cfg, Tui &tui, const std::string &path);
void broadcast_reload(const HaliConfig &cfg, Tui &tui);

//
// TOOL:TABLE
//
struct TableResult {
  std::string error;
  std::vector<std::string> rows;
};

TableResult tool_table(const std::string &dims, const std::string &data);

//
// Think-tag state machine for parsing model output
//
class ThinkParser {
public:
  enum Mode { Init, Think, Thunk };

  struct EndResult {
    bool found = false;
    size_t pos = 0;
    size_t tag_len = 0;
    std::string thought;
    bool clear_buffer = false;
  };
  struct StartResult {
    bool found = false;
    size_t pos = 0;
    size_t tag_len = 0;
    std::string prefix;
  };

  ThinkParser(bool thinking_enabled, bool is_gemma_4 = false);
  // Returns StartResult if buffer contains a think-open tag (transitions Init to Think).
  StartResult check_start(const std::string &buffer);

  // Returns EndResult if buffer contains a think-close tag (transitions Think→Thunk).
  EndResult check_end(const std::string &buffer);

  Mode mode() const;
  void set_mode(Mode m);
  void reset();

  // Assemble a tag from single-char tokens starting with '<'.
  // Stops at first '>' or when max_len is reached.
  static std::string assemble_tag(const std::vector<std::string> &tokens, size_t max_len = 32);

private:
  Mode mode_;
  bool is_gemma_4_;
};

#endif
