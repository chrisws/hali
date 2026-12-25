// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <chrono>
#include <cstddef>
#include <future>
#include <cctype>
#include <cwchar>
#include <system_error>
#include <ios>
#include <format>

#include "agent_utils.h"
#include "util/string_utils.h"
#include "util/shell_util.h"
#include "util/logging.h"
#include "ui/tui.h"
#include "config.h"
#include "tools/file.h"
#include "ui/webview.h"
#include "util/file_ext.h"

namespace fs = std::filesystem;

//
// Run a callable in a background thread, ticking the TUI spinner while waiting.
//
std::string run_with_spinner(Tui &tui, const std::function<std::string()> &fn) {
  auto fut = std::async(std::launch::async, fn);
  while (fut.wait_for(std::chrono::milliseconds(100)) == std::future_status::timeout) {
    tui.tick_spinner();
  }
  try {
    return fut.get();
  } catch (const std::exception &e) {
    return std::string("ERROR: ") + e.what();
  } catch (...) {
    return "ERROR: unknown exception in async task";
  }
}

//
// handling for strip_code_fences
//
static const std::vector<std::string> TEXT_EXTENSIONS = {
  ".md",".txt",".json",".yaml",".toml",".xml",".svg",
  ".cfg",".ini",".conf",".lock",".env"
};

//
// File priority for search result ordering:
//   0 = source code
//   1 = text / config
//   2 = binary / unknown
//
static int file_category(const std::string &filename) {
  auto ext = fs::path(filename).extension().string();
  if (file_ext::is_code(ext)) {
    return 0;
  }
  if (std::ranges::any_of(TEXT_EXTENSIONS, [&](const std::string &e){ return ext == e; })) {
    return 1;
  }
  return 2;
}

//
// whether TOOL:RUN arguments contain unsafe actions
//
bool hasDangerousPatterns(const std::string &command, const std::vector<std::string> &run_allowed) {
  if (command.find('|') != std::string::npos) {
    auto pipePos = command.rfind('|');
    std::string afterPipe = command.substr(pipePos + 1);
    afterPipe.erase(0, afterPipe.find_first_not_of(" \t"));
    auto spacePos = afterPipe.find_first_of(" \t");
    std::string prog = (spacePos != std::string::npos) ? afterPipe.substr(0, spacePos) : afterPipe;
    if (std::find(run_allowed.begin(), run_allowed.end(), prog) == run_allowed.end()) {
      return true;
    }
  }
  // Command separators and substitutions
  if (command.find("&&") != std::string::npos) return true;
  if (command.find(';') != std::string::npos) return true;
  if (command.find('`') != std::string::npos) return true;
  if (command.find("$(") != std::string::npos) return true;
  // File manipulation commands
  if (command.find("cp ") != std::string::npos) return true;
  if (command.find("mv ") != std::string::npos) return true;
  if (command.find("dd ") != std::string::npos) return true;
  if (command.find("chmod ") != std::string::npos) return true;
  if (command.find("chown ") != std::string::npos) return true;
  // Redirects and destructive commands
  return ((command.find('>') != std::string::npos) ||
          (command.find('<') != std::string::npos) ||
          (command.find("rm ") != std::string::npos));
}

//
// Removes backticks from the source text for TOOL:WRITE
//
std::string strip_code_fences(const std::string &filename, const std::string &src) {
  auto ext = fs::path(filename).extension().string();
  bool is_code = file_ext::is_code(ext);
  if (!is_code) {
    return utils::unwrap(src);
  }
  // Only treat ``` as a fence if it starts a line (pos 0 or after \n)
  auto pos = src.find("```");
  while (pos != std::string::npos) {
    if (pos == 0 || src[pos - 1] == '\n') {
      break;
    }
    pos = src.find("```", pos + 1);
  }
  if (pos == std::string::npos) {
    return src;
  }
  auto nl = src.find('\n', pos + 3);
  if (nl == std::string::npos) {
    return src;
  }
  std::string inner = src.substr(nl + 1);
  // Find closing fence: ``` at start of a line
  auto end = inner.rfind("```");
  while (end != std::string::npos) {
    if (end == 0 || inner[end - 1] == '\n') {
      break;
    }
    end = inner.rfind("```", end - 1);
  }
  if (end != std::string::npos) {
    inner = inner.substr(0, end);
  }
  return inner;
}

//
// Sanitize a tool name: strip <function= prefix and trailing > if present.
//
std::string sanitize_tool_name(const std::string &op) {
  std::string result = op;
  if (result.rfind("<function=", 0) == 0) {
    result = result.substr(10);
  }
  if (!result.empty() && result.back() == '>' && result.find('<') == std::string::npos) {
    result.pop_back();
  }
  return result;
}

//
// Strip a trailing </function> tag (and surrounding whitespace) from a tool
// call string.
//
void strip_function_close(std::string &tool) {
  static const std::string_view CLOSE_TAG = "</function>";
  if (const auto pos = tool.rfind(CLOSE_TAG);
      pos != std::string::npos && pos + CLOSE_TAG.length() == tool.length()) {
    tool.resize(pos);
    // trim trailing whitespace left behind
    while (!tool.empty() && (tool.back() == ' ' || tool.back() == '\t' ||
                             tool.back() == '\n' || tool.back() == '\r')) {
      tool.pop_back();
    }
  }
}

//
// Strip a trailing '>' character from an argument string.
//
void strip_gt_remnant(std::string &arg) {
  if (!arg.empty() && arg.back() == '>') {
    arg.pop_back();
  }
}

//
// ToolCallSanitizer
//

void ToolCallSanitizer::strip_artifact_tags(std::string &s) {
  // Fixed-length tags (closing and opening)
  static const std::vector<std::string> fixed_tags = {
    "</function>",
    "</parameter>",
    "</invoke>",
    "<invoke>",
  };

  for (const auto &tag : fixed_tags) {
    size_t pos;
    while ((pos = s.find(tag)) != std::string::npos) {
      s.erase(pos, tag.size());
    }
  }

  // Variable-length opening tags: <parameter=name>
  size_t pos;
  while ((pos = s.find("<parameter=")) != std::string::npos) {
    auto close = s.find('>', pos);
    if (close != std::string::npos) {
      s.erase(pos, close - pos + 1);
    } else {
      s.erase(pos);
    }
  }
}

void ToolCallSanitizer::sanitize(std::string &tool) {
  // Find the last <function= tag anywhere in the string (not just at pos 0).
  // Models may emit prose before the tag; we discard everything before it.
  if (const auto pos = tool.rfind("<function="); pos != std::string::npos) {
    tool = tool.substr(pos + 10);
  }
  strip_artifact_tags(tool);
  if (!tool.empty() && tool.back() == '>') {
    tool.pop_back();
  }
  tool = utils::trim(tool);
}

std::string ToolCallSanitizer::sanitize_name(const std::string &op) {
  std::string result = op;
  if (const auto pos = result.rfind("<function="); pos != std::string::npos) {
    result = result.substr(pos + 10);
  }
  if (!result.empty() && result.back() == '>') {
    result.pop_back();
  }
  return result;
}

void ToolCallSanitizer::sanitize_arg(std::string &arg) {
  if (!arg.empty() && arg.back() == '>') {
    arg.pop_back();
  }
}

//
// Detect a malformed tool call: the buffer contains a function-tag wrapper
// but no session key. Returns a correction message for the model to retry,
// or an empty string if the buffer is clean.
//
std::string detect_malformed_tool_call(const std::string &buffer, const std::string &session_key) {
  const std::string fn_tag = "<" + std::string("function=");
  if (buffer.find(fn_tag) == std::string::npos) {
    return "";
  }
  if (!session_key.empty() && buffer.find(session_key) != std::string::npos) {
    return "";
  }
  std::string msg = "ERROR: malformed tool call detected. ";
  msg += "You wrapped the call in XML tags and/or omitted the session key. ";
  msg += "Use exactly this format:\n";
  if (!session_key.empty()) {
    msg += session_key;
  }
  msg += "TOOL:NAME arg1 arg2\nHALI_END_TOOL\n";
  msg += "Do NOT wrap tool calls in XML tags. Do NOT omit the session key prefix.";
  return msg;
}

//
// Extract the tool call from a model output buffer.
// Handles: trailing content after HALI_END_TOOL, multiple tool calls in one buffer.
//
std::string extract_tool_call(const std::string &buffer) {
  static const std::string_view END_TOOL = "\nHALI_END_TOOL";

  std::string tool;
  if (const auto pos = buffer.rfind(END_TOOL); pos != std::string::npos) {
    tool = buffer.substr(0, pos);
    const auto endTool = buffer.substr(pos);
    // Check for trailing content after HALI_END_TOOL (model started a new call)
    if (endTool.length() > END_TOOL.length()) {
      const auto trailing = endTool.substr(END_TOOL.length());
      const auto trimmed = trailing.substr(strspn(trailing.c_str(), " \t\r\n"));
      if (!trimmed.empty()) {
        log_write(LEVEL_WARNING, "agent",
                  "trailing content after HALI_END_TOOL discarded: [%s]",
                  trimmed.c_str());
      }
    }
    // If tool itself contains HALI_END_TOOL, the model emitted multiple calls —
    // extract only the last one. We check the suffix (after the inner marker)
    // for a TOOL: prefix: if present, it's a new call; if absent, the marker
    // is embedded content (e.g. inside a WRITE payload).
    if (const auto inner = tool.rfind(END_TOOL); inner != std::string::npos) {
      const auto suffix = tool.substr(inner + END_TOOL.length());
      if (suffix.find("TOOL:") != std::string::npos) {
        log_write(LEVEL_WARNING, "agent",
                  "multiple tool calls detected in buffer — using last call only");
        tool = tool.substr(inner + END_TOOL.length());
      }
    }
  } else {
    tool = buffer;
  }
  ToolCallSanitizer::sanitize(tool);
  return tool;
}

//
// Index of the quote that closes the argument starting at 'start', or npos.
//
// A backslash escapes the character after it, so an embedded quote such as
// \" inside "a\"b" does not terminate the argument. Escapes are consumed in
// pairs, which means a trailing odd backslash ("abc\") swallows the quote.
//
static size_t find_closing_quote(const std::string &rest, size_t start) {
  const char q = rest[start];
  for (size_t i = start + 1; i < rest.size(); i++) {
    if (rest[i] == '\\' && i + 1 < rest.size()) {
      i++;
      continue;
    }
    if (rest[i] == q) {
      return i;
    }
  }
  return std::string::npos;
}

//
// Reduce \" (or \') to the bare quote character. Every other backslash is left
// alone so regex patterns such as \d or \\d survive quoting intact.
//
static std::string unescape_quotes(const std::string &in, char quote) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); i++) {
    if (in[i] == '\\' && i + 1 < in.size() &&
        (in[i + 1] == quote || in[i + 1] == '"' || in[i + 1] == '\'')) {
      out += in[i + 1];
      i++;
      continue;
    }
    out += in[i];
  }
  return out;
}

//
// Tool argument splitting
//
ToolArgs split_tool_args(const std::string &rest) {
  ToolArgs r;
  if (rest.empty()) return r;

  if (rest[0] == '"' || rest[0] == '\'') {
    auto close = find_closing_quote(rest, 0);
    if (close != std::string::npos) {
      r.arg1 = rest.substr(0, close + 1);
      r.arg2 = rest.substr(close + 1);
      r.arg2.erase(0, r.arg2.find_first_not_of(" \t"));
      return r;
    }
    // No closing quote — treat whole string as arg1
    r.arg1 = rest;
    return r;
  }

  // Existing behaviour: split on first space or newline
  auto NL = rest.find('\n');
  auto SP = rest.find(' ');
  auto sep = std::string::npos;
  if (NL != std::string::npos && (SP == std::string::npos || NL < SP)) {
    sep = NL;
  } else {
    sep = SP;
  }
  if (sep == std::string::npos) {
    r.arg1 = rest;
  } else {
    r.arg1 = rest.substr(0, sep);
    r.arg2 = rest.substr(sep + 1);
  }
  return r;
}

//
// TOOL:SEARCH
//
SearchArgs parse_search_args(const std::string &arg1, const std::string &arg2) {
  SearchArgs result;
  result.pattern = arg1;
  result.path_and_flags = arg2;

  if (!result.pattern.empty() &&
      (result.pattern.front() == '"' || result.pattern.front() == '\'')) {
    char quote = result.pattern.front();
    result.pattern = result.pattern.substr(1);

    // closing quote may still be in pattern (single-token: "struct")
    if (!result.pattern.empty() && result.pattern.back() == quote) {
      result.pattern = result.pattern.substr(0, result.pattern.size() - 1);
    } else {
      auto qpos = result.path_and_flags.find(quote);
      if (qpos != std::string::npos) {
        result.pattern += result.path_and_flags.substr(0, qpos);
        result.path_and_flags = result.path_and_flags.substr(qpos + 1);
        result.path_and_flags.erase(0, result.path_and_flags.find_first_not_of(" \t"));
      } else {
        result.pattern += result.path_and_flags;
        result.path_and_flags = "";
      }
    }

    // "a\"b" was split by split_tool_args with the escape preserved; drop the
    // escape now that the surrounding quotes are gone
    result.pattern = unescape_quotes(result.pattern, quote);
  }

  return result;
}

namespace {
// Strictly parse an integer. Returns true on success, false if the string is
// not a valid integer. Replaces bare std::stoi, which threw an opaque
// std::invalid_argument/std::out_of_range with no hint of which flag was bad.
bool parse_int_strict(const std::string &s, int &out) {
  try {
    out = std::stoi(s);
    return true;
  } catch (...) {
    return false;
  }
}

// Parse a --lines value of the form "start" or "start,end".
// On failure, sets `bad` to the offending value and returns false.
bool parse_lines_value(const std::string &val, int &start, int &end, std::string &bad) {
  const auto comma = val.find(',');
  if (comma != std::string::npos) {
    if (!parse_int_strict(val.substr(0, comma), start)) {
      bad = val;
      return false;
    }
    if (!parse_int_strict(val.substr(comma + 1), end)) {
      bad = val;
      return false;
    }
  } else {
    if (!parse_int_strict(val, start)) {
      bad = val;
      return false;
    }
    end = start;
  }
  return true;
}
} // namespace

SearchFlags parse_search_flags(const std::string &flags_str) {
  SearchFlags f;
  std::istringstream iss(flags_str);
  std::string token;
  while (iss >> token) {
    if (token == "--recursive") {
      f.recursive = true;
    } else if (token == "--line-numbers") {
      f.line_numbers = true;
    } else if (token == "--count") {
      f.count = true;
    } else if (token == "--line-count") {
      f.line_count = true;
    } else if (token == "--files-only") {
      f.files_only = true;
    } else if (token == "--name") {
      f.name = true;
    } else if (token.rfind("--name=", 0) == 0) {
      f.name = true;
    } else if (token.rfind("--include=", 0) == 0) {
      std::string val = token.substr(10);
      if (val.size() >= 2 &&
          ((val.front() == '"' && val.back() == '"') ||
           (val.front() == '\'' && val.back() == '\''))) {
        val = val.substr(1, val.size() - 2);
      }
      f.include_globs.push_back(val);
    } else if (token == "--include") {
      std::string val;
      if (iss >> val) {
        if (val.size() >= 2 &&
            ((val.front() == '"' && val.back() == '"') ||
             (val.front() == '\'' && val.back() == '\''))) {
          val = val.substr(1, val.size() - 2);
        }
        f.include_globs.push_back(val);
      }
    } else if (token.rfind("--context=", 0) == 0) {
      int val;
      if (!parse_int_strict(token.substr(10), val)) {
        f.error = "invalid --context value: '" + token.substr(10) + "'";
        return f;
      }
      f.context = val;
    } else if (token == "--context") {
      std::string val;
      if (!(iss >> val)) {
        f.error = "missing value for --context";
        return f;
      }
      int n;
      if (!parse_int_strict(val, n)) {
        f.error = "invalid --context value: '" + val + "'";
        return f;
      }
      f.context = n;
    } else if (token.rfind("--lines=", 0) == 0) {
      std::string bad;
      int start, end;
      if (!parse_lines_value(token.substr(8), start, end, bad)) {
        f.error = "invalid --lines value: '" + bad + "'";
        return f;
      }
      f.lines_start = start;
      f.lines_end = end;
    } else if (token == "--lines") {
      std::string val;
      if (!(iss >> val)) {
        f.error = "missing value for --lines";
        return f;
      }
      std::string bad;
      int start, end;
      if (!parse_lines_value(val, start, end, bad)) {
        f.error = "invalid --lines value: '" + bad + "'";
        return f;
      }
      f.lines_start = start;
      f.lines_end = end;
    }
  }
  return f;
}

//
// TOOL:LIST
//
ListFlags parse_list_flags(const std::string &flags_str) {
  ListFlags f;
  std::istringstream iss(flags_str);
  std::string token;
  while (iss >> token) {
    if (token == "--long" || token == "-l") {
      f.long_format = true;
    } else if (token == "--all" || token == "-a") {
      f.all = true;
    } else if (token.rfind("--sort=", 0) == 0) {
      std::string val = token.substr(7);
      if (val != "name" && val != "size" && val != "time") {
        f.error = "invalid --sort value: '" + val + "' (expected name, size, or time)";
        return f;
      }
      f.sort_by = val;
    } else if (token == "--sort") {
      std::string val;
      if (!(iss >> val)) {
        f.error = "missing value for --sort";
        return f;
      }
      if (val != "name" && val != "size" && val != "time") {
        f.error = "invalid --sort value: '" + val + "' (expected name, size, or time)";
        return f;
      }
      f.sort_by = val;
    } else if (token.rfind("--max=", 0) == 0) {
      int val;
      if (!parse_int_strict(token.substr(6), val)) {
        f.error = "invalid --max value: '" + token.substr(6) + "'";
        return f;
      }
      if (val < 0) {
        f.error = "invalid --max value: '" + token.substr(6) + "' (must be >= 0)";
        return f;
      }
      f.max_entries = val;
    } else if (token == "--max") {
      std::string val;
      if (!(iss >> val)) {
        f.error = "missing value for --max";
        return f;
      }
      int n;
      if (!parse_int_strict(val, n)) {
        f.error = "invalid --max value: '" + val + "'";
        return f;
      }
      if (n < 0) {
        f.error = "invalid --max value: '" + val + "' (must be >= 0)";
        return f;
      }
      f.max_entries = n;
    }
  }
  return f;
}

bool local_glob_match(const std::string &str, const std::string &pattern, size_t si = 0, size_t pi = 0) {
  while (pi < pattern.size()) {
    if (pattern[pi] == '*') {
      while (pi < pattern.size() && pattern[pi] == '*') pi++;
      if (pi == pattern.size()) return true;
      for (size_t s = si; s <= str.size(); s++) {
        if (local_glob_match(str, pattern, s, pi)) return true;
      }
      return false;
    } else if (pattern[pi] == '?') {
      if (si >= str.size()) return false;
      si++; pi++;
    } else if (pattern[pi] == '[') {
      if (si >= str.size()) return false;
      size_t close = pattern.find(']', pi + 1);
      if (close == std::string::npos) {
        if (str[si] != '[') return false;
        si++; pi++;
      } else {
        bool negated = (pi + 1 < close && pattern[pi + 1] == '!');
        size_t start = negated ? pi + 2 : pi + 1;
        bool matched = false;
        for (size_t c = start; c < close; c++) {
          if (c + 2 < close && pattern[c + 1] == '-') {
            if (str[si] >= pattern[c] && str[si] <= pattern[c + 2]) { matched = true; break; }
            c += 2;
          } else {
            if (str[si] == pattern[c]) { matched = true; break; }
          }
        }
        if (negated) matched = !matched;
        if (!matched) return false;
        si++; pi = close + 1;
      }
    } else {
      if (si >= str.size() || str[si] != pattern[pi]) return false;
      si++; pi++;
    }
  }
  return si == str.size();
}

bool matches_include(const std::string &filename, const std::vector<std::string> &globs) {
  if (globs.empty()) return true;
  for (const auto &g : globs) {
    if (local_glob_match(filename, g)) return true;
  }
  return false;
}

std::string search_single_file(const std::string &filepath, const std::string &pattern, const SearchFlags &flags) {
  std::ifstream f(filepath);
  if (!f) return "";

  std::vector<std::string> lines;
  std::string line;
  while (std::getline(f, line)) {
    lines.push_back(line);
  }

  // Determine effective line range (1-based → 0-based)
  size_t range_start = 0;
  size_t range_end = lines.size();
  if (flags.lines_start > 0) {
    range_start = static_cast<size_t>(std::max(1, flags.lines_start)) - 1;
    int end_val = (flags.lines_end > 0) ? flags.lines_end : flags.lines_start;
    range_end = static_cast<size_t>(std::min(end_val, static_cast<int>(lines.size())));
    if (range_start >= range_end) return "";
  }

  if (pattern.empty()) {
    // No pattern: if --lines specified, return those lines (sed-like)
    if (flags.lines_start > 0) {
      std::ostringstream oss;
      for (size_t i = range_start; i < range_end; i++) {
        if (flags.line_numbers) {
          oss << (i + 1) << ":" << lines[i] << "\n";
        } else {
          oss << lines[i] << "\n";
        }
      }
      return oss.str();
    }
    // --line-count with empty pattern: return total line count
    if (flags.line_count) {
      return std::to_string(lines.size());
    }
    return "";
  }

  // Split pattern on '|' for alternation support
  std::vector<std::string> sub_patterns;
  {
    std::string remaining = pattern;
    size_t pos;
    while ((pos = remaining.find('|')) != std::string::npos) {
      sub_patterns.push_back(remaining.substr(0, pos));
      remaining = remaining.substr(pos + 1);
    }
    sub_patterns.push_back(remaining);
  }

  auto line_matches = [&](const std::string &line) -> bool {
    for (const auto &sp : sub_patterns) {
      if (!sp.empty() && line.find(sp) != std::string::npos) return true;
    }
    return false;
  };

  std::ostringstream oss;
  int match_count = 0;
  size_t last_end = 0;

  for (size_t i = range_start; i < range_end; i++) {
    if (!line_matches(lines[i])) continue;

    match_count++;

    if (flags.files_only) {
      return filepath + "\n";
    }

    if (flags.count || flags.line_count) {
      continue;
    }

    size_t start = (flags.context > 0) ? (i >= static_cast<size_t>(flags.context) ? i - flags.context : 0) : i;
    size_t end = (flags.context > 0) ? std::min(range_end - 1, i + static_cast<size_t>(flags.context)) : i;
    // Clamp context to the --lines range
    if (flags.lines_start > 0) {
      start = std::max(start, range_start);
    }

    if (flags.context > 0 && match_count > 1) {
      if (start > last_end) {
        oss << "--\n";
      }
      // Overlapping windows: only print lines not yet shown
      start = std::max(start, last_end + 1);
    }

    for (size_t j = start; j <= end; j++) {
      if (flags.line_numbers) {
        oss << (j + 1) << ":" << lines[j] << "\n";
      } else {
        oss << lines[j] << "\n";
      }
    }
    last_end = end;
  }

  if (flags.count || flags.line_count) {
    return match_count > 0 ? std::to_string(match_count) : "";
  }

  return oss.str();
}

std::string tool_search(const std::string &sandbox, const std::string &pattern, const std::string &path_arg, const std::string &flags_str, const std::vector<std::string> &extra_dirs) {
  SearchFlags flags = parse_search_flags(flags_str);
  if (!flags.error.empty()) {
    return "ERROR: " + flags.error;
  }
  std::string path = utils::resolve_path(sandbox, path_arg);
  if (!utils::path_allowed(sandbox, extra_dirs, path)) {
    return "ERROR: path outside sandbox";
  }

  std::error_code ec;
  if (fs::is_regular_file(path, ec)) {
    std::string result = search_single_file(path, pattern, flags);
    if (result.size() > 4096) {
      result = result.substr(0, 4096) + "\n…(truncated)";
    }
    return result.empty() ? "no matches" : result;
  }

  if (!fs::is_directory(path, ec)) {
    return "ERROR: path not found: " + path;
  }

  std::ostringstream oss;
  std::vector<std::string> files;

  if (flags.recursive) {
    for (const auto &entry : fs::recursive_directory_iterator(path, ec)) {
      if (entry.is_regular_file() && matches_include(entry.path().filename().string(), flags.include_globs)) {
        files.push_back(entry.path().string());
      }
    }
  } else {
    for (const auto &entry : fs::directory_iterator(path, ec)) {
      if (entry.is_regular_file() && matches_include(entry.path().filename().string(), flags.include_globs)) {
        files.push_back(entry.path().string());
      }
    }
  }

  // Sort: source files first, then text, then binary
  std::stable_sort(files.begin(), files.end(), [](const std::string &a, const std::string &b) {
    return file_category(a) < file_category(b);
  });

  int total_count = 0;
  for (const auto &file : files) {
    if (flags.name) {
      std::string filename = fs::path(file).filename().string();
      // If pattern has no glob chars, treat as prefix match (append *)
      std::string name_pat = pattern;
      if (name_pat.find_first_of("*?[]") == std::string::npos) {
        name_pat += "*";
      }
      if (local_glob_match(filename, name_pat)) {
        total_count++;
        oss << file << "\n";
      }
    } else {
      std::string result = search_single_file(file, pattern, flags);
      if (!result.empty()) {
        if (flags.count || flags.line_count) {
          try {
            total_count += std::stoi(result);
          } catch (...) {
            // non-numeric result — skip
          }
        } else if (flags.files_only) {
          oss << result;
        } else {
          oss << file << ":\n" << result;
        }
      }
    }
  }

  std::string output;
  if (flags.count || flags.line_count) {
    output = (total_count > 0) ? std::to_string(total_count) : "no matches";
  } else {
    output = oss.str();
  }
  if (output.size() > 4096) {
    output = output.substr(0, 4096) + "\n…(truncated)";
  }
  return output.empty() ? "no matches" : output;
}

//
// TOOL:REPLACE
//
ReplaceArgs parse_replace_args(const std::string &arg2) {
  ReplaceArgs r;
  size_t pipe_pos;

  if (!arg2.empty() && (arg2[0] == '"' || arg2[0] == '\'')) {
    // Quoted find string: | inside quotes is literal
    char quote = arg2[0];
    auto close = arg2.find(quote, 1);
    if (close != std::string::npos && close + 1 < arg2.size() && arg2[close + 1] == '|') {
      r.find_str = arg2.substr(1, close - 1);
      pipe_pos = close + 1;
    } else {
      // No valid | after closing quote — fall back to first |
      pipe_pos = arg2.find('|');
      if (pipe_pos == std::string::npos) {
        return r;
      }
      r.find_str = arg2.substr(0, pipe_pos);
    }
  } else {
    pipe_pos = arg2.find('|');
    if (pipe_pos == std::string::npos) {
      return r;
    }
    r.find_str = arg2.substr(0, pipe_pos);
  }

  std::string rest = arg2.substr(pipe_pos + 1);
  auto flag_pos = rest.find(" --");
  if (flag_pos != std::string::npos) {
    r.replace_str = rest.substr(0, flag_pos);
    std::string flags = rest.substr(flag_pos);
    if (flags.find("--all") != std::string::npos) {
      r.all = true;
    }
    if (flags.find("--count") != std::string::npos) {
      r.count = true;
    }
  } else {
    r.replace_str = rest;
  }
  // Strip matching quotes from replace string (consistent with find string)
  if (r.replace_str.size() >= 2) {
    char q = r.replace_str[0];
    if ((q == '"' || q == '\'') && r.replace_str.back() == q) {
      r.replace_str = r.replace_str.substr(1, r.replace_str.size() - 2);
    }
  }
  return r;
}

std::string tool_replace(const std::string &sandbox, const std::string &file, const std::string &arg2) {
  const auto path = utils::resolve_path(sandbox, file);
  if (!utils::path_in_sandbox(sandbox, path)) {
    return "ERROR: path outside sandbox";
  }
  auto args = parse_replace_args(arg2);
  if (args.find_str.empty()) {
    return "ERROR: empty find string";
  }
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    return "ERROR: cannot open [" + path + "]";
  }
  std::ostringstream oss;
  oss << f.rdbuf();
  std::string content = oss.str();
  if (content.size() > 32 * 1024) {
    return "ERROR: file too large";
  }
  size_t count = 0;
  size_t pos = 0;
  while ((pos = content.find(args.find_str, pos)) != std::string::npos) {
    count++;
    pos += args.find_str.size();
  }
  if (count == 0) {
    return "ERROR: pattern not found in " + file;
  }
  if (args.count) {
    return std::to_string(count) + " occurrence(s) found";
  }
  std::string modified = content;
  if (args.all) {
    pos = 0;
    while ((pos = modified.find(args.find_str, pos)) != std::string::npos) {
      modified.replace(pos, args.find_str.size(), args.replace_str);
      pos += args.replace_str.size();
    }
  } else {
    pos = modified.find(args.find_str);
    modified.replace(pos, args.find_str.size(), args.replace_str);
  }
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    return "ERROR: cannot write [" + path + "]";
  }
  out << modified;
  size_t replaced = args.all ? count : 1;
  return std::format("OK: replaced {} occurrence(s) in {}", replaced, file);
}

//
// Locale-independent character display width (simplified East Asian Width)
//
static int char_display_width(uint32_t cp) {
  if (cp < 32 || cp == 127) { return 0; }
  // Wide characters (display width 2)
  if ((cp >= 0x1100 && cp <= 0x115F) ||   // Hangul Jamo
      (cp >= 0x2E80 && cp <= 0x303E) ||   // CJK Radicals, Kangxi, CJK Symbols
      (cp >= 0x3041 && cp <= 0x33FF) ||   // Hiragana, Katakana, CJK Compat
      (cp >= 0x3400 && cp <= 0x4DBF) ||   // CJK Extension A
      (cp >= 0x4E00 && cp <= 0x9FFF) ||   // CJK Unified Ideographs
      (cp >= 0xA000 && cp <= 0xA4CF) ||   // Yi Syllables
      (cp >= 0xAC00 && cp <= 0xD7A3) ||   // Hangul Syllables
      (cp >= 0xF900 && cp <= 0xFAFF) ||   // CJK Compatibility Ideographs
      (cp >= 0xFE10 && cp <= 0xFE19) ||   // Vertical Forms
      (cp >= 0xFE30 && cp <= 0xFE6F) ||   // CJK Compatibility Forms
      (cp >= 0xFF00 && cp <= 0xFF60) ||   // Fullwidth Forms
      (cp >= 0xFFE0 && cp <= 0xFFE6) ||   // Fullwidth Signs
      (cp >= 0x20000 && cp <= 0x3FFFD)) { // CJK Extension B+
    return 2;
  }
  return 1;
}
//
// Count display width (UTF-8 code points) of a string
//
static int display_width(const std::string &s) {
  int w = 0;
  size_t i = 0;
  while (i < s.size()) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    wchar_t wc = 0;
    if (c < 0x80) {
      wc = c;
      i += 1;
    } else if (c < 0xE0) {
      if (i + 1 >= s.size()) { break; }
      wc = ((c & 0x1F) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3F);
      i += 2;
    } else if (c < 0xF0) {
      if (i + 2 >= s.size()) { break; }
      wc = ((c & 0x0F) << 12)
         | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6)
         | (static_cast<unsigned char>(s[i + 2]) & 0x3F);
      i += 3;
    } else {
      if (i + 3 >= s.size()) { break; }
      wc = ((c & 0x07) << 18)
         | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12)
         | ((static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6)
         | (static_cast<unsigned char>(s[i + 3]) & 0x3F);
      i += 4;
    }
    w += char_display_width((uint32_t)wc);
  }
  return w;
}

//
// TOOL:TABLE
//
TableResult tool_table(const std::string &dims, const std::string &data) {
  TableResult result;

  // Parse RxC
  auto xpos = dims.find('x');
  if (xpos == std::string::npos) {
    result.error = "expected <R>x<C> format, got [" + dims + "]";
    return result;
  }
  int rows = std::stoi(dims.substr(0, xpos));
  int cols = std::stoi(dims.substr(xpos + 1));

  // Split data into rows
  std::vector<std::vector<std::string>> grid;
  std::istringstream ss(data);
  std::string line;
  while (std::getline(ss, line) && (int)grid.size() < rows) {
    std::vector<std::string> cells;
    std::istringstream ls(line);
    std::string cell;
    while (std::getline(ls, cell, '|')) {
      cells.push_back(utils::trim(cell));
    }
    grid.push_back(cells);
  }

  if (grid.empty()) {
    result.error = "no table data provided";
    return result;
  }

  // Compute max width per column
  std::vector<int> widths(cols, 0);
  for (const auto &row : grid) {
    for (int c = 0; c < cols && c < (int)row.size(); c++) {
      widths[c] = std::max(widths[c], display_width(row[c]));
    }
  }

  // Helper: build a horizontal border line
  auto border = [&](const std::string &left, const std::string &mid, const std::string &right) {
    std::ostringstream oss;
    oss << left;
    for (int c = 0; c < cols; c++) {
      for (int i = 0; i < widths[c] + 2; i++) oss << "\u2500";
      oss << ((c < cols - 1) ? mid : right);
    }
    return oss.str();
  };

  // Top border
  result.rows.push_back(border("\u250C", "\u252C", "\u2510"));

  // Rows
  for (int r = 0; r < (int)grid.size(); r++) {
    std::ostringstream oss;
    for (int c = 0; c < cols; c++) {
      oss << "\u2502 ";
      const std::string &val = (c < (int)grid[r].size()) ? grid[r][c] : "";
      oss << val;
      int pad = widths[c] - display_width(val);
      for (int i = 0; i < pad; i++) oss << ' ';
      oss << " ";
    }
    oss << "\u2502";
    result.rows.push_back(oss.str());
    // Separator after header
    if (r == 0) {
      result.rows.push_back(border("\u251C", "\u253C", "\u2524"));
    }
  }

  // Bottom border
  result.rows.push_back(border("\u2514", "\u2534", "\u2518"));
  return result;
}

//
// ThinkParser — think-tag state machine
//
ThinkParser::ThinkParser(bool thinking_enabled, bool is_gemma_4)
  : mode_(thinking_enabled ? Init : Thunk), is_gemma_4_(is_gemma_4) {}

std::string ThinkParser::assemble_tag(const std::vector<std::string> &tokens, size_t max_len) {
  if (tokens.empty() || tokens[0] != "<") {
    return "";
  }
  std::string tag = tokens[0];
  for (size_t i = 1; i < tokens.size(); i++) {
    if (tag.find('>') != std::string::npos) {
      break;
    }
    if (tag.size() >= max_len) {
      break;
    }
    tag += tokens[i];
  }
  return tag;
}

ThinkParser::StartResult ThinkParser::check_start(const std::string &buffer) {
  StartResult r;
  if (mode_ == Think) {
    return r;
  }
  static const std::vector<std::string> tags = {
    "<think>",
    "<think|>",
    "<|channel>thought",
    "<|think|>"
  };
  for (const auto &tag : tags) {
    auto pos = buffer.find(tag);
    if (pos != std::string::npos) {
      r.found = true;
      r.pos = pos;
      r.tag_len = tag.size();
      r.prefix = buffer.substr(0, pos);
      mode_ = Think;
      return r;
    }
  }
  return r;
}

ThinkParser::EndResult ThinkParser::check_end(const std::string &buffer) {
  EndResult r;
  if (mode_ != Think) {
    return r;
  }

  static const std::vector<std::string> tags = {
    "</think>",
    "</think|>",
    "</think|\n\n",
    "</thought>",
    "</|think|\n\n",
    "</|think|\n",
    "</|think|>",
    "</|think>"
  };

  for (const auto &tag : tags) {
    auto pos = buffer.find(tag);
    if (pos != std::string::npos) {
      r.found = true;
      r.pos = pos;
      r.tag_len = tag.size();
      r.thought = buffer.substr(0, pos);
      if (is_gemma_4_) {
        r.clear_buffer = true;
      }
      mode_ = Thunk;
      return r;
    }
  }
  return r;
}

ThinkParser::Mode ThinkParser::mode() const {
  return mode_;
}

void ThinkParser::set_mode(Mode m) {
  mode_ = m;
}

void ThinkParser::reset() {
  mode_ = is_gemma_4_ ? Thunk : Init;
}

//
// TOOL:RUN
//
std::string tool_run(HaliConfig &cfg, Tui &tui, const std::string &arg1, const std::string &arg2) {
  const std::string args = arg1 + " " + arg2;
  bool permitted = std::ranges::any_of(cfg.run_allowed_, [&](const std::string &a) {return a == args;});
  if (!permitted) {
    if (!tui.confirm_dialog(std::format("Allow {} {} to run?", arg1, arg2))) {
      return "ERROR: '" + args + "' is not permitted to run.";
    }
    cfg.run_allowed_.emplace_back(args);
    cfg.user_run_allowed_.add(args);
  }
  tui.show_tool("running: " + args);

  return run_with_spinner(tui, [args]() -> std::string {
    std::string out = run_shell_command(args);
    if (out.size() > 4096) {
      out = out.substr(0, 4096) + "\n…(truncated)";
    }
    return out;
  });
}

//
// Backup helper
//
void backup_file(const HaliConfig &cfg, Tui &tui, const std::string &path) {
  if (cfg.enabled_backups_) {
    const std::string backup_dir = cfg.sandbox_ + "/.hali/backups";
    const auto confirm = tool_write_backup(backup_dir, path);
    tui.show_tool("backup: " + confirm);
  }
}

//
// Broadcast reload to webview
//
void broadcast_reload(const HaliConfig &cfg, Tui &tui) {
  if (cfg.web_enabled_) {
    tui.show_tool("reload browser");
    webview::broadcast_reload();
  }
}
