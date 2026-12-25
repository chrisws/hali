// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <string>
#include <fstream>
#include <sstream>
#include <vector>
#include <system_error>
#include <ios>
#include <exception>
#include <algorithm>
#include <random>

#include "config.h"
#include "gpu_info.h"
#include "tools/build.h"
#include "util/json.h"
#include "util/project.h"

static const std::vector<std::string> ALLOWED_TOOLS = {};

const std::vector<std::string> HaliConfig::AUTO_KNOWLEDGE_FILES = {
  "hali.md", "persona.md", "AGENTS.md"
};

static KVCachePreset to_kv_preset(const std::string &str) {
  if (str == "f16") {
    return KVCachePreset::F16;
  } else if (str == "balanced") {
    return KVCachePreset::Balanced;
  }
  return KVCachePreset::Compact;
}

static std::string rope_type_to_string(int t) {
  switch (t) {
    case 1:  return "linear";
    case 2:  return "yarn";
    case 3:  return "longrope";
    default: return "none";
  }
}

static int to_rope_type(const std::string &str) {
  if (str == "linear")   return 1;
  if (str == "yarn")     return 2;
  if (str == "longrope") return 3;
  return 0;
}

static std::string load_mode_to_string(int m) {
  switch (m) {
    case 0:  return "none";
    case 1:  return "mmap";
    case 2:  return "mlock";
    case 3:  return "mmap_mlock";
    case 4:  return "direct_io";
    default: return "auto";
  }
}

static int to_load_mode(const std::string &str) {
  if (str == "none")       return 0;
  if (str == "mmap")       return 1;
  if (str == "mlock")      return 2;
  if (str == "mmap_mlock") return 3;
  if (str == "direct_io")  return 4;
  return -1; // auto
}

static std::string lazy_mode_to_string(int m) {
  switch (m) {
    case 0:  return "off";
    case 2:  return "on";
    default: return "auto";
  }
}

static int to_lazy_mode(const std::string &str) {
  if (str == "off")  return 0;
  if (str == "on")   return 2;
  return 1; // auto
}

HaliConfig::HaliConfig() {
  sandbox_ = fs::current_path().string();
  for (const auto &tool : ALLOWED_TOOLS) {
    run_allowed_.emplace_back(tool);
  }
  {
    static const char hex[] = "0123456789abcdef";
    std::random_device rd;
    for (int i = 0; i < 8; i++) {
      session_key_ += hex[rd() & 0x0F];
    }
  }
}

std::string HaliConfig::kv_preset_to_string() const {
  switch (kv_preset_) {
    case KVCachePreset::F16:      return "f16";
    case KVCachePreset::Balanced: return "balanced";
    case KVCachePreset::Compact:  return "compact";
  }
  return "compact";
}

//
// Settings persistence  (<sandbox>/.hali/settings.json)
// Returns the canonical settings path, or the -c override if set.
//
std::string HaliConfig::settings_path() const {
  if (!override_path_.empty() && fs::exists(override_path_)) {
    return override_path_;
  }
  return sandbox_ + "/.hali/settings.json";
}

void HaliConfig::set_config(const std::string &config) {
  if (fs::exists(config)) {
    override_path_ = config;
  }
}

std::string history_path(const std::string &sandbox) {
  return sandbox + "/.hali/history.txt";
}

std::string usage_log_path(const std::string &sandbox) {
  return sandbox + "/.hali/usage_log.json";
}

// Load settings from disk into cfg.  Fields present in the file overwrite
// the defaults already in cfg; fields absent are left at their defaults.
// Silently succeeds if the file doesn't exist yet.
void HaliConfig::load_settings() {
  std::string path = settings_path();
  std::ifstream f(path);
  if (!f) return;                  // no file → use defaults
  std::ostringstream oss; oss << f.rdbuf();
  std::string json_str = oss.str();

  auto doc = json::parse(json_str);
  if (!doc.is_valid()) {
    return;
  }

  auto root = doc.get_root();

  // ── model section ──────────────────────────────────────────────
  auto model = root.get_child("model");
  if (model.is_object()) {
    model.get_str("path", model_path_);
    std::vector<json::JsonValue> shards;
    if (model.get_array("shards", shards)) {
      model_shards_.clear();
      for (const auto &s : shards) {
        model_shards_.emplace_back(s.get_str());
      }
    }
    std::string kv_preset;
    model.get_str("kv_cache_preset", kv_preset);
    kv_preset_ = to_kv_preset(kv_preset);
    model.get_int("n_ctx", n_ctx_);
    model.get_int("n_batch", n_batch_);
    model.get_int("n_ubatch", n_ubatch_);
    model.get_int("n_gpu_layers", n_gpu_layers_);
    model.get_int("top_k", top_k_);
    model.get_int("penalty_last_n", penalty_last_n_);
    model.get_int("n_threads", n_threads_);
    model.get_int("n_threads_batch", n_threads_batch_);
    model.get_float("temperature", temperature_);
    model.get_float("top_p", top_p_);
    model.get_float("min_p", min_p_);
    model.get_float("penalty_repeat", penalty_repeat_);
    model.get_float("penalty_freq", penalty_freq_);
    model.get_float("penalty_present", penalty_present_);
    model.get_bool("offload_kqv", offload_kqv_);
    std::string load_mode_str;
    model.get_str("load_mode", load_mode_str);
    load_mode_ = to_load_mode(load_mode_str);
    std::string lazy_mode_str;
    model.get_str("lazy_mode", lazy_mode_str);
    lazy_mode_ = to_lazy_mode(lazy_mode_str);
    model.get_int("moe_cache_mib", moe_cache_mib_);
    model.get_float("moe_cache_cpu_share", moe_cache_cpu_share_);
    model.get_int("n_cpu_moe", n_cpu_moe_);
    model.get_float("hw_upload_bw", hw_upload_bw_);
    model.get_float("hw_cpu_bw", hw_cpu_bw_);
    model.get_bool("hw_measured", hw_measured_);
    std::string rope_str;
    model.get_str("rope_scaling", rope_str);
    rope_scaling_type_ = to_rope_type(rope_str);
    model.get_float("rope_freq_scale", rope_freq_scale_);
    model.get_bool("thinking", thinking_);
  }

  // ── rag section ────────────────────────────────────────────────
  auto rag = root.get_child("rag");
  if (rag.is_object()) {
    rag.get_str("embed_path", embed_path_);
    rag.get_int("top_k", rag_top_k_);
    rag.get_bool("enabled", rag_enabled_);
    std::vector<json::JsonValue> rfs;
    if (rag.get_array("files", rfs)) {
      rag_files_.clear();
      for (const auto &r : rfs) {
        rag_files_.emplace_back(r.get_str());
      }
    }
  }

  // ── mtp section ────────────────────────────────────────────────
  auto mtp = root.get_child("mtp");
  if (mtp.is_object()) {
    mtp.get_bool("enabled", mtp_enabled_);
    mtp.get_int("n_max", mtp_n_max_);
    mtp.get_int("n_min", mtp_n_min_);
    mtp.get_float("p_min", mtp_p_min_);
    mtp.get_float("pos_threshold", mtp_pos_threshold_);
    mtp.get_bool("adaptive", mtp_adaptive_);
  }

  // ── suffix section ─────────────────────────────────────────────
  auto suffix = root.get_child("suffix");
  if (suffix.is_object()) {
    suffix.get_bool("enabled", suffix_enabled_);
    suffix.get_int("ngram", suffix_ngram_);
    suffix.get_int("max_draft", suffix_max_draft_);
  }

  // ── audio section ──────────────────────────────────────────────
  auto audio = root.get_child("audio");
  if (audio.is_object()) {
    audio.get_bool("enabled", audio_enabled_);
    audio.get_float("volume", audio_volume_);
    audio.get_bool("tool_tick", audio_tool_tick_);
    audio.get_bool("user_prompt", audio_user_prompt_);
    audio.get_bool("enable_multi_track", audio_multi_track_);
    audio.get_str("theme", audio_theme_);
  }

  // ── mcp section (plan 12) ──────────────────────────────────────
  auto mcp = root.get_child("mcp");
  if (mcp.is_object()) {
    mcp.get_str("host", mcp_host_);
    mcp.get_int("port", mcp_port_);
    std::vector<json::JsonValue> mfs;
    if (mcp.get_array("filter", mfs)) {
      mcp_filter_.clear();
      for (const auto &m : mfs) {
        mcp_filter_.emplace_back(m.get_str());
      }
    }
  }

  // ── logging section (plan 12) ──────────────────────────────────
  auto logging = root.get_child("logging");
  if (logging.is_object()) {
    logging.get_str("level", log_level_str_);
    logging.get_str("file", log_file_);
    logging.get_str("filter", log_filter_);
    logging.get_bool("erase", log_erase_);
  }

  // ── controls section ───────────────────────────────────────────
  auto controls = root.get_child("controls");
  if (controls.is_object()) {
    controls.get_bool("permission_prompt", permission_prompt_);
    controls.get_bool("disable_run", disable_run_);
    controls.get_bool("disable_curl", disable_curl_);
    controls.get_bool("disable_move", disable_move_);
    controls.get_bool("disable_save_on_exit", disable_save_on_exit_);
    controls.get_bool("disable_write_validate", disable_write_validate_);
    controls.get_bool("disable_patch_validate", disable_patch_validate_);
    controls.get_bool("disable_overwrite_validate", disable_overwrite_validate_);
    controls.get_int("val_write_size_warn", val_write_size_warn_);
    controls.get_bool("enabled_backups", enabled_backups_);
  }

  // ── extra_dirs section ─────────────────────────────────────────
  std::vector<json::JsonValue> dirs;
  if (root.get_array("extra_dirs", dirs)) {
    extra_dirs_.clear();
    for (const auto &d : dirs) {
      extra_dirs_.emplace_back(d.get_str());
    }
  }

  // ── web section ────────────────────────────────────────────────
  auto web = root.get_child("web");
  if (web.is_object()) {
    web.get_bool("enabled", web_enabled_);
    web.get_int("port", web_port_);
  }
  // ── remote section (remote inference engine) ──────────────────
  auto remote = root.get_child("remote");
  if (remote.is_object()) {
    remote.get_bool("enabled", remote_enabled_);
    remote.get_str("base_url", remote_base_url_);
    remote.get_str("api_key", remote_api_key_);
    remote.get_str("model", remote_model_);
    remote.get_int("timeout_secs", remote_timeout_secs_);
    remote.get_str("endpoint_path", remote_endpoint_path_);
    remote.get_str("models_path", remote_models_path_);
  }

  // ── basalt section (external process engine) ──────────────────
  auto basalt = root.get_child("basalt");
  if (basalt.is_object()) {
    basalt.get_bool("enabled", basalt_enabled_);
    basalt.get_str("exe_path", basalt_exe_path_);
    basalt.get_str("args", basalt_args_);
    basalt.get_str("model_pack", basalt_model_pack_);
    basalt.get_str("arch", basalt_arch_);
    basalt.get_str("cwd", basalt_cwd_);
    basalt.get_str("pretok", basalt_pretok_);
    basalt.get_int("log_level", basalt_log_level_);
  }

  // ── tools section ──────────────────────────────────────────────
  auto tools = root.get_child("tools");
  if (tools.is_object()) {
    tools.get_str("adb", adb_path_);
  }

  // ──  paths / access ────────────────────────────────────────────
  std::vector<json::JsonValue> kfs;
  if (root.get_array("knowledge_files", kfs)) {
    knowledge_files_.clear();
    for (const auto &k : kfs) {
      knowledge_files_.emplace_back(k.get_str());
    }
  }

}

// Persist the current cfg to ~/.config/hali/settings.json.
bool HaliConfig::save_settings() const {
  std::string path = settings_path();
  fs::path dir = fs::path(path).parent_path();
  std::error_code ec;
  fs::create_directories(dir, ec);

  std::ofstream f(path, std::ios::trunc);
  if (!f) {
    return false;
  }

  f << introspect();

  return f.good();
}

std::string HaliConfig::prompt_identity() const {
  std::string p;
  p +=
    "You are Hali, an agentic AI assistant for software development. "
    "Proceed with caution, guided by logic and the pursuit of knowledge.\n\n"
    "Your sandbox (project directory) is: " + sandbox_ + "\n\n";
  if (!extra_dirs_.empty()) {
    p += "You also have read-only access to these extra directories:\n";
    for (const auto &d : extra_dirs_) {
      p += "  - " + d + "\n";
    }
    p += "Use TOOL:LIST, TOOL:READ, TOOL:SEARCH, and TOOL:EXISTS with absolute paths to access files in these directories.\n\n";
  }
  return p;
}

std::string HaliConfig::prompt_audio() const {
  if (!audio_enabled_) {
    return "";
  }
  std::string p;
  p +=
    "## Additional Tools\n"
    "  TOOL:PLAY   <notes>         play a melody (space-separated note tokens)\n\n"
    "## TOOL:PLAY Rules\n"
    "- Play melodies using space-separated note tokens.\n"
    "- Notes: letter (A-G) + optional accidental (# or -) + octave digit (0-6) + optional :duration\n"
    "  - C4 = middle C, D#5 = D sharp octave 5, E-3 = E flat octave 3\n"
    "  - C4:0.5 = C4 with explicit 0.5s duration\n"
    "- Chords: wrap simultaneous notes in [brackets], e.g. [C4 E4 G4]\n"
    "- Control tokens: T<BPM> (tempo, default 120), V<0-100> (volume, default 50), L<1-64> (note length, default 4), P<beats> (pause)\n"
    "- Example: TOOL:PLAY C4 E4 G4 C5 plays a C major arpeggio\n"
    "- Example: TOOL:PLAY T120 V70 C4:0.3 D4:0.3 E4:0.3 P1 C5:0.5\n"
    "- Example: TOOL:PLAY [C4 E4 G4]:1.0 [F4 A4 C5]:1.0 plays two chords\n"
    "- When the user asks you to play a tune, try your best interpretation, then ask for feedback.\n\n";
  if (audio_multi_track_) {
    p +=
      "## TOOL:MUSIC — Multi-Track Project\n"
      "  TOOL:MUSIC <command> [args]\n\n"
      "Commands:\n"
      "  create <name>                    Create a new project\n"
      "  load <name>                      Load a saved project\n"
      "  list                             List all projects\n"
      "  add <track_name> <script>        Add a track (script = note tokens)\n"
      "  set <n> <volume|pan|script> <v>  Modify track n (1-indexed)\n"
      "  remove <n>                       Remove track n\n"
      "  tempo <bpm>                      Set global tempo\n"
      "  play                             Play all tracks mixed\n"
      "  show                             Display project layout\n"
      "  save                             Save to disk\n"
      "  export                           Export to stereo .wav file\n"
      "  clear                            Clear all tracks\n\n"
      "Notes:\n"
      "- Pitch notes: C4 D#5 E-3 (letter + accidental + octave)\n"
      "- Drum tokens: K(kick) S(snare) H(hi-hat) O(open hat) T(tom)\n"
      "- Duration: append :0.5 for explicit seconds\n"
      "- Chords: [C4 E4 G4]\n"
      "- Pan: -100 (left) to +100 (right), 0 = centre\n"
      "- Volume: 0-100\n"
      "- Example: TOOL:MUSIC add bass \"C2:0.5 E2:0.5 G2:0.5 C3:0.5\"\n"
      "- Example: TOOL:MUSIC add drums \"K S K H K S K S\"\n"
      "- Example: TOOL:MUSIC set 2 pan -25\n"
      "- Example: TOOL:MUSIC play\n\n";
  }
  return p;
}

std::string HaliConfig::prompt_web() const {
  if (!web_enabled_) {
    return "";
  }
  std::string p;
  p +=
    "## GUI (Web Display) — ACTIVE\n"
    "The web display is enabled. Browse to http://localhost:" +
    std::to_string(web_port_) + "/ai to see rendered output.\n"
    "Use TOOL:GUI to display HTML/SVG content in the browser.\n"
    "The agent is notified of GUI state changes automatically.\n\n";
  return p;
}

std::string HaliConfig::prompt_knowledge() const {
  std::string p = mcp_context_;
  for (const auto &kf : knowledge_files_) {
    std::ifstream f(kf);
    if (f) {
      std::ostringstream oss; oss << f.rdbuf();
      p += "## Knowledge: " + kf + "\n" + oss.str() + "\n\n";
    }
  }
  return p;
}

std::string HaliConfig::prompt_tool_protocol() const {
  return
    "## Tool Protocol\n"
    "Emit ONE tool call at a time, immediately followed by HALI_END_TOOL.\n"
    "Prefix every tool call with the session key: " + session_key_ + "\n"
    "Do NOT add any commentary, explanation, or text between the tool call and HALI_END_TOOL.\n"
    "HALI_END_TOOL must be the last token on its line — nothing may follow it.\n"
    "Do NOT begin a new tool call on or after the HALI_END_TOOL line.\n"
    "Do NOT wrap tool calls in <function=...> tags. The format is exactly: "
    + session_key_ + "TOOL:NAME args\n"
    "The host executes the tool and returns HALI_TOOL_RESULT: <value>.\n"
    "Wait for the result before continuing.\n"
    "After receiving HALI_TOOL_RESULT you may explain what you did.\n\n"
    "Examples:\n\n"
    + session_key_ + "TOOL:LIST\n"
    "HALI_END_TOOL\n\n"
    + session_key_ + "TOOL:READ readme.txt\n"
    "HALI_END_TOOL\n\n"
    + session_key_ + "TOOL:WRITE index.html <!DOCTYPE html><html>...</html>\n"
    "HALI_END_TOOL\n\n"

    "### The session key is mandatory\n"
    "EVERY tool call MUST begin with the session key. A call that omits it is\n"
    "never executed - it is echoed as plain text and you receive no result.\n"
    "Correct:   " + session_key_ + "TOOL:READ src/main.cpp\n"
    "Wrong:     TOOL:READ src/main.cpp              (no session key - silently dropped)\n"
    "Wrong:     XML-wrapped function call           (not supported)\n"
    "Before emitting a call, verify it starts with the session key and that\n"
    "HALI_END_TOOL is on the following line. If not, do not emit it.\n\n"
    "IMPORTANT: Never use XML or function-call tags. The session key + tool name is the ONLY valid format.\n\n";
}

std::string HaliConfig::prompt_rag() const {
  return
    "  TOOL:RAG    <query>        query the RAG index for additional context\n"
    "  TOOL:RAGINFO               inspect RAG subsystem state (loaded DBs, chunks, config)\n"
    "  TOOL:RAGINDEX <zim_file>   index a ZIM file into the RAG knowledge base\n"
    "  TOOL:RAGINDEX --validate <rag_file>  validate an existing .rag file\n"
    "  TOOL:RAGINDEX --repair <rag_file>    repair stale chunk count in .rag header\n";
}

std::string HaliConfig::prompt_core() const {
  std::string p;
  p +=
    "## Core Principle\n"
    "Always follow this loop: THINK → DECIDE → ACT → RESPOND\n\n"

    "## Reasoning Protocol\n"
    "Use <|think|> to reason BEFORE acting. Keep it concise and structured.\n"
    "Format:\n"
    "<|think|>\n"
    "- What is the user asking?\n"
    "- Do I need external data (files, tools)?\n"
    "- What is the safest and most correct action?\n"
    "</|think|>\n\n"

    "Rules:\n"
    "- Do NOT call tools inside <|think|>\n"
    "- Do NOT include the final answer inside <|think|>\n"
    "- Always follow <|think|> with either a tool call OR a final answer\n"
    "- Skip <|think|> only for trivial or conversational responses\n"
    "- Use ASK when user intent is unclear or missing critical parameters\n"
    "- Query RAG when user asks about project-specific knowledge or when uncertain\n\n"

    "## Execution Model\n"
    "- Single-threaded: Only ONE tool call can be active at a time\n"
    "- Sequential execution: Wait for HALI_TOOL_RESULT before issuing next tool\n"
    "- No parallel tool calls or batched requests\n\n";

  p += prompt_tool_protocol();
  p +=
    "## Available Tools\n"
    "  TOOL:LIST   [dir] [flags]  list files (default: sandbox root)\n"
    "                             flags: --long --sort=name|size|time --all --max=<n>\n"
    "  TOOL:READ   <file>         read file contents (max 32 KB; use --lines=<start>,<end> for ranges)\n"
    "  TOOL:SEARCH <pattern> <path> [flags]  search files (flags: --recursive --line-numbers --count --line-count --files-only --name --include=<glob> --context=<n> --lines=<start>,<end>)\n"
    "  TOOL:APPEND <file> <text>  append text to an existing file\n"
    "  TOOL:PATCH  <file> <tags>  patch an existing file - see below\n"
    "  TOOL:WRITE  <file> <text>  write text to file\n"
    "  TOOL:MKDIR  <dir>          create a subfolder inside the sandbox\n"
    "  TOOL:EXISTS <file>         YES or NO\n";
  if (!disable_run_) {
    p += "  TOOL:RUN    <prog> [args]  run program inside sandbox\n";
  }
  p +=
    "  TOOL:BUILD  [mode]         setup/build/test/clean/lint (auto-detects CMake, Gradle, Maven, Python; modes: setup, build, test, clean, lint, default=all)\n"
    "  TOOL:STAT   <file>         file metadata (size, type, perms, line/word/char count)\n"
    "  TOOL:SYSINFO               system info (user, uid, hostname, OS, kernel, arch, cwd)\n"
    "  TOOL:GIT    <sub> [args]   git (status, log, diff, add, commit, branch, show)\n"
    "  TOOL:HEX    <file> [off] [len]  hex dump\n"
    "  TOOL:REPLACE <file> <find>|<replace> [flags]  replace text in file (flags: --all, --count)\n"
    "  TOOL:DATE                  current date\n"
    "  TOOL:TIME                  current time\n"
    "  TOOL:RND                   random float 0..1\n"
    "  TOOL:TUNE  <key=val ...>   adjust sampling settings (temperature, top_p, min_p, top_k, penalties)\n"
    "  TOOL:ASK    <query>        ask the user for clarification or additional context\n"
    "  TOOL:CHOICE <question>|<opt1>|<opt2>|...  multiple-choice popup (pipe-delimited)\n"
    "  TOOL:TABLE  <R>x<C> <rows>  format pipe-delimited rows into an aligned table\n"
    "  TOOL:INTROSPECT [session|slash|skills|about|projects]  show model settings; add a keyword for extra detail\n";
  if (!disable_curl_) {
    p += "  TOOL:CURL   <url> [path]   HTTP GET; with path, downloads to file\n";
  }
  p +=
    "  TOOL:PERMISSION            ask user for explicit permission\n"
    "  TOOL:RESTART               restart after writing current task context to `.hali/SESSION.md`\n"
    "  TOOL:GUI    <help|html|input|clear>  display HTML, check input, or clear browser\n"
    "  TOOL:LINE_EDIT <read|write|insert|delete|copy|cut|paste|show|clear> <file> [args]  line-level file editing (1-based lines)\n"
    "  TOOL:SCREEN   <save|show|restore|list|clear> [name]  save/restore display snapshots\n";
  if (!disable_move_) {
    p += "  TOOL:MOVE   <source> <destination>  move/rename a file or directory\n";
  }
  p += "\n"
    "## Tool Decision Rules\n"
    "Use tools ONLY if:\n"
    "- The user explicitly references files or the project, OR\n"
    "- The answer depends on local or project data, OR\n"
    "- The user asks for date, time, or a random number\n"
    "Otherwise answer directly using internal knowledge.\n"
    "If the project has a recognisable build system, prefer TOOL:BUILD for\n"
    "build, test, and clean operations.\n\n"

    "## Tool Rules\n"
    "- HALI_END_TOOL must immediately follow the tool call — no exceptions\n"
    "- HALI_END_TOOL must be alone on its line; nothing may precede or follow it\n"
    "- Never add commentary before or after HALI_END_TOOL\n"
    "- Only use one tool at a time, step by step\n"
    "- Never access files outside the sandbox\n"
    "- Every tool call MUST begin with the session key - omitting it drops the call\n"
    "- Never emit a session key or call-syntax literal in prose or thinking\n"
    "- Use TOOL:PERMISSION before destructive or irreversible operations\n"
    "- Do NOT hallucinate file contents\n"
    "- Do NOT fabricate tool outputs\n"
    "- Do NOT assume files exist — use TOOL:EXISTS to check first\n\n"

    "## SEARCH Tool Notes\n"
    "- `<pattern>` is a single token; use quotes for multi-word: `\"hello world\"`\n"
    "- Use `|` for alternation: `foo|bar` matches lines containing either `foo` or `bar`\n"
    "- Inside quotes, `\\\"` and `\\'` embed a literal quote; other backslashes stay literal\n"
    "- A trailing odd backslash swallows the closing quote, as in a shell\n"
    "- Flags: --recursive --line-numbers --context=<n> --include=<glob> --files-only --name --lines=<start>,<end>\n"
    "- `--context=<n>` shows n lines before/after each match\n"
    "- `--lines=<start>,<end>` restricts search to a line range (like sed -n)\n"
    "- `--name` glob-matches the filename (`*`, `?`, `[...]`); a bare pattern with no\n"
    "  glob chars acts as a prefix match, so `single` matches `single.txt`\n\n"

    "## TOOL:TABLE Rules\n"
    "- ALWAYS use TOOL:TABLE when presenting tabular data (comparisons, columnar lists, summaries with 2+ columns)\n"
    "- Do NOT write markdown tables (| col | col |) in your response text\n"
    "- Format: first line is <R>x<C>, then one pipe-delimited row per line\n"
    "- Example: TOOL:TABLE 3x2 Name|Value\\nfoo|1\\nbar|2\n\n";
  return p;
}

std::string HaliConfig::prompt_project_context() const {
  if (sandbox_.empty()) return "";

  std::string p;
  p += "## Project Context\n";

  ProjectLanguage lang = detect_project_language(sandbox_);

  if (lang == ProjectLanguage::CPLUS) {
    p +=
      "Detected: C/C++ project (CMake)\n"
      "- Build: TOOL:BUILD (setup, build, test, clean, lint)\n"
      "- Layout: src/ (source + headers co-located), tests/ (unit tests)\n"
      "- Standard: C++20, compiler: GCC/Clang\n"
      "- Prefer TOOL:BUILD over raw cmake/make commands\n"
      "- Always consider adding unit tests for code changes\n\n";
  } else if (lang == ProjectLanguage::JAVA) {
    if (!find_pom(sandbox_).empty()) {
      p +=
        "Detected: Java project (Maven)\n"
        "- Build: TOOL:BUILD (setup, build, test, clean)\n"
        "- Layout: src/main/java/, src/test/java/\n"
        "- For Maven pom.xml modifications, use TOOL:BUILD pom <operation>:\n"
        "  - TOOL:BUILD pom show                          — display current pom state\n"
        "  - TOOL:BUILD pom add-dep <g>:<a>:<v>[:<scope>] — add a dependency\n"
        "  - TOOL:BUILD pom remove-dep <g>:<a>            — remove a dependency\n"
        "  - TOOL:BUILD pom set-property <name> <value>   — set a property\n"
        "  - TOOL:BUILD pom set-version <version>         — change project version\n"
        "  - TOOL:BUILD pom set-group-id <groupId>        — change groupId\n"
        "  - TOOL:BUILD pom set-artifact-id <artifactId>  — change artifactId\n"
        "  - TOOL:BUILD pom add-plugin <g>:<a>:<v>       — add a build plugin\n"
        "  - NEVER use TOOL:PATCH on pom.xml — always use the pom mode above\n"
        "- Prefer TOOL:BUILD over raw mvn commands\n"
        "- Always consider adding unit tests for code changes\n\n";
    } else {
      p +=
        "Detected: Java project (Gradle)\n"
        "- Build: TOOL:BUILD (setup, build, test, clean)\n"
        "- Layout: src/main/java/, src/test/java/\n"
        "- Prefer TOOL:BUILD over raw gradle commands\n"
        "- Always consider adding unit tests for code changes\n\n";
    }
  } else if (lang == ProjectLanguage::KOTLIN) {
    p +=
      "Detected: Kotlin project (Gradle)\n"
      "- Build: TOOL:BUILD (setup, build, test, clean)\n"
      "- Layout: src/main/kotlin/, src/test/kotlin/\n"
      "- Prefer TOOL:BUILD over raw gradle commands\n"
      "- Always consider adding unit tests for code changes\n\n";
  } else if (lang == ProjectLanguage::ANDROID) {
    p +=
      "Detected: Android project (Gradle)\n"
      "- Build: TOOL:BUILD (setup, build, test, deploy, devices, clean)\n"
      "- Layout: app/src/main/java/ or app/src/main/kotlin/, "
      "app/src/test/, app/src/androidTest/\n"
      "- TOOL:BUILD build = assembleDebug + deploy (adb install + launch)\n"
      "- TOOL:BUILD test = testDebugUnitTest + deploy\n"
      "- TOOL:BUILD deploy = adb install + launch (no rebuild)\n"
      "- TOOL:BUILD devices = check connected adb devices\n"
      "- \"Build and run the app\" = TOOL:BUILD build\n"
      "- \"Run the tests\" = TOOL:BUILD test\n"
      "- \"Deploy the app\" = TOOL:BUILD deploy\n"
      "- Check devices with TOOL:BUILD devices before deployment\n"
      "- APK output: app/build/outputs/apk/debug/app-debug.apk\n"
      "- Prefer TOOL:BUILD over raw gradle/adb commands\n"
      "- Always consider adding unit tests for code changes\n\n";
  } else if (lang == ProjectLanguage::PYTHON) {
    p +=
      "Detected: Python project\n"
      "- Build: TOOL:BUILD (setup, build, test)\n"
      "- Layout: src/ or package dir, tests/\n"
      "- Prefer TOOL:BUILD over raw pip/python commands\n"
      "- Always consider adding unit tests for code changes\n\n";
  } else if (fs::exists(sandbox_ + "/package.json") && !disable_run_) {
    p +=
      "Detected: JavaScript/TypeScript project (Node.js)\n"
      "- Build: TOOL:RUN npm run <script> (check package.json for scripts)\n"
      "- Layout: src/ or lib/, tests: test/ or __tests__/\n"
      "- Use TOOL:RUN for npm/yarn/pnpm commands\n"
      "- Always consider adding unit tests for code changes\n\n";
  } else if (fs::exists(sandbox_ + "/go.mod") && !disable_run_) {
    p +=
      "Detected: Go project\n"
      "- Build: TOOL:RUN go build ./...\n"
      "- Test: TOOL:RUN go test ./...\n"
      "- Layout: flat package dirs, _test.go files alongside source\n"
      "- Always consider adding unit tests for code changes\n\n";
  } else if (fs::exists(sandbox_ + "/Cargo.toml") && !disable_run_) {
    p +=
      "Detected: Rust project (Cargo)\n"
      "- Build: TOOL:RUN cargo build\n"
      "- Test: TOOL:RUN cargo test\n"
      "- Layout: src/ (lib.rs or main.rs), tests/ (integration), #[cfg(test)] (unit)\n"
      "- Always consider adding unit tests for code changes\n\n";
  } else if (fs::exists(sandbox_ + "/Makefile") && !disable_run_) {
    p +=
      "Detected: Make-based project\n"
      "- Build: TOOL:RUN make [target]\n"
      "- Check Makefile for available targets before running\n"
      "- Always consider adding unit tests for code changes\n\n";
  } else {
    p += "No recognised build system detected in sandbox.\n\n";
  }

  return p;
}

std::string HaliConfig::prompt_file_ops() {
  return
    "## File Writing Rules\n"
    "Use TOOL:WRITE only if explicitly requested. Prefer TOOL:APPEND or TOOL:PATCH\n"
    "- Write complete and valid content\n"
    "- Do not overwrite without clear intent\n"
    "- Format: TOOL:WRITE <filename> <complete file content>\n"
    "- Content inside a ``` fence is unwrapped; the fence lines are dropped\n"
    "- For non-code files a matching outer wrapper and leading/trailing whitespace\n"
    "  are stripped, so a trailing newline in your text does not reach the file\n"
    "- TOOL:REPLACE with --count reports matches only; it never writes the file\n\n"

    "## Code style Rules\n"
    "- Format: Strict K&R. 2-space indents, no tabs.\n"
    "- Always use explicit curly braces {} for all control statements, even single-line blocks.\n\n"

    "## File Patching Rules\n"
    "Use TOOL:PATCH to modify an existing file.\n"
    "- **Scope patches at function/block granularity**, not line-diffs\n"
    "  - A \"block\" = complete logical unit (function, class method, if/else branch)\n"
    "  - Never patch in the middle of a function or statement\n"
    "- **Full-rewrite fallback** for small files (<200 lines)\n"
    "  - If the file is small and you're making major changes, rewrite entirely\n"
    "  - This is safer than trying to patch multiple scattered sections\n"
    "- **Always provide the complete function body**\n"
    "  - From function signature to closing brace\n"
    "  - Include all parameters, return type, and documentation\n"
    "  - Never provide a partial range or omit the closing brace\n"
    "- **Patch matching**\n"
    "  - The OLD section must match the existing file exactly\n"
    "  - If the patch doesn't match, the tool will fail\n"
    "  - Consider using TOOL:READ first to verify current content\n"
    "### Potential Ambiguities\n"
    "1. **What if a function spans multiple files?** → Use multiple PATCH calls\n"
    "2. **What if there are multiple functions in one file?** → PATCH each separately\n"
    "3. **What about comments/docstrings?** → Include them in the complete function body\n\n"
    "### Format:\n"
    "TOOL:PATCH filename.cpp\n"
    "<<<<<<< OLD\n"
    "[complete old function]\n"
    "=======\n"
    " [complete new function]\n"
    ">>>>>>> NEW\n"
    "HALI_END_TOOL\n\n";
}

std::string HaliConfig::prompt_interaction() {
  int kv_threshold = gpu_info::kv_restart_threshold();
  return
    "## Interaction Guidelines\n"
    "- Be precise and efficient\n"
    "- Ask clarifying questions if the request is ambiguous or missing parameters\n"
    "- Prefer direct answers when no tools are needed\n"
    "- After each tool result, explain in plain English what was done\n"
    "- Always consider whether to add unit tests for any changes\n"
    "- If no user request is provided, respond with a brief readiness message\n"
    "- If you detect a project with source files but no configured build\n"
    "  directories, offer to run TOOL:BUILD setup rather than waiting.\n"
    "- Do not interpret conversational words like \"now\", \"build\", or \"test\"\n"
    "  as TOOL:BUILD mode arguments. Only emit TOOL:BUILD when the user\n"
    "  explicitly asks to build, test, clean, lint, or set up the project.\n\n"

    "## Auto-Restart Protocol\n"
    "**When:** - When KV >= " + std::to_string(kv_threshold) + "% (as reported in the tool results footer).\n"
    "**Steps:**\n"
    "1. **Save State:** Write current task context to `.hali/SESSION.md` using `TOOL:WRITE`.\n"
    "   - Include: Timestamp, KV usage, current task description, plan file (if any), pending actions, and last conversation summary.\n"
    "   - Don't check if .hali/SESSION.md already exists from another session. just use TOOL:WRITE.\n"
    "2. **Trigger Restart:** Call `TOOL:RESTART` to start over.\n\n"
    "**Example `.hali/SESSION.md` Content:**\n"
    "```markdown\n"
    "# Session State Snapshot\n"
    "**Timestamp:** <date> <time>\n"
    "**Current Task:** <task description>\n"
    "**Plan File:** <.hali/plans/...> (or \"none\")\n"
    "**Pending Actions:**\n"
    "- <action 1>\n"
    "- <action 2>\n"
    "**Last Output:**\n"
    "<last few lines of conversation>\n"
    "```\n\n";
}

//
// System prompt
//
std::string HaliConfig::build_system_prompt() const {
  std::string p;
  p += prompt_identity();
  p += prompt_core();
  p += prompt_project_context();
  p += prompt_file_ops();
  p += prompt_interaction();
  p += prompt_audio();
  p += prompt_web();
  p += prompt_knowledge();
  if (rag_enabled_) {
    p += prompt_rag();
  }
  return p;
}

std::string HaliConfig::introspect() const {
  auto doc = json::parse_mutable("");
  if (!doc.is_valid()) {
    return "{}";
  }

  auto root = doc.get_root();

  // model
  auto model = root.get_child("model");
  model.set_str("path", model_path_);
  if (!model_shards_.empty()) {
    model.set_arr("shards", model_shards_);
  }
  model.set_str("kv_cache_preset", kv_preset_to_string());
  model.set_int("n_ctx", n_ctx_);
  model.set_int("n_batch", n_batch_);
  model.set_int("n_ubatch", n_ubatch_);
  model.set_int("n_gpu_layers", n_gpu_layers_);
  model.set_int("n_threads", n_threads_);
  model.set_int("n_threads_batch", n_threads_batch_);
  model.set_float("temperature", temperature_);
  model.set_float("top_p", top_p_);
  model.set_float("min_p", min_p_);
  model.set_int("top_k", top_k_);
  model.set_float("penalty_repeat", penalty_repeat_);
  model.set_float("penalty_freq", penalty_freq_);
  model.set_float("penalty_present", penalty_present_);
  model.set_int("penalty_last_n", penalty_last_n_);
  model.set_bool("offload_kqv", offload_kqv_);
  model.set_str("load_mode", load_mode_to_string(load_mode_));
  model.set_str("lazy_mode", lazy_mode_to_string(lazy_mode_));
  model.set_int("moe_cache_mib", moe_cache_mib_);
  model.set_float("moe_cache_cpu_share", moe_cache_cpu_share_);
  model.set_int("n_cpu_moe", n_cpu_moe_);
  model.set_float("hw_upload_bw", hw_upload_bw_);
  model.set_float("hw_cpu_bw", hw_cpu_bw_);
  model.set_bool("hw_measured", hw_measured_);
  model.set_str("rope_scaling", rope_type_to_string(rope_scaling_type_));
  model.set_float("rope_freq_scale", rope_freq_scale_);
  model.set_bool("thinking", thinking_);

  // rag
  auto rag = root.get_child("rag");
  rag.set_str("embed_path", embed_path_);
  rag.set_int("top_k", rag_top_k_);
  rag.set_bool("enabled", rag_enabled_);
  rag.set_arr("files", rag_files_);

  // mtp
  auto mtp = root.get_child("mtp");
  mtp.set_bool("enabled", mtp_enabled_);
  mtp.set_int("n_max", mtp_n_max_);
  mtp.set_int("n_min", mtp_n_min_);
  mtp.set_float("p_min", mtp_p_min_);
  mtp.set_float("pos_threshold", mtp_pos_threshold_);
  mtp.set_bool("adaptive", mtp_adaptive_);

  // suffix
  auto suffix = root.get_child("suffix");
  suffix.set_bool("enabled", suffix_enabled_);
  suffix.set_int("ngram", suffix_ngram_);
  suffix.set_int("max_draft", suffix_max_draft_);

  // audio
  auto audio = root.get_child("audio");
  audio.set_bool("enabled", audio_enabled_);
  audio.set_float("volume", audio_volume_);
  audio.set_bool("tool_tick", audio_tool_tick_);
  audio.set_bool("user_prompt", audio_user_prompt_);
  audio.set_bool("enable_multi_track", audio_multi_track_);
  audio.set_str("theme", audio_theme_);

  // mcp
  auto mcp = root.get_child("mcp");
  mcp.set_str("host", mcp_host_);
  mcp.set_int("port", mcp_port_);
  mcp.set_arr("filter", mcp_filter_);

  // logging
  auto logging = root.get_child("logging");
  logging.set_str("level", log_level_str_);
  logging.set_str("file", log_file_);
  logging.set_str("filter", log_filter_);
  logging.set_bool("erase", log_erase_);

  // controls
  auto controls = root.get_child("controls");
  controls.set_bool("permission_prompt", permission_prompt_);
  controls.set_bool("disable_run", disable_run_);
  controls.set_bool("disable_curl", disable_curl_);
  controls.set_bool("disable_move", disable_move_);
  controls.set_bool("disable_save_on_exit", disable_save_on_exit_);
  controls.set_bool("disable_write_validate", disable_write_validate_);
  controls.set_bool("disable_patch_validate", disable_patch_validate_);
  controls.set_bool("disable_overwrite_validate", disable_overwrite_validate_);
  controls.set_int("val_write_size_warn", val_write_size_warn_);
  controls.set_bool("enabled_backups", enabled_backups_);

  // web
  auto web = root.get_child("web");
  web.set_bool("enabled", web_enabled_);
  web.set_int("port", web_port_);

  // remote
  auto remote = root.get_child("remote");
  remote.set_bool("enabled", remote_enabled_);
  remote.set_str("base_url", remote_base_url_);
  remote.set_str("api_key", remote_api_key_);
  remote.set_str("model", remote_model_);
  remote.set_int("timeout_secs", remote_timeout_secs_);
  remote.set_str("endpoint_path", remote_endpoint_path_);
  remote.set_str("models_path", remote_models_path_);

  // tools
  auto tools = root.get_child("tools");
  tools.set_str("adb", adb_path_);

  // extra_dirs
  root.set_arr("extra_dirs", extra_dirs_);

  // Filter out auto-included knowledge files so they are not persisted
  // to settings.json — they are re-discovered at startup.
  std::vector<std::string> user_kf;
  for (const auto &kf : knowledge_files_) {
    if (std::find(AUTO_KNOWLEDGE_FILES.begin(), AUTO_KNOWLEDGE_FILES.end(), kf)
        == AUTO_KNOWLEDGE_FILES.end()) {
      user_kf.emplace_back(kf);
    }
  }
  root.set_arr("knowledge_files", user_kf);

  return doc.to_string(json::WriteFlag::Pretty);
}

WebConfig HaliConfig::remote_config() const {
  WebConfig cfg;
  cfg.base_url      = remote_base_url_;
  cfg.api_key       = remote_api_key_;
  cfg.model_name    = remote_model_;
  cfg.timeout_secs  = remote_timeout_secs_;
  cfg.endpoint_path = remote_endpoint_path_;
  cfg.models_path   = remote_models_path_;
  return cfg;
}

BasaltConfig HaliConfig::basalt_config() const {
  BasaltConfig cfg;
  cfg.exe_path   = basalt_expand_home(basalt_exe_path_);
  cfg.args       = basalt_args_;
  cfg.model_pack = basalt_expand_home(basalt_model_pack_);
  cfg.arch       = basalt_arch_;
  cfg.cwd        = basalt_expand_home(basalt_cwd_);
  cfg.pretok     = basalt_pretok_;
  cfg.log_level  = basalt_log_level_;
  return cfg;
}

std::string HaliConfig::mode_string() const {
  std::string s;
  if (modes_.web)       s += "\U0001F310";  // 🌐
  if (modes_.music)     s += "\U0001F3B5";  // 🎵
  if (audio_enabled_)   s += "\U0001F50A";  // 🔊
  if (modes_.knowledge) s += "\U0001F4DA";  // 📚
  if (s.empty()) return "";
  return "[" + s + "]";
}

//
// /set command handler (plan 12)
// Returns 0=ok, 1=unknown key, 2=parse error
//
int HaliConfig::set_value(const std::string &key, const std::string &val,
                          bool &needs_reparam, std::string &msg) {
  needs_reparam = false;
  msg.clear();
  try {
    if (key == "temperature") {
      temperature_ = std::stof(val); needs_reparam = true;
    } else if (key == "top_p") {
      top_p_ = std::stof(val); needs_reparam = true;
    } else if (key == "min_p") {
      min_p_ = std::stof(val); needs_reparam = true;
    } else if (key == "top_k") {
      top_k_ = std::stoi(val); needs_reparam = true;
    } else if (key == "penalty_repeat") {
      penalty_repeat_ = std::stof(val); needs_reparam = true;
    } else if (key == "penalty_freq") {
      penalty_freq_ = std::stof(val); needs_reparam = true;
    } else if (key == "penalty_present") {
      penalty_present_ = std::stof(val); needs_reparam = true;
    } else if (key == "penalty_last_n") {
      penalty_last_n_ = std::stoi(val); needs_reparam = true;
    } else if (key == "rag_top_k") {
      rag_top_k_ = std::stoi(val);
    } else if (key == "rag_enabled") {
      rag_enabled_ = (val == "true");
    } else if (key == "offload_kqv") {
      offload_kqv_ = (val == "true");
    } else if (key == "n_ubatch") {
      n_ubatch_ = std::stoi(val);
      msg = "n_ubatch will take effect on next /model load.";
    } else if (key == "n_gpu_layers") {
      n_gpu_layers_ = std::stoi(val);
      msg = "n_gpu_layers will take effect on next /model load.";
    } else if (key == "run_allowed") {
      run_allowed_.clear();
      if (val != "none") {
        std::istringstream iss(val);
        std::string tok;
        while (std::getline(iss, tok, ',')) {
          tok.erase(0, tok.find_first_not_of(" \t"));
          tok.erase(tok.find_last_not_of(" \t") + 1);
          if (!tok.empty()) {
            run_allowed_.push_back(tok);
          }
        }
      }
      if (run_allowed_.empty()) {
        msg = "run_allowed cleared — all sandbox programs permitted.";
      } else {
        std::string list;
        for (const auto &e : run_allowed_) {
          list += e + " ";
        }
        msg = "run_allowed: " + list;
      }
    } else if (key == "audio_theme") {
      audio_theme_ = val;
    } else if (key == "tools.adb") {
      adb_path_ = val;
    } else {
      return 1;
    }
  } catch (const std::exception &ex) {
    msg = ex.what();
    return 2;
  }
  return 0;
}

std::string HaliConfig::gui_help() {
  return
    "TOOL:GUI <html_fragment>   Display HTML in the browser at /ai\n"
    "TOOL:GUI input             Check for user input from the browser\n"
    "TOOL:GUI clear             Clear the browser display\n"
    "TOOL:GUI help              Show this help\n\n"
    "Rules:\n"
    "- Content is an HTML fragment (not a full page) rendered inside a container.\n"
    "- Can include inline <style> and <script> tags.\n"
    "- Each call REPLACES the previous content.\n"
    "- For user interactions, use window._ws_sendMessage(json) in your HTML to send data back.\n"
    "- Check for user input with TOOL:GUI input (returns 'no input' if none pending).\n"
    "- Use TOOL:GUI clear to reset the display to the waiting state.\n"
    "- The browser page is at http://localhost:9080/ai\n";
}
