// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <algorithm>
#include <format>

#include "line_edit.h"
#include "core/config.h"
#include "util/string_utils.h"

namespace fs = std::filesystem;

static std::vector<std::string> g_buffer;

// Provenance for the clipboard buffer: which file and line range the buffered
// lines came from. Only copy/cut populate it; buffer_clear() resets it. paste()
// reports it so a stale buffer is visible instead of silently reported as OK.
struct ClipProvenance {
  std::string source;
  int start = 0;
  int end = 0;
};

static ClipProvenance g_provenance;

// Load the clipboard with lines taken from source[start..end].
// Line numbers are 1-based and inclusive. Only the requested slice is
// buffered; the loop is clamped to the file size so a caller that passes a
// stale range cannot read past the end of 'lines'.
static void buffer_load(const std::string &source, int start, int end,
                        const std::vector<std::string> &lines) {
  g_buffer.clear();
  g_provenance.source = source;
  g_provenance.start = start;
  g_provenance.end = end;
  for (int i = start; i <= end && i <= (int)lines.size(); ++i) {
    g_buffer.push_back(lines[i - 1]);
  }
}

// Drop both the buffered lines and their provenance.
static void buffer_clear() {
  g_buffer.clear();
  g_provenance.source.clear();
  g_provenance.start = 0;
  g_provenance.end = 0;
}

// Human-readable origin of the buffered lines, for paste()'s output.
static std::string buffer_provenance() {
  if (g_provenance.source.empty()) {
    return "unknown source";
  }
  if (g_provenance.start == g_provenance.end) {
    return g_provenance.source + " line " + std::to_string(g_provenance.start);
  }
  return g_provenance.source + " lines " + std::to_string(g_provenance.start) +
         "-" + std::to_string(g_provenance.end);
}

//
// Static helpers
//

static std::vector<std::string> read_file_lines(const std::string &path) {
  std::vector<std::string> lines;
  std::ifstream f(path);
  std::string line;
  while (std::getline(f, line)) {
    lines.push_back(line);
  }
  return lines;
}

static bool write_file_lines(const std::string &path, const std::vector<std::string> &lines) {
  std::ofstream f(path, std::ios::trunc);
  if (!f) return false;
  for (const auto &l : lines) {
    f << l << "\n";
  }
  return f.good();
}

// Format a line with its number: "   4: content"
static std::string format_line(int num, const std::string &content) {
  return std::format("{:>4}: {}", num, content);
}

// Show context around a range of lines (2 before, 2 after).
// Returns formatted string with line numbers.
static std::string show_context(const std::vector<std::string> &lines,
                                int start, int end) {
  int ctx_start = std::max(1, start - 2);
  int ctx_end = std::min((int)lines.size(), end + 2);
  std::string out;
  for (int i = ctx_start; i <= ctx_end; ++i) {
    out += format_line(i, lines[i - 1]) + "\n";
  }
  return out;
}

// Quote a rejected token so the caller can see exactly what it supplied.
// parse_int_token uses this for malformed input. Overflow gets its own, more
// specific wording, and no caller may replace it with a generic message.
static std::string bad_line_number(const std::string &tok) {
  return "expected a line number, got '" + tok + "'";
}
// Parse an unsigned integer token. Returns false and fills 'err' for anything
// that is not purely decimal digits. std::stoi is deliberately avoided here:
// it throws std::invalid_argument on garbage and std::out_of_range on overflow,
// and every caller below is expected to report an error string instead of
// letting the exception escape into the tool dispatch layer.
//
// The malformed-input message always names the token. That way a caller can
// simply prefix "ERROR: " to what it gets back instead of rewriting the text,
// which is how a useful "too large" diagnostic used to be overwritten by a
// generic "expected a line number".
static bool parse_int_token(const std::string &tok, int &value, std::string &err) {
  if (tok.empty() || tok.front() == '+' || tok.front() == '-') {
    err = bad_line_number(tok);
    return false;
  }
  long long v = 0;
  for (char c : tok) {
    if (c < '0' || c > '9') {
      err = bad_line_number(tok);
      return false;
    }
    v = v * 10 + (c - '0');
    if (v > 2147483647LL) {
      err = "line number is too large";
      return false;
    }
  }
  value = (int)v;
  return true;
}

// Parse a positional line token: either "N" (a single line) or "N,M" (an
// inclusive range). A bare N sets end = start, so callers can treat both forms
// through one code path. This is what lets every subcommand accept "4" as well
// as "4,4" without breaking any existing caller.
static bool parse_line_token(const std::string &tok, int &start, int &end,
                             std::string &err) {
  auto comma = tok.find(',');
  if (comma == std::string::npos) {
    // Pass the diagnostic straight through. parse_int_token already quotes the
    // token it rejected, so rewriting the message here only served to hide the
    // reason (notably the overflow warning for an oversized line number).
    if (!parse_int_token(tok, start, err)) {
      return false;
    }
    end = start;
    return true;
  }
  // Each half is parsed separately so a failure names the half that failed
  // rather than restating the whole range token.
  if (!parse_int_token(tok.substr(0, comma), start, err)) {
    return false;
  }
  return parse_int_token(tok.substr(comma + 1), end, err);
}

// "line 4" or "lines 3-7" - for messages that should read naturally for both
// the single-line and range forms of an argument.
static std::string range_label(int start, int end) {
  if (start == end) {
    return "line " + std::to_string(start);
  }
  return "lines " + std::to_string(start) + "-" + std::to_string(end);
}

// Parse "file <N|N,M>" from a2, for delete/copy/cut. A bare N selects that one
// line; a comma-separated pair selects the inclusive range.
static bool parse_file_range(const std::string &sandbox, const std::string &a2,
                             std::string &path, int &start, int &end,
                             std::string &err) {
  auto sp = a2.find(' ');
  if (sp == std::string::npos) {
    err = a2.empty() ? "ERROR: missing file argument"
                     : "ERROR: missing line range";
    return false;
  }
  std::string file = a2.substr(0, sp);
  std::string range = a2.substr(sp + 1);

  path = utils::resolve_path(sandbox, file);
  if (!fs::exists(path)) {
    err = "ERROR: file not found: " + file;
    return false;
  }
  if (!utils::path_in_sandbox(sandbox, path)) {
    err = "ERROR: path outside sandbox";
    return false;
  }

  if (!parse_line_token(range, start, end, err)) {
    err = "ERROR: " + err;
    return false;
  }
  return true;
}

// Unescape backslash sequences in quoted content: \\ → \, \" → "
// Other backslash sequences (e.g. \n) are left as literal characters.
static std::string unescape_quoted(const std::string &s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] == '\\' && i + 1 < s.size()) {
      char next = s[i + 1];
      if (next == '\\' || next == '"') {
        out += next;
        i++;
        continue;
      }
    }
    out += s[i];
  }
  return out;
}
// Parse "file <N|N,M> content" from a2, for write and insert. The line token
// may name a single line or an inclusive range; 'content' is whatever follows
// it, including any spaces.
static bool parse_file_line_content(const std::string &sandbox, const std::string &a2,
                                    std::string &path, int &start, int &end,
                                    std::string &content, std::string &err) {
  // Distinguish "no file at all" from "file given but no line" so the message
  // points at the argument that is actually missing.
  auto sp1 = a2.find(' ');
  if (sp1 == std::string::npos) {
    err = a2.empty() ? "ERROR: missing file argument" : "ERROR: missing line number";
    return false;
  }
  std::string file = a2.substr(0, sp1);
  std::string rest = a2.substr(sp1 + 1);

  auto sp2 = rest.find(' ');
  if (sp2 == std::string::npos) {
    err = rest.empty() ? "ERROR: missing line number" : "ERROR: missing line content";
    return false;
  }
  if (!parse_line_token(rest.substr(0, sp2), start, end, err)) {
    err = "ERROR: " + err;
    return false;
  }
  content = rest.substr(sp2 + 1);

  // Strip a matching pair of surrounding double-quotes from the content.
  // The agent emits quoted strings as a natural way to delimit the value;
  // the quotes are not part of the intended line text.
  if (content.size() >= 2 && content.front() == '"' && content.back() == '"') {
    content = content.substr(1, content.size() - 2);
    content = unescape_quoted(content);
  }

  path = utils::resolve_path(sandbox, file);
  if (!fs::exists(path)) {
    err = "ERROR: file not found: " + file;
    return false;
  }
  if (!utils::path_in_sandbox(sandbox, path)) {
    err = "ERROR: path outside sandbox";
    return false;
  }
  return true;
}

// Parse "file line" from a2 (for paste). A paste position is inherently a
// single line, so a range token is rejected rather than silently truncated.
static bool parse_file_line(const std::string &sandbox, const std::string &a2,
                            std::string &path, int &line, std::string &err) {
  // Same distinction as the other parsers: an empty argument means no file,
  // but a bare filename means the line number is what's missing.
  auto sp = a2.find(' ');
  if (sp == std::string::npos) {
    err = a2.empty() ? "ERROR: missing file argument" : "ERROR: missing line number";
    return false;
  }
  std::string file = a2.substr(0, sp);

  path = utils::resolve_path(sandbox, file);
  if (!fs::exists(path)) {
    err = "ERROR: file not found: " + file;
    return false;
  }
  if (!utils::path_in_sandbox(sandbox, path)) {
    err = "ERROR: path outside sandbox";
    return false;
  }

  // parse_int_token quotes the rejected token itself, so "paste pom.xml abc"
  // reports 'abc' rather than a bare "expected a line number".
  const std::string tok = a2.substr(sp + 1);
  if (!parse_int_token(tok, line, err)) {
    err = "ERROR: " + err;
    return false;
  }
  return true;
}

//
// Command handlers
//

static std::string cmd_read(const std::string &sandbox, const std::string &a2) {
  std::string path;
  std::string err;
  int start = 1, end = 0;

  if (a2.empty()) {
    return "ERROR: usage: read <file> [line | start,end]";
  }

  auto sp = a2.find(' ');
  std::string file, range;
  if (sp == std::string::npos) {
    file = a2;
  } else {
    file = a2.substr(0, sp);
    range = a2.substr(sp + 1);
  }

  path = utils::resolve_path(sandbox, file);
  if (!fs::exists(path)) {
    return "ERROR: file not found: " + file;
  }
  if (!utils::path_in_sandbox(sandbox, path)) {
    return "ERROR: path outside sandbox";
  }

  auto lines = read_file_lines(path);
  if (lines.empty()) {
    return "OK: " + file + " is empty (0 lines)";
  }

  if (!range.empty()) {
    // A bare N names a single line; N,M names an inclusive range.
    if (!parse_line_token(range, start, end, err)) {
      return "ERROR: " + err;
    }
    if (start < 1 || end > (int)lines.size() || start > end) {
      return "ERROR: range " + range + " out of bounds (file has " +
             std::to_string(lines.size()) + " lines)";
    }
  } else {
    end = (int)lines.size();
  }

  std::string out = "OK: " + file + " (" + std::to_string(lines.size()) + " lines)\n";
  for (int i = start; i <= end; ++i) {
    out += format_line(i, lines[i - 1]) + "\n";
  }
  return out;
}

static std::string cmd_write(const std::string &sandbox, const std::string &a2) {
  std::string path, content;
  int start, end;
  std::string err;

  if (!parse_file_line_content(sandbox, a2, path, start, end, content, err)) {
    return err;
  }

  std::string file = fs::path(path).filename().string();
  auto lines = read_file_lines(path);
  // Writing replaces an existing line, so an empty file has nothing to replace
  // and no valid target. Reporting "out of range (1-0)" would describe a range
  // of negative width, so say plainly that the file is empty instead.
  if (lines.empty()) {
    return "ERROR: " + file + " is empty; cannot write " + range_label(start, end);
  }
  if (start < 1 || end > (int)lines.size() || start > end) {
    return "ERROR: " + range_label(start, end) + " out of range (1-" +
           std::to_string(lines.size()) + ")";
  }

  // A bare line number replaces that one line, exactly as before. A range
  // collapses start..end into the single supplied line of content.
  if (start == end) {
    lines[start - 1] = content;
  } else {
    lines.erase(lines.begin() + (start - 1), lines.begin() + end);
    lines.insert(lines.begin() + (start - 1), content);
  }

  if (!write_file_lines(path, lines)) {
    return "ERROR: failed to write file";
  }

  int count = end - start + 1;
  // Keep the single-line wording byte-identical to the old message; only the
  // new range form gains a count.
  std::string out = (count == 1 ? "OK: replaced line " + std::to_string(start)
                                : "OK: replaced " + std::to_string(count) +
                                      " lines " + std::to_string(start) +
                                      "-" + std::to_string(end)) +
                    " in " + file + "\n";
  out += show_context(lines, start, end);
  return out;
}

static std::string cmd_insert(const std::string &sandbox, const std::string &a2) {
  std::string path, content;
  int start, end;
  std::string err;

  if (!parse_file_line_content(sandbox, a2, path, start, end, content, err)) {
    return err;
  }

  auto lines = read_file_lines(path);
  // An insert happens at one position, so a range token just anchors on its
  // start. The upper bound is size+1 because appending after the last line is
  // a valid insertion point.
  if (start < 1 || start > (int)lines.size() + 1) {
    return "ERROR: line " + std::to_string(start) + " out of range (1-" +
           std::to_string(lines.size() + 1) + ")";
  }

  lines.insert(lines.begin() + (start - 1), content);
  if (!write_file_lines(path, lines)) {
    return "ERROR: failed to write file";
  }

  std::string file = fs::path(path).filename().string();
  std::string out = "OK: inserted at line " + std::to_string(start) + " in " + file + "\n";
  out += show_context(lines, start, start);
  return out;
}

static std::string cmd_delete(const std::string &sandbox, const std::string &a2) {
  std::string path;
  int start, end;
  std::string err;

  if (!parse_file_range(sandbox, a2, path, start, end, err)) {
    return err;
  }

  auto lines = read_file_lines(path);
  if (start < 1 || end > (int)lines.size() || start > end) {
    return "ERROR: range " + std::to_string(start) + "," + std::to_string(end) +
           " out of bounds (file has " + std::to_string(lines.size()) + " lines)";
  }

  int count = end - start + 1;
  lines.erase(lines.begin() + (start - 1), lines.begin() + end);
  if (!write_file_lines(path, lines)) {
    return "ERROR: failed to write file";
  }

  std::string file = fs::path(path).filename().string();
  std::string out = "OK: deleted " + std::to_string(count) + " line(s) " +
                    std::to_string(start) + "-" + std::to_string(end) + " from " + file + "\n";
  // show_context pads by 2 on each side itself, so give it one position to
  // centre on, clamped into the shortened file. Padding the range a second time
  // here widened the window from 5 lines to 8.
  int pos = std::max(1, std::min(start, (int)lines.size()));
  out += show_context(lines, pos, pos);
  return out;
}

static std::string cmd_copy(const std::string &sandbox, const std::string &a2) {
  std::string path;
  int start, end;
  std::string err;

  if (!parse_file_range(sandbox, a2, path, start, end, err)) {
    return err;
  }

  auto lines = read_file_lines(path);
  if (start < 1 || end > (int)lines.size() || start > end) {
    return "ERROR: range " + std::to_string(start) + "," + std::to_string(end) +
           " out of bounds (file has " + std::to_string(lines.size()) + " lines)";
  }

  std::string file = fs::path(path).filename().string();
  buffer_load(file, start, end, lines);

  return "OK: copied " + std::to_string(g_buffer.size()) + " line(s) from " +
         file + " (lines " + std::to_string(start) + "-" + std::to_string(end) + ")";
}

static std::string cmd_cut(const std::string &sandbox, const std::string &a2) {
  std::string path;
  int start, end;
  std::string err;

  if (!parse_file_range(sandbox, a2, path, start, end, err)) {
    return err;
  }

  auto lines = read_file_lines(path);
  if (start < 1 || end > (int)lines.size() || start > end) {
    return "ERROR: range " + std::to_string(start) + "," + std::to_string(end) +
           " out of bounds (file has " + std::to_string(lines.size()) + " lines)";
  }

  std::string file = fs::path(path).filename().string();
  buffer_load(file, start, end, lines);

  lines.erase(lines.begin() + (start - 1), lines.begin() + end);
  if (!write_file_lines(path, lines)) {
    return "ERROR: failed to write file";
  }
  std::string out = "OK: cut " + std::to_string(g_buffer.size()) + " line(s) from " +
                    file + " (lines " + std::to_string(start) + "-" + std::to_string(end) + ")\n";
  // Same single-position centre as cmd_delete: show_context adds the padding,
  // so pre-padding here would over-widen the window.
  int pos = std::max(1, std::min(start, (int)lines.size()));
  out += show_context(lines, pos, pos);
  return out;
}

static std::string cmd_paste(const std::string &sandbox, const std::string &a2) {
  std::string path;
  int line;
  std::string err;

  if (!parse_file_line(sandbox, a2, path, line, err)) {
    return err;
  }

  if (g_buffer.empty()) {
    return "ERROR: buffer is empty (use copy or cut first)";
  }

  auto lines = read_file_lines(path);
  if (line < 1 || line > (int)lines.size() + 1) {
    return "ERROR: line " + std::to_string(line) + " out of range (1-" +
           std::to_string(lines.size() + 1) + ")";
  }

  int idx = line - 1;
  for (int i = (int)g_buffer.size() - 1; i >= 0; --i) {
    lines.insert(lines.begin() + idx, g_buffer[i]);
  }
  if (!write_file_lines(path, lines)) {
    return "ERROR: failed to write file";
  }

  std::string file = fs::path(path).filename().string();
  int paste_end = line + (int)g_buffer.size() - 1;
  std::string out = "OK: pasted " + std::to_string(g_buffer.size()) + " line(s) from " +
                    buffer_provenance() + " at line " + std::to_string(line) +
                    " in " + file + "\n";
  out += show_context(lines, line, paste_end);
  return out;
}

static std::string cmd_show() {
  if (g_buffer.empty()) {
    return "Buffer is empty.";
  }
  std::string out = "Buffer (" + std::to_string(g_buffer.size()) + " lines):\n";
  for (int i = 0; i < (int)g_buffer.size(); ++i) {
    out += format_line(i + 1, g_buffer[i]) + "\n";
  }
  return out;
}

static std::string cmd_clear() {
  // buffer_clear() drops the buffered lines and their provenance together, so a
  // later operation can never report a source that is no longer buffered.
  buffer_clear();
  return "Buffer cleared.";
}

//
// Main dispatch
//

std::string line_edit_exec(const std::string &sandbox, const std::string &a1, const std::string &a2) {
  if (a1 == "read") return cmd_read(sandbox, a2);
  if (a1 == "write") return cmd_write(sandbox, a2);
  if (a1 == "insert") return cmd_insert(sandbox, a2);
  if (a1 == "delete") return cmd_delete(sandbox, a2);
  if (a1 == "copy") return cmd_copy(sandbox, a2);
  if (a1 == "cut") return cmd_cut(sandbox, a2);
  if (a1 == "paste") return cmd_paste(sandbox, a2);
  if (a1 == "show") return cmd_show();
  if (a1 == "clear") return cmd_clear();
  return "ERROR: unknown line_edit command: " + a1 +
         " (use read|write|insert|delete|copy|cut|paste|show|clear)";
}