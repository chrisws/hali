// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <string>
#include <fstream>
#include <format>
#include <filesystem>
#include <vector>
#include <utility>
#include <system_error>
#include <ios>
#include <iterator>
#include <chrono>
#include <ctime>
#include <sstream>

#include <algorithm>
#include <vector>

#include "file.h"
#include "util/string_utils.h"
#include "patch.h"
#include "ui/icon.h"
#include "util/logging.h"
#include "util/file_ext.h"
#include "tools/sysinfo.h"

namespace fs = std::filesystem;

//
// Defense-in-depth: sandbox root for internal path validation
//
static std::string sandbox_root_;

void set_sandbox_root(const std::string &root) {
  sandbox_root_ = root;
}

static bool path_is_valid(const std::string &path) {
  if (sandbox_root_.empty()) return true;  // not configured, skip check
  std::error_code ec;
  auto base   = fs::canonical(sandbox_root_, ec);
  if (ec) return false;
  auto target = fs::weakly_canonical(path, ec);
  if (ec) return false;
  std::string bstr = base.string() + "/";
  std::string tstr = target.string();
  return tstr == base.string() || tstr.compare(0, bstr.size(), bstr) == 0;
}

static bool isBraceLanguage(const fs::path &path) {
  return file_ext::is_brace(path.extension().string());
}

//
// Check if a string has balanced braces and parentheses
//
static std::pair<int, int> getBraceCounts(const std::string& code) {
  int braceCount = 0;
  int parenCount = 0;
  bool inString = false;
  char stringChar = 0;

  for (size_t i = 0; i < code.length(); ++i) {
    char c = code[i];

    // Handle string literals
    if (!inString && (c == '"' || c == '\'')) {
      inString = true;
      stringChar = c;
      continue;
    }

    if (inString) {
      if (c == stringChar && (i == 0 || code[i-1] != '\\')) {
        inString = false;
        stringChar = 0;
      }
      continue;
    }

    if (c == '{') braceCount++;
    else if (c == '}') braceCount--;
    else if (c == '(') parenCount++;
    else if (c == ')') parenCount--;

    if (braceCount < 0 || parenCount < 0) {
      break;
    }
  }

  return {braceCount, parenCount};
}

bool isBalanced(const std::string& code) {
  auto [braceCount, parenCount] = getBraceCounts(code);
  return braceCount == 0 && parenCount == 0;
}

//
// True when position i begins a line in text.
//
// Structural markers must sit at column 0. The parser used to test them at
// every character position, so a banner rule such as a printf summary line
// inside a patch body was read as a separator and truncated the blocks.
//
bool markerAtLineStart(const std::string &text, size_t i) {
  return (i == 0) || (text[i - 1] == '\n');
}
//
// True when the boundary marker at i occupies its whole line, trailing spaces
// allowed. A longer run of '=' is a banner, not a separator.
//
bool isBoundaryLine(const std::string &text, size_t i) {
  size_t j = i + PATCH_BOUNDARY.length();
  while (j < text.length() && text[j] == ' ') {
    j++;
  }
  return (j == text.length()) || (text[j] == '\n');
}
//
// True when text carries a conflict marker on a line of its own.
//
bool hasConflictMarker(const std::string &text) {
  for (size_t i = 0; i < text.length(); ++i) {
    if (!markerAtLineStart(text, i)) {
      continue;
    }
    if (text.compare(i, PATCH_BOUNDARY.length(), PATCH_BOUNDARY) == 0 &&
        isBoundaryLine(text, i)) {
      return true;
    }
    if (text.compare(i, PATCH_BEGIN.length(), PATCH_BEGIN) == 0) {
      return true;
    }
    if (text.compare(i, PATCH_END.length(), PATCH_END) == 0) {
      return true;
    }
  }
  return false;
}
//
// Parse patch_str to extract OLD and NEW blocks
//
std::pair<std::string, std::string> parsePatch(const std::string &patch_str) {
  std::string old_block;
  std::string new_block;
  bool in_old = false;
  bool in_new = false;

  for (size_t i = 0; i < patch_str.length(); ++i) {
    if (markerAtLineStart(patch_str, i) &&
        patch_str.substr(i, PATCH_BEGIN.length()) == PATCH_BEGIN) {
      in_old = true;
      in_new = false;
      i += PATCH_BEGIN.length();
      while (i < patch_str.length() && patch_str[i] != '\n') i++;
      continue;
    }

    if (markerAtLineStart(patch_str, i) &&
        isBoundaryLine(patch_str, i) &&
        patch_str.substr(i, PATCH_BOUNDARY.length()) == PATCH_BOUNDARY) {
      in_old = false;
      in_new = true;
      i += PATCH_BOUNDARY.length();
      while (i < patch_str.length() && patch_str[i] != '\n') i++;
      continue;
    }

    if (markerAtLineStart(patch_str, i) &&
        patch_str.substr(i, PATCH_END.length()) == PATCH_END) {
      in_new = false;
      i += PATCH_END.length();
      while (i < patch_str.length() && patch_str[i] != '\n') i++;
      continue;
    }

    if (in_old) {
      old_block += patch_str[i];
    } else if (in_new) {
      new_block += patch_str[i];
    }
  }

  // Strip trailing newlines that are artifacts of the line-based marker format
  while (!old_block.empty() && old_block.back() == '\n') {
    old_block.pop_back();
  }
  while (!new_block.empty() && new_block.back() == '\n') {
    new_block.pop_back();
  }

  return {old_block, new_block};
}

//
// Count occurrences of a string in a text
//
static size_t countOccurrences(const std::string& text, const std::string& pattern) {
  size_t count = 0;
  size_t pos = 0;
  while ((pos = text.find(pattern, pos)) != std::string::npos) {
    count++;
    pos += pattern.length();
  }
  return count;
}

//
// Replace all occurrences of old_block with new_block in text
//
static std::string replaceAll(std::string text, const std::string& old_block, const std::string& new_block) {
  size_t pos = 0;
  while ((pos = text.find(old_block, pos)) != std::string::npos) {
    text.replace(pos, old_block.length(), new_block);
    pos += new_block.length();
  }
  return text;
}

//
// Append data to a file
// Similar to tool_write but uses append mode
//
std::string tool_append(const std::string &path, const std::string &data) {
  if (!path_is_valid(path)) {
    return "ERROR: path outside sandbox";
  }
  fs::path p(path);


  // File must already exist
  if (!fs::exists(p)) {
    return "ERROR: file not found: " + path;
  }
  // Check for
  bool skip_balance = data.find("--no-balance-check") != std::string::npos;
  std::string write_data = data;
  if (skip_balance) {
    // Strip the flag from the data before writing
    size_t pos = write_data.find("--no-balance-check");
    write_data.erase(pos, 19);
    // Clean up any leftover whitespace
    while (!write_data.empty() && (write_data.front() == ' ' || write_data.front() == '\t')) {
      write_data.erase(write_data.begin());
    }
  }

  // Read the current file contents once; reused for the separator decision
  // below and for brace-balance validation.
  std::string existing;

  {
    std::ifstream in(path, std::ios::binary);
    if (in) {
      existing.assign((std::istreambuf_iterator<char>(in)),
                      std::istreambuf_iterator<char>());
    }
  }

  // Glue-free append: when the file already has content but does not end in a
  // newline, terminate the pending line first so the appended text starts on a
  // fresh line instead of being concatenated onto the previous one.
  if (!existing.empty() && !write_data.empty() && existing.back() != '\n') {
    write_data.insert(write_data.begin(), '\n');
  }

  // For brace languages, validate the *resulting* file (existing + append)
  // rather than the appended chunk in isolation. This allows appending
  // closing braces that match openers already in the file.
  if (isBraceLanguage(p) && !skip_balance) {
    if (!isBalanced(existing + write_data)) {
      return "ERROR: resulting file would have unbalanced braces";
    }
  }


  // Open file in append mode
  std::ofstream f(path, std::ios::binary | std::ios::app);

  if (f) {
    f.write(write_data.data(), static_cast<std::streamsize>(write_data.size()));
  }
  return f && f.good() ? "OK: appended to " + path : "ERROR: append failed for " + path;
}

//
// Main patch validation function
//
std::string tool_patch_validate(const std::string& filename, const std::string& patch_str) {
  std::string result;

  std::ifstream file(filename);
  if (file) {
    std::string file_content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    file.close();

    // Check for conflict markers in the file itself. Only markers on a line of
    // their own count, so a banner rule inside the source is not a conflict.
    if (hasConflictMarker(file_content)) {
      result = "File contains conflict markers.";
    } else {
      auto [old_block, new_block] = parsePatch(patch_str);
      if (!old_block.empty() && !new_block.empty()) {
        auto [oldBraceCount, oldParenCount] = getBraceCounts(old_block);
        auto [newBraceCount, newParenCount] = getBraceCounts(new_block);
        if ((newBraceCount != 0 || newParenCount != 0) && (oldBraceCount != newBraceCount)) {
          result = "NEW block has unbalanced braces or parentheses.";
        }
      } else if (new_block.empty()) {
        result = "NEW block is empty.";
      }
    }
  }

  return result;
}

//
// Main patch validation function
//
std::string tool_patch(const std::string& filename, const std::string& patch_str) {
  if (!path_is_valid(filename)) {
    return "ERROR: path outside sandbox";
  }
  // Read the target file
  std::ifstream file(filename);
  if (!file) {
    return "ERROR: Cannot open file " + filename + " for reading.";
  }
  std::string file_content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  file.close();

  // Parse the patch
  auto [old_block, new_block] = parsePatch(patch_str);

  // Validate OLD block is not empty
  if (old_block.empty()) {
    return "ERROR: OLD block is empty. Cannot patch.";
  }

  // Search for OLD block as exact, single match
  size_t count = countOccurrences(file_content, old_block);

  if (count == 0) {
    return "ERROR: OLD block not found verbatim in " + filename +
           " — re-quote it exactly. Tip: use TOOL:LINE_EDIT copy <file> <start>,<end>"
           " to grab the exact lines, then TOOL:LINE_EDIT show to inspect them.";
  }

  if (count > 1) {
    return "ERROR: OLD block found " + std::to_string(count) + " times in " + filename + ". Cannot determine which to replace.";
  }

  // Apply the patch
  std::string patched_content = replaceAll(file_content, old_block, new_block);

  // Write the patched content back to the file
  std::ofstream out_file(filename);
  if (!out_file) {
    return "ERROR: Cannot write to file " + filename;
  }
  out_file << patched_content;
  out_file.close();

  return "OK: Patch applied to " + filename;
}

//
// Check for non-ASCII bytes in source code (indicates LLM unicode corruption)
//
static std::string check_non_ascii(const std::string &data) {
  int count = 0;
  size_t first_pos = std::string::npos;
  for (size_t i = 0; i < data.size(); ++i) {
    if (static_cast<unsigned char>(data[i]) > 127) {
      if (first_pos == std::string::npos) first_pos = i;
      count++;
    }
  }
  if (count == 0) return "";
  return std::format("Warning: {} non-ASCII byte(s) detected (first at offset {})"
                     " — possible LLM unicode corruption", count, first_pos);
}

//
// tool_write_validate
//
std::string tool_write_validate(const std::string &path, const std::string &data,
                                int size_warn) {
  std::string result;
  fs::path p(path);

  if (fs::exists(p)) {
    auto old_size = fs::file_size(p);
    if (old_size > 0 && data.size() < old_size * 0.5) {
      result = "Warning: content shrinks by more than 50%";
    } else if (old_size > static_cast<uintmax_t>(size_warn)) {
      result = "Warning: old content is > " + std::to_string(size_warn) + " bytes";
    }
  }

  if (utils::is_blank(result) && isBraceLanguage(p) && !isBalanced(data)) {
    result  = "Warning: file has unbalanced braces";
  }

  if (utils::is_blank(result)) {
    if (hasConflictMarker(data)) {
      return "Warning: data contains patch conflict markers.";
    }
  }

  // Check for non-ASCII corruption in code files
  if (utils::is_blank(result) && isBraceLanguage(p)) {
    result = check_non_ascii(data);
  }

  return result;
}

//
// tool_write
//
std::string tool_write(const std::string &path, const std::string &data) {
  if (!path_is_valid(path)) {
    return "ERROR: path outside sandbox";
  }
  fs::path p(path);

  // Create parent directories if needed
  if (p.has_parent_path()) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
  }

  // Write the file
  std::ofstream f(path, std::ios::binary | std::ios::trunc);

  if (f) {
    f.write(data.data(), static_cast<std::streamsize>(data.size()));
  }
  return f && f.good() ? "OK: written to " + path : "ERROR: write failed for " + path;
}

//
// tool_write_backup
// Backs up an existing file to backup_path, appending a unique
// timestamp suffix to the filename to prevent overwriting previous backups.
// e.g. backup_path="/backups/file.cpp" -> /backups/file.cpp.20260115_143022_482917
//
std::string tool_write_backup(const std::string &backup_path, const std::string &path) {
  if (!path_is_valid(path)) {
    return "ERROR: path outside sandbox";
  }
  fs::path source(path);

  // Verify the source file exists
  if (!fs::exists(source)) {
    return "new file, nothing to backup: " + path;
  }

  // Generate unique suffix: YYYYMMDD_HHMMSS_uuuuuu
  auto now = std::chrono::system_clock::now();
  auto tt = std::chrono::system_clock::to_time_t(now);
  long micros = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count() % 1000000;

  std::tm tm{};
  localtime_r(&tt, &tm);
  char ts[32];
  std::strftime(ts, sizeof(ts), "%Y%m%d_%H%M%S", &tm);

  std::string unique_suffix = std::string(ts) + "_" + std::to_string(micros);

  // Build final backup filename by appending the unique suffix
  // Use filename only (strip directory components from path)
  std::string final_name = backup_path + "/" + source.filename().string() + "." + unique_suffix;

  // Create parent directories if needed
  fs::path bp(backup_path);
  if (bp.has_parent_path()) {
    std::error_code ec;
    fs::create_directories(bp.parent_path(), ec);
  }

  // Copy source to backup location
  std::error_code ec;
  fs::copy_file(source, fs::path(final_name), fs::copy_options::overwrite_existing, ec);
  if (ec) {
    return "copy failed: " + ec.message();
  }

  return "created at " + final_name;
}

//
// tool_move - move a file from src to dst within the sandbox
//
std::string tool_move(const std::string &src, const std::string &dst) {
  if (!path_is_valid(src)) {
    return "ERROR: source path outside sandbox";
  }
  if (!path_is_valid(dst)) {
    return "ERROR: destination path outside sandbox";
  }

  fs::path s(src);
  fs::path d(dst);

  // Source must exist
  if (!fs::exists(s)) {
    return "ERROR: source file not found: " + src;
  }

  // Destination must not already exist
  if (fs::exists(d)) {
    return "ERROR: destination already exists: " + dst;
  }


  if (d.has_parent_path() && !fs::exists(d.parent_path())) {
    std::error_code ec2;
    fs::create_directories(d.parent_path(), ec2);
    if (ec2) {
      return "ERROR: cannot create parent dir: " + d.parent_path().string();
    }
  }
  std::error_code ec;
  fs::rename(s, d, ec);
  if (ec) {
    return "ERROR: move failed: " + ec.message();
  }

  return "OK: moved " + src + " -> " + dst;
}

//
// read_file - read a file up to MAX_READ_SIZE bytes
//
static constexpr size_t MAX_READ_SIZE = 32 * 1024; // 32 KB

std::string read_file(const std::string &path) {
  std::error_code ec;
  auto size = fs::file_size(path, ec);
  if (ec) {
    return "ERROR: cannot open [" + path + "]";
  }
  if (size > MAX_READ_SIZE) {
    return std::format("ERROR: file too large (%zu bytes). Use TOOL:READ with --lines=<start>,<end> to read specific sections.", size);
  }
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    return "ERROR: cannot open [" + path + "]";
  }
  std::ostringstream oss; oss << f.rdbuf();
  return oss.str();
}

//
// read_file_range - read a specific line range from a file (1-based, inclusive)
//
std::string read_file_range(const std::string &path, int start_line, int end_line) {
  if (start_line < 1 || end_line < start_line) {
    return "ERROR: invalid line range " + std::to_string(start_line) + "," + std::to_string(end_line);
  }
  std::ifstream f(path);
  if (!f) {
    return "ERROR: cannot open [" + path + "]";
  }
  std::string line;
  int lineno = 0;
  std::ostringstream oss;
  while (std::getline(f, line)) {
    lineno++;
    if (lineno >= start_line && lineno <= end_line) {
      oss << line << "\n";
    }
    if (lineno > end_line) {
      break;
    }
  }
  if (oss.str().empty()) {
    return "ERROR: no lines in range " + std::to_string(start_line) + "," + std::to_string(end_line);
  }
  return oss.str();
}

//

// make_dir - create a directory (and parents), returns result message
//

std::string make_dir(const std::string &path) {
  try {
    std::filesystem::path p(path);
    if (fs::exists(p)) {

      return "OK: already exists: " + path;
    }
    std::error_code ec;


    if (fs::create_directories(p, ec)) { return "OK: created " + path; }
    return "ERROR: mkdir failed for " + path;
  }
  catch (const std::filesystem::filesystem_error &e) {
    log_write(LEVEL_DEBUG, "agent", "mkdir failed [%s]", e.what());

    return "ERROR: mkdir failed for " + path;
  }
}

//
// list_dir - list directory contents, directories in [brackets]
//
std::string list_dir(const std::string &path) {
  return list_dir(path, ListFlags{});
}

//
// list_dir with flags: --long, --sort, --all, --max
//
struct DirEntry {
  std::string name;
  bool is_dir = false;
  off_t size = 0;
  std::time_t mtime = 0;
  mode_t perms = 0;
};

std::string list_dir(const std::string &path, const ListFlags &flags) {
  std::error_code ec;
  auto it = fs::directory_iterator(path, ec);
  if (ec) {
    return "ERROR: no such directory: " + path;
  }
  std::vector<DirEntry> entries;
  for (const auto &e : it) {
    std::string name = e.path().filename().string();
    if (name.empty()) continue;
    if (name[0] == '.' && !flags.all) continue;
    DirEntry de;
    de.name = name;
    de.is_dir = e.is_directory();
    std::error_code ec2;
    auto st = e.status(ec2);
    if (!ec2) {
      de.size = fs::file_size(e.path(), ec2);
      auto t = fs::last_write_time(e.path(), ec2);
      de.mtime = std::chrono::duration_cast<std::chrono::seconds>(t.time_since_epoch()).count();
      de.perms = static_cast<mode_t>(static_cast<int>(st.permissions()));
    }
    entries.push_back(std::move(de));
  }
  // Sort
  if (flags.sort_by == "size") {
    std::sort(entries.begin(), entries.end(),
              [](const DirEntry &a, const DirEntry &b) {
                if (a.size != b.size) return a.size > b.size;
                return a.name < b.name;
              });
  } else if (flags.sort_by == "time") {
    std::sort(entries.begin(), entries.end(),
              [](const DirEntry &a, const DirEntry &b) {
                if (a.mtime != b.mtime) return a.mtime > b.mtime;
                return a.name < b.name;
              });
  } else {
    std::sort(entries.begin(), entries.end(),
              [](const DirEntry &a, const DirEntry &b) { return a.name < b.name; });
  }
  // Cap
  bool truncated = false;
  if (static_cast<int>(entries.size()) > flags.max_entries) {
    entries.resize(flags.max_entries);
    truncated = true;
  }
  // Format
  std::ostringstream oss;
  for (const auto &de : entries) {
    if (flags.long_format) {
      std::string perm_str = de.is_dir ? "d---------" : format_permissions(de.perms);
      char time_buf[32];
      std::tm tm_buf;
      localtime_r(&de.mtime, &tm_buf);
      strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M", &tm_buf);
      oss << perm_str << " " << human_size(de.size) << " " << time_buf << " "
          << (de.is_dir ? "[" + de.name + "]" : de.name) << "\n";
    } else {
      oss << (de.is_dir ? "[" + de.name + "]" : de.name) << "\n";
    }
  }
  if (truncated) {
    oss << "... (truncated at " << flags.max_entries << " entries)\n";
  }
  const auto result = oss.str();
  return utils::is_blank(result) ? "[.]" : result;
}

//
// Parses raw chat text (as saved by the KV-cache failsafe) and formats
// it into a SESSION.md document suitable for session restoration.
//
// The raw format uses "You:" and "Hali:" prefixes, with emoji markers:
//   🤔 ▏  - thinking blocks (skipped)
//   🔧 ▏→ - tool actions (collected as pending actions)
//   ⚡ ▏  - error messages (collected)
//
std::string format_session_md(const std::vector<std::string> &lines) {
  static constexpr std::string ARROW = "→ ";
  std::string last_user_msg;
  std::vector<std::string> pending_actions;
  std::vector<std::string> errors;
  std::vector<std::string> last_output;
  std::vector<std::string> current_output;
  bool in_hali = false;

  for (const auto &line : lines) {
    if (utils::starts_with(line, "You:")) {
      if (in_hali && !current_output.empty()) {
        last_output = current_output;
        current_output.clear();
      }
      in_hali = false;

      std::string msg = utils::trim(line.substr(4));
      if (!utils::starts_with(msg, "/")) {
        last_user_msg = msg;
      }
    } else if (utils::starts_with(line, "Hali:")) {
      if (in_hali && !current_output.empty()) {
        last_output = current_output;
        current_output.clear();
      }
      in_hali = true;

      std::string rest = utils::trim(line.substr(5));
      if (!rest.empty()) {
        current_output.push_back(rest);
      }
    } else if (in_hali) {
      if (utils::starts_with(line, ICON_THINK)) {
        // thinking block - skip
      } else if (utils::starts_with(line, ICON_TOOL)) {
        std::string action = line;
        auto arrow_pos = action.find(ARROW);
        if (arrow_pos != std::string::npos) {
          action = utils::trim(action.substr(arrow_pos + ARROW.size()));
        }
        pending_actions.push_back(action);
      } else if (utils::starts_with(line, ICON_ERR)) {
        errors.push_back(utils::trim(line.substr(ICON_ERR.size())));
      } else if (!utils::is_blank(line)) {
        current_output.push_back(line);
      }
    }
  }

  if (in_hali && !current_output.empty()) {
    last_output = current_output;
  }

  // Build SESSION.md
  std::string result;
  result += "# Session State Snapshot\n";

  auto now = std::chrono::system_clock::now();
  auto tt = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
  localtime_r(&tt, &tm);
  char ts[32];
  std::strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm);
  result += "**Timestamp:** " + std::string(ts) + "\n";

  result += "**Current Task:** " + (last_user_msg.empty() ? "(unknown)" : last_user_msg) + "\n";

  result += "**Pending Actions:**\n";
  if (pending_actions.empty()) {
    result += "- (none)\n";
  } else {
    for (const auto &a : pending_actions) {
      result += "- " + a + "\n";
    }
  }

  if (!errors.empty()) {
    result += "**Errors:**\n";
    for (const auto &e : errors) {
      result += "- " + e + "\n";
    }
  }

  result += "**Last Output:**\n";
  if (last_output.empty()) {
    result += "(none)\n";
  } else {
    for (const auto &o : last_output) {
      result += o + "\n";
    }
  }

  return result;
}
