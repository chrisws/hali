// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include "audit.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "util/file_ext.h"
#include <string>
#include <vector>
#include <utility>
#include <system_error>

#include "util/json.h"
#include "util/project.h"

namespace fs = std::filesystem;

//
// ── Per-file metrics ──────────────────────────────────────────────────────
//
struct FileMetrics {
  std::string path;
  ProjectLanguage language = ProjectLanguage::NONE;
  int total_lines = 0;
  int longest_line_len = 0;
  int longest_line_num = 0;
  int include_count = 0;
  int ifdef_count = 0;
  int define_count = 0;
  int max_nesting = 0;
  int max_nesting_line = 0;
  int longest_func_lines = 0;
  int longest_func_start = 0;
  int switch_case_max = 0;
  int switch_case_line = 0;
  int max_params = 0;
  int max_params_line = 0;
  long file_bytes = 0;
};

//
// ── Per-line scan state (shared between helpers) ──────────────────────────
//
struct LineScanState {
  int nesting = 0;
  int func_start = -1;
  int in_func = 0;
  std::vector<int> ns_braces;
  bool pending_ns = false;
  std::vector<int> type_braces;
  bool pending_type = false;
  int switch_depth = 0;
  int switch_cases = 0;
  int switch_start = 0;
  int param_commas = 0;
  int param_paren_depth = 0;
  bool in_params = false;
};

//
// ── Type declaration detection ─────────────────────────────────────────────
//
// Returns true if the trimmed line is a type body declaration
// (class, interface, enum, record, struct, union, @interface).
// Forward declarations ending in ';' are excluded.
//
static bool is_type_decl_line(const std::string &line) {
  size_t pos = line.find_first_not_of(" \t");
  if (pos == std::string::npos) {
    return false;
  }
  std::string s = line.substr(pos);
  static const std::string mods[] = {
    "public ", "protected ", "private ", "abstract ",
    "static ", "final ", "strictfp ", "sealed ",
    "non-sealed ", "transient ", "volatile ",
    "data ", "open ", "inner ", "external "
  };
  for (int pass = 0; pass < 8; ++pass) {
    bool stripped = false;
    for (const auto &mod : mods) {
      if (s.rfind(mod, 0) == 0) {
        s = s.substr(mod.size());
        size_t p2 = s.find_first_not_of(" \t");
        if (p2 == std::string::npos) {
          return false;
        }
        s = s.substr(p2);
        stripped = true;
        break;
      }
    }
    if (!stripped) {
      break;
    }
  }
  bool is_type = s.rfind("class ", 0) == 0 ||
                 s.rfind("interface ", 0) == 0 ||
                 s.rfind("enum ", 0) == 0 ||
                 s.rfind("record ", 0) == 0 ||
                 s.rfind("@interface ", 0) == 0 ||
                 s.rfind("struct ", 0) == 0 ||
                 s.rfind("union ", 0) == 0 ||
                 s.rfind("object ", 0) == 0;
  if (!is_type) {
    return false;
  }
  // Forward declarations (C++) end with ';' — not a type body
  size_t last = s.find_last_not_of(" \t");
  if (last != std::string::npos && s[last] == ';') {
    return false;
  }
  return true;
}

//
// ── Brace / nesting / function-span tracking ──────────────────────────────
//
static void update_brace_tracking(const std::string &line, int line_num,
                                  LineScanState &st, FileMetrics &m) {
  bool in_str = false;
  bool in_char = false;
  bool in_comment = false;
  for (size_t i = 0; i < line.size(); ++i) {
    char c = line[i];
    if (in_comment) {
      continue;
    }
    if (in_str) {
      if (c == '\\' && i + 1 < line.size()) {
        ++i;
      } else if (c == '"') {
        in_str = false;
      }
      continue;
    }
    if (in_char) {
      if (c == '\\' && i + 1 < line.size()) {
        ++i;
      } else if (c == '\'') {
        in_char = false;
      }
      continue;
    }
    if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') {
      in_comment = true;
      continue;
    }
    if (c == '"') {
      in_str = true;
      continue;
    }
    if (c == '\'') {
      in_char = true;
      continue;
    }
    if (c == '{') {
      ++st.nesting;
      if (st.pending_ns) {
        st.ns_braces.push_back(st.nesting);
        st.pending_ns = false;
      }
      if (st.pending_type) {
        st.type_braces.push_back(st.nesting);
        st.pending_type = false;
      }
      int eff_depth = st.nesting
                     - static_cast<int>(st.ns_braces.size())
                     - static_cast<int>(st.type_braces.size());
      if (eff_depth > m.max_nesting) {
        m.max_nesting = eff_depth;
        m.max_nesting_line = line_num;
      }
      if (eff_depth == 1 && st.func_start == -1) {
        st.func_start = line_num;
        st.in_func = 1;
      } else if (st.in_func > 0) {
        ++st.in_func;
      }
    } else if (c == '}') {
      if (st.in_func > 0) {
        --st.in_func;
        if (st.in_func == 0 && st.func_start > 0) {
          int func_len = line_num - st.func_start + 1;
          if (func_len > m.longest_func_lines) {
            m.longest_func_lines = func_len;
            m.longest_func_start = st.func_start;
          }
          st.func_start = -1;
        }
      }
      if (!st.ns_braces.empty() && st.nesting == st.ns_braces.back()) {
        st.ns_braces.pop_back();
      }
      if (!st.type_braces.empty() && st.nesting == st.type_braces.back()) {
        st.type_braces.pop_back();
      }
      if (st.nesting > 0) {
        --st.nesting;
      }
    }
  }
}

//
// ── Parameter-count tracking ───────────────────────────────────────────────
//
static void update_param_tracking(const std::string &line, int line_num,
                                  LineScanState &st, FileMetrics &m) {
  bool in_str = false;
  bool in_char = false;
  bool in_comment = false;
  for (size_t i = 0; i < line.size(); ++i) {
    char c = line[i];
    if (in_comment) {
      continue;
    }
    if (in_str) {
      if (c == '\\' && i + 1 < line.size()) {
        ++i;
      } else if (c == '"') {
        in_str = false;
      }
      continue;
    }
    if (in_char) {
      if (c == '\\' && i + 1 < line.size()) {
        ++i;
      } else if (c == '\'') {
        in_char = false;
      }
      continue;
    }
    if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') {
      in_comment = true;
      continue;
    }
    if (c == '"') {
      in_str = true;
      continue;
    }
    if (c == '\'') {
      in_char = true;
      continue;
    }
    if (c == '(') {
      ++st.param_paren_depth;
      if (st.param_paren_depth == 1) {
        st.in_params = true;
        st.param_commas = 0;
      }
    } else if (c == ')') {
      if (st.param_paren_depth == 1) {
        st.in_params = false;
        int params = st.param_commas + 1;
        if (params > m.max_params) {
          m.max_params = params;
          m.max_params_line = line_num;
        }
      }
      if (st.param_paren_depth > 0) {
        --st.param_paren_depth;
      }
    } else if (c == ',' && st.in_params && st.param_paren_depth == 1) {
      ++st.param_commas;
    }
  }
}

//
// ── Scan a single file ─────────────────────────────────────────────────────
//
static FileMetrics scan_file(const std::string &path, ProjectLanguage lang) {
  FileMetrics m;
  m.path = path;
  m.language = lang;
  std::error_code ec;
  m.file_bytes = static_cast<long>(fs::file_size(path, ec));

  std::ifstream f(path);
  if (!f) {
    return m;
  }

  LineScanState st;
  std::string line;
  int line_num = 0;

  while (std::getline(f, line)) {
    ++line_num;
    m.total_lines++;

    if (static_cast<int>(line.size()) > m.longest_line_len) {
      m.longest_line_len = static_cast<int>(line.size());
      m.longest_line_num = line_num;
    }

    std::string trimmed;
    {
      auto pos = line.find_first_not_of(" \t");
      if (pos != std::string::npos) {
        trimmed = line.substr(pos);
      }
    }

    if (lang == ProjectLanguage::JAVA || lang == ProjectLanguage::KOTLIN) {
      if (trimmed.rfind("import ", 0) == 0) {
        m.include_count++;
      }
    } else {
      if (trimmed.rfind("#include", 0) == 0) {
        m.include_count++;
      } else if (trimmed.rfind("#ifdef", 0) == 0 ||
                 trimmed.rfind("#ifndef", 0) == 0 ||
                 trimmed.rfind("#if ", 0) == 0) {
        m.ifdef_count++;
      } else if (trimmed.rfind("#define", 0) == 0) {
        m.define_count++;
      }

      if (trimmed.rfind("namespace", 0) == 0 ||
          trimmed.rfind("inline namespace", 0) == 0) {
        st.pending_ns = true;
      }
    }

    if (is_type_decl_line(trimmed)) {
      st.pending_type = true;
    }

    update_brace_tracking(line, line_num, st, m);

    if (trimmed.rfind("switch", 0) == 0) {
      st.switch_depth = st.nesting;
      st.switch_cases = 0;
      st.switch_start = line_num;
    }
    if (st.switch_depth > 0 && trimmed.rfind("case", 0) == 0) {
      ++st.switch_cases;
      if (st.switch_cases > m.switch_case_max) {
        m.switch_case_max = st.switch_cases;
        m.switch_case_line = st.switch_start;
      }
    }
    if (st.switch_depth > 0 && st.nesting < st.switch_depth) {
      st.switch_depth = 0;
    }

    update_param_tracking(line, line_num, st, m);
  }

  return m;
}

//
// ── Convert metrics to issues ──────────────────────────────────────────────
//
static void metrics_to_issues(const FileMetrics &m, std::vector<AuditIssue> &out) {
  auto add = [&](const std::string &sev, int ln, const std::string &msg,
                 const std::string &why) {
    out.push_back({m.path, ln, sev, msg, why});
  };

  // File length
  if (m.total_lines > 2000) {
    add("high", 1, std::to_string(m.total_lines) + " lines — very large file",
        "Exceeds typical context windows; the agent cannot see the whole file "
        "at once, making cross-reference edits and refactors error-prone.");
  } else if (m.total_lines > 1000) {
    add("medium", 1, std::to_string(m.total_lines) + " lines — large file",
        "Large files consume significant context, leaving less room for "
        "reasoning and multi-file edits in a single turn.");
  }

  // Estimated token count (~4 chars per token)
  long est_tokens = m.file_bytes / 4;
  if (est_tokens > 15000) {
    add("high", 1, "~" + std::to_string(est_tokens) + " tokens — heavy context load",
        "Reading this file alone uses most of the available context, "
        "forcing KV flushes when combined with other files.");
  } else if (est_tokens > 8000) {
    add("medium", 1, "~" + std::to_string(est_tokens) + " tokens — large file",
        "Substantial context cost per read; limits how many files the agent "
        "can hold in working memory simultaneously.");
  }

  // Longest line
  if (m.longest_line_len > 200) {
    add("high", m.longest_line_num,
        "line is " + std::to_string(m.longest_line_len) + " chars",
        "Very long lines are harder to parse and may be truncated by tools; "
        "they also obscure logic that would be clearer on multiple lines.");
  } else if (m.longest_line_len > 150) {
    add("medium", m.longest_line_num,
        "line is " + std::to_string(m.longest_line_len) + " chars",
        "Long lines reduce readability and make targeted edits (patch/replace) "
        "more fragile.");
  }

  // Nesting depth
  if (m.max_nesting > 8) {
    add("high", m.max_nesting_line,
        "nesting depth " + std::to_string(m.max_nesting),
        "Deep nesting makes control flow hard to follow; the agent must track "
        "many open scopes simultaneously, increasing the chance of "
        "misplaced braces or logic errors.");
  } else if (m.max_nesting > 6) {
    add("medium", m.max_nesting_line,
        "nesting depth " + std::to_string(m.max_nesting),
        "Moderate nesting adds cognitive load when reasoning about edge cases "
        "and interaction between branches.");
  }

  // Longest function
  if (m.longest_func_lines > 200) {
    add("high", m.longest_func_start,
        "function spans " + std::to_string(m.longest_func_lines) + " lines",
        "Very long functions are hard to modify safely; the agent must hold "
        "the entire body in context to make a change, and small edits risk "
        "breaking unrelated logic within the same function.");
  } else if (m.longest_func_lines > 100) {
    add("medium", m.longest_func_start,
        "function spans " + std::to_string(m.longest_func_lines) + " lines",
        "Long functions are harder to test in isolation and increase the "
        "blast radius of any edit within them.");
  }

  // Include / import count
  {
    bool is_jvm = (m.language == ProjectLanguage::JAVA ||
                   m.language == ProjectLanguage::KOTLIN);
    const char *label = is_jvm ? "import statements" : "#include directives";
    int high_thresh = is_jvm ? 30 : 15;
    int med_thresh  = is_jvm ? 20 : 10;
    if (m.include_count > high_thresh) {
      add("high", 1, std::to_string(m.include_count) + " " + label,
          "Many external dependencies mean a large transitive graph; the "
          "agent must track which symbols come from where, and changes "
          "cascade widely.");
    } else if (m.include_count > med_thresh) {
      add("medium", 1, std::to_string(m.include_count) + " " + label,
          "A moderate number of imports increases the surface area for "
          "dependency bugs and makes the graph harder to navigate.");
    }
  }

  // Preprocessor conditionals (C/C++ only)
  if (m.language != ProjectLanguage::JAVA &&
      m.language != ProjectLanguage::KOTLIN) {
    if (m.ifdef_count > 12) {
      add("high", 1, std::to_string(m.ifdef_count) + " #if/#ifdef blocks",
          "Heavy conditional compilation means the agent cannot determine "
          "which code paths are active without knowing the build "
          "configuration; edits may break untested #ifdef branches.");
    } else if (m.ifdef_count > 8) {
      add("medium", 1, std::to_string(m.ifdef_count) + " #if/#ifdef blocks",
          "Conditional compilation obscures the effective code structure "
          "and makes it harder to reason about what actually compiles.");
    }

    // Macro count
    if (m.define_count > 20) {
      add("high", 1, std::to_string(m.define_count) + " #define macros",
          "Many macros obscure the real code; the agent must mentally "
          "expand each macro to understand behaviour, and macro name "
          "collisions or redefinition bugs are easy to introduce.");
    } else if (m.define_count > 12) {
      add("medium", 1, std::to_string(m.define_count) + " #define macros",
          "Macros add an indirection layer that makes code harder to "
          "search, refactor, and reason about.");
    }
  }

  // Switch cases
  if (m.switch_case_max > 20) {
    add("high", m.switch_case_line,
        "switch with " + std::to_string(m.switch_case_max) + " cases",
        "Large switch statements are hard to modify safely; adding or "
        "reordering cases risks breaking the fall-through logic, and the "
        "agent must see the entire switch to make a correct edit.");
  } else if (m.switch_case_max > 12) {
    add("medium", m.switch_case_line,
        "switch with " + std::to_string(m.switch_case_max) + " cases",
        "Moderately large switches increase the chance of missing a case "
        "during refactoring and make the dispatch logic harder to follow.");
  }

  // Parameter count
  if (m.max_params > 10) {
    add("high", m.max_params_line,
        "function with " + std::to_string(m.max_params) + " parameters",
        "Many parameters make the call site hard to read and easy to get "
        "wrong; the agent must track positional arguments, and adding a "
        "parameter requires updating every call site.");
  } else if (m.max_params > 8) {
    add("medium", m.max_params_line,
        "function with " + std::to_string(m.max_params) + " parameters",
        "A high parameter count suggests the function is doing too much; "
        "it is harder to call correctly and harder to test in isolation.");
  }
}

//
// ── Compute a 0-100 difficulty score ───────────────────────────────────────
//
static int compute_score(const std::vector<AuditIssue> &issues) {
  int score = 0;
  for (const auto &i : issues) {
    if (i.severity == "high") {
      score += 10;
    } else if (i.severity == "medium") {
      score += 4;
    } else {
      score += 1;
    }
  }
  return std::min(score, 100);
}

//
// ── Format issues as an aligned table (vector of lines) ────────────────────
//
std::vector<std::string> audit_format_table(const AuditResult &r) {
  std::vector<std::string> lines;
  if (r.issues.empty()) {
    return lines;
  }

  // Find max file width
  size_t max_file = 0;
  for (const auto &i : r.issues) {
    if (i.file.size() > max_file) {
      max_file = i.file.size();
    }
  }
  // Cap display width to keep it readable
  if (max_file > 50) {
    max_file = 50;
  }

  auto pad = [](const std::string &s, size_t w) -> std::string {
    if (s.size() >= w) {
      return s.substr(0, w - 1) + "~";
    }
    return s + std::string(w - s.size(), ' ');
  };

  // Header
  lines.push_back(std::string(2, ' ') + pad("SEV", 6) + " " +
                  pad("FILE", max_file) + " " +
                  pad("LN", 5) + "  ISSUE");
  lines.push_back(std::string(2, ' ') + std::string(6 + 1 + max_file + 1 + 5 + 2 + 40, '-'));

  for (const auto &i : r.issues) {
    std::string sev;
    if (i.severity == "high") {
      sev = "HIGH";
    } else if (i.severity == "medium") {
      sev = "MED";
    } else {
      sev = "LOW";
    }
    lines.push_back(std::string(2, ' ') + pad(sev, 6) + " " +
                    pad(i.file, max_file) + " " +
                    pad(std::to_string(i.line), 5) + "  " + i.message);
  }

  return lines;
}

//
// ── Format the full report as a prompt for the model ───────────────────────
//
std::string audit_format_prompt(const AuditResult &r,
                                const std::string &plan_path) {
  std::ostringstream oss;
  oss << "Codebase audit report (" << r.total_files << " files, "
      << r.total_lines << " lines, difficulty " << r.score << "/100):\n\n";
  for (const auto &i : r.issues) {
    oss << "  [" << i.severity << "] " << i.file << ":" << i.line
        << " — " << i.message;
    if (!i.why.empty()) {
      oss << " (" << i.why << ")";
    }
    oss << "\n";
  }
  if (!plan_path.empty()) {
    oss << "\nThe full report is saved at: " << plan_path << "\n";
  }
  oss << "\nReview each issue above. If any are false positives (not actually a "
         "problem for working with this code), list them first, one per line, "
         "in this exact format:\n"
         "  FP <file> <line> <severity> <message>\n"
         "For example:\n"
         "  FP src/main.cpp 1 medium 12 #include directives\n"
         "If there are no false positives, write: NO_FALSE_POSITIVES\n"
         "Then address the remaining issues. Start with the HIGH severity items.\n\n"
         "IMPORTANT — KV management protocol:\n"
         "  You are inspecting multiple files. After you finish inspecting each "
         "file (reading it and noting your findings), you MUST:\n"
         "   1. Append your findings for that file to the plan file ("
         << (plan_path.empty() ? ".hali/plans/audit_report.md" : plan_path) << ").\n"
         "   2. Write the current progress to .hali/SESSION.md (which files are done, "
         "which remain, key findings so far).\n"
         "   3. Call TOOL:RESTART to flush the KV cache before moving to the "
         "next file.\n"
         "  This prevents KV overflow from accumulating file contents. "
         "Do NOT read multiple large files in a single session.";
  return oss.str();
}

//
// ── Write the report as a markdown plan file ────────────────────────────────
//
std::string audit_write_report(const AuditResult &r,
                               const std::string &path) {
  std::ostringstream oss;
  oss << "# Codebase Audit Report\n\n";
  oss << "- **Files scanned:** " << r.total_files << "\n";
  oss << "- **Total lines:** " << r.total_lines << "\n";
  oss << "- **Difficulty score:** " << r.score << "/100\n";
  oss << "- **Issues found:** " << r.issues.size() << "\n\n";

  if (r.issues.empty()) {
    oss << "No issues found.\n";
  } else {
    oss << "## Issues\n\n";
    oss << "| Severity | File | Line | Issue | Why it matters |\n";
    oss << "|----------|------|------|-------|----------------|\n";
    for (const auto &i : r.issues) {
      oss << "| " << i.severity << " | " << i.file << " | " << i.line
          << " | " << i.message << " | " << i.why << " |\n";
    }
    oss << "\n## Findings (filled in by model)\n\n";
    oss << "_The model appends its per-file findings here as it works through "
           "the list._\n";
  }

  auto parent = fs::path(path).parent_path();
  if (!parent.empty()) {
    std::error_code ec;
    fs::create_directories(parent, ec);
    if (ec) {
      return "";
    }
  }

  std::ofstream f(path);
  if (!f) {
    return "";
  }
  f << oss.str();
  return path;
}

//
// ── Kotlin test-file existence check ───────────────────────────────────────
//
// Given a Kotlin source file path, derive the expected test file path(s)
// and return true if any of them exist.
//
// Conventions checked:
//   src/main/kotlin/...  →  src/test/kotlin/...FooTest.kt
//   src/main/kotlin/...  →  src/androidTest/kotlin/...FooTest.kt
//   Fallback: sibling "test" dir with <Name>Test.kt or <Name>Spec.kt
//
static bool kotlin_test_exists(const std::string &src_path) {
  std::string base;
  std::string dir;
  {
    auto pos = src_path.find_last_of("/\\");
    if (pos != std::string::npos) {
      dir = src_path.substr(0, pos);
      base = src_path.substr(pos + 1);
    } else {
      base = src_path;
    }
  }
  // Strip extension
  std::string stem = base;
  auto dot = stem.find_last_of('.');
  if (dot != std::string::npos) {
    stem = stem.substr(0, dot);
  }

  std::string test_name = stem + "Test.kt";
  std::string spec_name = stem + "Spec.kt";

  std::error_code ec;
  auto exists = [&](const std::string &p) -> bool {
    if (p.empty()) {
      return false;
    }
    return fs::exists(p, ec) && !ec;
  };

  // Try replacing src/main/<lang> with src/test/<lang> and
  // src/androidTest/<lang> where <lang> is "kotlin" or "java"
  // (Android projects use src/main/java for Kotlin sources too).
  static const char *src_patterns[] = {"src/main/kotlin", "src/main/java"};
  static const char *test_replacements[] = {
    "src/test/kotlin", "src/test/java",
    "src/androidTest/kotlin", "src/androidTest/java"
  };

  for (const auto *pat : src_patterns) {
    size_t pos = dir.find(pat);
    if (pos == std::string::npos) {
      continue;
    }
    for (const auto *repl : test_replacements) {
      std::string candidate = dir.substr(0, pos) + repl +
                              dir.substr(pos + std::strlen(pat));
      if (exists(candidate + "/" + test_name) ||
          exists(candidate + "/" + spec_name)) {
        return true;
      }
    }
  }

  // Fallback: look in a sibling "test" directory
  {
    std::string test_dir = dir;
    auto main_pos = test_dir.find("src/main/");
    if (main_pos != std::string::npos) {
      test_dir.replace(main_pos + 4, 5, "test/");
      if (exists(test_dir + "/" + test_name) ||
          exists(test_dir + "/" + spec_name)) {
        return true;
      }
    }
  }
  return false;
}

//
// ── Public entry point ─────────────────────────────────────────────────────
//
AuditResult audit_codebase(const std::string &root) {
  AuditResult result;
  std::vector<FileMetrics> all_metrics;

  std::error_code ec;
  if (!fs::is_directory(root, ec)) {
    return result;
  }

  ProjectLanguage lang = detect_project_language(root);

  auto is_source_file = [](const std::string &ext, ProjectLanguage l) {
    switch (l) {
      case ProjectLanguage::CPLUS:
        return file_ext::is_cpp(ext);
      case ProjectLanguage::JAVA:
        return file_ext::is_java(ext);
      case ProjectLanguage::KOTLIN:
        return file_ext::is_kotlin(ext);
      case ProjectLanguage::PYTHON:
        return file_ext::is_python(ext);
      default:
        return file_ext::is_source(ext);
    }
  };

  std::vector<std::string> files;
  for (auto it = fs::recursive_directory_iterator(root, ec);
       !ec && it != fs::recursive_directory_iterator(); ++it) {
    // Skip build output directories
    if (it->is_directory() && it->path().filename() == "build") {
      it.disable_recursion_pending();
      continue;
    }
    if (!it->is_regular_file()) {
      continue;
    }
    auto ext = it->path().extension().string();
    if (is_source_file(ext, lang)) {
      files.push_back(it->path().string());
    }
  }

  files.erase(std::remove_if(files.begin(), files.end(),
    [](const std::string &f) {
      return f.size() > 4 && f.substr(f.size() - 4) == ".kts";
    }),
    files.end());
  std::ranges::sort(files);
  result.total_files = static_cast<int>(files.size());

  for (const auto &f : files) {
    FileMetrics m = scan_file(f, lang);
    result.total_lines += m.total_lines;
    metrics_to_issues(m, result.issues);
  }

  // Check for missing unit tests (Kotlin and Android for now)
  if (lang == ProjectLanguage::KOTLIN || lang == ProjectLanguage::ANDROID) {
    for (const auto &f : files) {
      // Skip build script files (.kts) — they don't need tests
      if (f.size() > 4 && f.substr(f.size() - 4) == ".kts") {
        continue;
      }
      // Skip files already in test directories — they don't need their own tests
      if (f.find("src/test/") != std::string::npos ||
          f.find("src/androidTest/") != std::string::npos) {
        continue;
      }
      if (!kotlin_test_exists(f)) {
        result.issues.push_back(
          {f, 1, "medium", "no corresponding test file found",
           "Untested code is harder to refactor safely; the agent cannot "
           "verify that changes preserve existing behaviour without a "
           "regression safety net."});
      }
    }
  }

  // Sort issues: high first, then by file
  std::ranges::sort(result.issues,
                    [](const AuditIssue &a, const AuditIssue &b) {
                      auto rank = [](const std::string &s) {
                        if (s == "high") return 0;
                        if (s == "medium") return 1;
                        return 2;
                      };
                      const int ra = rank(a.severity);
                      if (int rb = rank(b.severity); ra != rb) return ra < rb;
                      if (a.file != b.file) return a.file < b.file;
                      return a.line < b.line;
                    });

  result.score = compute_score(result.issues);
  return result;
}

//
// ── False-positive feedback persistence ────────────────────────────────────
//

std::vector<FalsePositive> load_false_positives(const std::string &path) {
  std::vector<FalsePositive> fps;
  std::error_code ec;
  if (!fs::exists(path, ec) || ec) {
    return fps;
  }

  std::ifstream f(path);
  if (!f) {
    return fps;
  }
  std::ostringstream buf;
  buf << f.rdbuf();
  f.close();

  auto doc = json::JsonDoc::parse(buf.str());
  if (!doc.is_valid()) {
    return fps;
  }

  auto root = doc.get_root();
  std::vector<json::JsonValue> arr;
  if (!root.get_array("false_positives", arr)) {
    return fps;
  }

  for (const auto &item : arr) {
    FalsePositive fp;
    std::string val;
    if (item.get_str("file", val)) fp.file = val;
    int ln = 0;
    if (item.get_int("line", ln)) fp.line = ln;
    if (item.get_str("severity", val)) fp.severity = val;
    if (item.get_str("message", val)) fp.message = val;
    if (item.get_str("reason", val)) fp.reason = val;
    fps.push_back(std::move(fp));
  }

  return fps;
}

void save_false_positives(const std::string &path,
                          const std::vector<FalsePositive> &fps) {
  // Build JSON manually — the structure is simple and fixed.
  std::ostringstream oss;
  oss << "{\n  \"false_positives\": [";
  for (size_t i = 0; i < fps.size(); ++i) {
    if (i > 0) oss << ",";
    const auto &fp = fps[i];
    auto esc = [](const std::string &s) -> std::string {
      std::string out;
      for (char c : s) {
        if (c == '"' || c == '\\') {
          out += '\\';
        }
        out += c;
      }
      return out;
    };
    oss << "\n    {\n"
        << "      \"file\": \"" << esc(fp.file) << "\",\n"
        << "      \"line\": " << fp.line << ",\n"
        << "      \"severity\": \"" << esc(fp.severity) << "\",\n"
        << "      \"message\": \"" << esc(fp.message) << "\",\n"
        << "      \"reason\": \"" << esc(fp.reason) << "\"\n"
        << "    }";
  }
  if (!fps.empty()) {
    oss << "\n  ";
  }
  oss << "]\n}\n";

  std::ofstream f(path);
  if (f) {
    f << oss.str();
  }
}

void filter_false_positives(AuditResult &r,
                            const std::vector<FalsePositive> &fps) {
  if (fps.empty()) {
    return;
  }
  auto matches = [&](const AuditIssue &issue) -> bool {
    for (const auto &fp : fps) {
      if (fp.file == issue.file && fp.line == issue.line &&
          fp.severity == issue.severity && fp.message == issue.message) {
        return true;
      }
    }
    return false;
  };
  r.issues.erase(
    std::ranges::remove_if(r.issues, matches).begin(),
    r.issues.end());
  // Recompute score after filtering
  r.score = compute_score(r.issues);
}