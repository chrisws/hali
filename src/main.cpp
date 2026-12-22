// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <cstdlib>
#include <cstdio>
#include <format>
#include <system_error>

#include "engine/engine.h"
#include "hali_project.h"

#include "core/config.h"
#include "ui/tui.h"
#include "core/agent.h"
#include "util/logging.h"
#include "tools/curl.h"
#include "tools/mcp_client.h"
#include "tools/mcp_test.h"
#include "core/run_allowed.h"
#include "ui/ui_text.h"
#include "ui/webview.h"
#include "ui/stats_screen.h"
#include "ui/icon.h"
#include "ui/audio.h"
#include "tools/slash_commands.h"
#include "tools/model_scan.h"
#include "util/crash_handler.h"
#include "core/gpu_info.h"
#include "core/model_tune.h"

//
// Parsed CLI state (mode flags + values not owned by HaliConfig).
//
struct CliArgs {
  bool do_mcp_test = false;
  bool do_scan_folder = false;
  bool do_tune_moe = false;
  std::string scan_folder_path;
  std::string cli_log_level;
};
//
// Parse command-line arguments into config and local state.
//
static CliArgs parse_args(int argc, char **argv, HaliConfig &cfg, mcp::Client &mcp_client) {
  CliArgs out;
  auto resolve_path = [](const std::string &arg) -> std::string {
    if (arg.substr(0, 2) == "~/") {
      const char *home = getenv("HOME");
      return std::string(home ? home : ".") + "/" + arg.substr(2);
    }
    if (arg.substr(0, 2) == "./") {
      std::error_code ec;
      return (fs::current_path(ec) / arg.substr(2)).string();
    }
    return arg;
  };
  for (int i = 1; i < argc; ++i) {
    auto take_next = [&](const char *flag) -> std::string {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "hali: %s requires an argument\n", flag);
        std::exit(1);
      }
      return argv[++i];
    };
    std::string a = argv[i];
    if (a == "-m" || a == "--model") {
      cfg.model_path_ = resolve_path(take_next(a.c_str()));
    } else if (a == "--shard" || a == "--ple") {
      cfg.model_shards_.emplace_back(resolve_path(take_next(a.c_str())));
    } else if (a == "-e" || a == "--embed") {
      cfg.embed_path_ = resolve_path(take_next(a.c_str()));
    } else if (a == "-g" || a == "--gpu-layers") {
      cfg.n_gpu_layers_ = std::stoi(take_next(a.c_str()));
    } else if (a == "--mcp-filter") {
      cfg.mcp_filter_.emplace_back(take_next(a.c_str()));
    } else if (a == "--mcp") {
      mcp_client.enable();
    } else if (a == "--mcp-test") {
      out.do_mcp_test = true;
    } else if (a == "--scan-folder") {
      out.do_scan_folder = true;
      out.scan_folder_path = resolve_path(take_next(a.c_str()));
    } else if (a == "--tune-moe") {
      out.do_tune_moe = true;
    } else if (a == "-s" || a == "--skill") {
      cfg.knowledge_files_.emplace_back(take_next(a.c_str()));
    } else if (a == "-c" || a == "--config") {
      cfg.set_config(take_next(a.c_str()));
    } else if (a == "-l" || a == "--log") {
      out.cli_log_level = take_next(a.c_str());
    } else if (a == "-t" || a == "--think") {
      cfg.thinking_ = false;
    } else if (a == "-n" || a == "--prompt-permission") {
      cfg.permission_prompt_ = true;
    } else if (a == "-p" || a == "--web-port") {
      cfg.web_enabled_ = true;
      cfg.web_port_ = std::stoi(take_next(a.c_str()));
    } else if (a == "-b" || a == "--enabled-backups") {
      cfg.enabled_backups_ = true;
    } else if (a == "-V" || a == "--version") {
      std::printf("hali %s\n", HALI_VERSION);
      std::exit(0);
    } else if (a == "-h" || a == "--help") {
      ui::usage();
      std::exit(0);
    } else if (!a.empty() && a[0] == '-') {
      std::fprintf(stderr, "hali: unknown option '%s'  (try --help)\n", a.c_str());
      std::exit(1);
    }
  }
  return out;
}


// ggml abort handler
//
extern "C" void abort_callback(const char *error_message) {
  Tui::cleanup();
  std::fprintf(stderr, "\n\033[1;31mHali fatal error:\033[0m\n%s\n\n", error_message);
  std::fprintf(stderr, "Reduce gpu_layers or close other applications using the GPU.\n\n");
  exit(1);
}

//
// main()
//
int main(int argc, char **argv) {
  crash_handler_install();

  HaliConfig cfg;

  engine_set_abort_callback(abort_callback);

  // ── Parse arguments (command-line overrides saved settings) ──────
  mcp::Client mcp_client;
  auto args = parse_args(argc, argv, cfg, mcp_client);

  // ── Load persisted settings (provides defaults) ───────────────────
  // Save CLI overrides so load_settings() doesn't clobber them.
  std::string cli_model = cfg.model_path_;
  cfg.load_settings();
  if (!cli_model.empty()) {
    cfg.model_path_ = cli_model;
  }
  // Restore probed bandwidth so the tuner works from measured figures rather
  // than its built-in defaults.
  if (cfg.hw_upload_bw_ > 0.0f) {
    gpu_info::set_upload_bandwidth(cfg.hw_upload_bw_);
  }
  if (cfg.hw_cpu_bw_ > 0.0f) {
    gpu_info::set_cpu_bandwidth(cfg.hw_cpu_bw_);
  }

  // ── Tune all params for optimal model+GPU fit ─────────────────────
  // Deferred until the TUI is up so the run can report progress in a popup;
  // see the "Tune model fit" block after ui::welcome().

  // ── Load user-approved RUN commands ──────────────────────────────
  cfg.user_run_allowed_.load(RunAllowed::default_path(cfg.sandbox_));

  // ── Init logging: CLI -l overrides config defaults ───────────────
  if (!args.cli_log_level.empty()) {
    log_open(args.cli_log_level);
  } else {
    log_open(cfg.log_level_str_, cfg.log_file_, cfg.log_filter_, cfg.log_erase_);
  }

  log_write(LEVEL_INFO, "main", "hali starting");
  
  // ── Capture engine logging ────────────────────────────────────────
  // ggml emits device chatter the moment the backend registry is built, which
  // the tuner does inside its progress popup. Install the capture here so
  // nothing reaches stderr behind notcurses.
  engine_init_logging();
  // ── Init curl globally ────────────────────────────────────────────
  curl_init();
  curl_set_log_path(cfg.sandbox_ + "/.hali/curl-log.txt");

  // ── MCP diagnostic test (early exit) ──────────────────────────────
  if (args.do_mcp_test) {
    return run_mcp_test(cfg, mcp_client);
  }

  // ── Folder scan (early exit) ─────────────────────────────────────
  if (args.do_scan_folder) {
    return model_scan::run_scan_folder(args.scan_folder_path, cfg.sandbox_);
  }

  if (mcp_client.enabled()) {
    if (!cfg.mcp_host_.empty() && cfg.mcp_port_ > 0) {
      mcp_client.set_settings(cfg.mcp_host_, cfg.mcp_port_);
    }
    cfg.mcp_context_ = mcp_client.get_system_context(cfg.mcp_filter_);
  }

  // ── Auto-discover knowledge files ─────────────────────────────────
  for (const auto &kf : HaliConfig::AUTO_KNOWLEDGE_FILES) {
    if (fs::exists(kf)) {
      cfg.knowledge_files_.emplace_back(kf);
    }
  }

  // ── Init Audio (plan 11) ──────────────────────────────────────────
  audio::init();
  audio::set_enabled(cfg.audio_enabled_);
  audio::set_volume(cfg.audio_volume_);

  // ── Init TUI ──────────────────────────────────────────────────────
  Tui tui;
  tui.init();
  tui.set_mode_str(cfg.mode_string());
  // Load persisted input history so up-arrow works across sessions.
  tui.history_load(history_path(cfg.sandbox_));
  ui::welcome(tui, cfg);
  // ── Tune model fit (opt-in: -t / --tune-moe) ──────────────────────
  // Runs inside a progress popup, then writes the tuned settings back to the
  // loaded config file so the next start does not have to re-derive them.
  if (args.do_tune_moe && !cfg.model_path_.empty()) {
    const int total = model_tune::stage_count();
    bool aborted = false;
    std::string tune_error;
    std::string tune_report;
    tui.show_progress_modal("Model tune", total);
    const bool ok = model_tune::tune_staged(
        cfg,
        [&](int step, int steps, const std::string &) {
          tui.update_progress(step, steps, 0);
          tui.render();
          if (tui.poll_escape()) {
            aborted = true;
          }
        },
        &aborted, &tune_error, &tune_report);
    tui.dismiss_progress_modal();
    if (!ok) {
      if (aborted) {
        tui.append_line(ICON_SYS + "Model tune cancelled");
      } else {
        tui.append_line(ICON_SYS + tune_error);
        tui.append_line(ICON_SYS + "Settings unchanged");
      }
      tui.redraw_all();
    } else {
      // Show the report the tuner derived these settings from, so the popup
      // cannot disagree with what is written to disk.
      std::vector<std::string> report_lines;
      std::istringstream iss(tune_report);
      std::string line;
      while (std::getline(iss, line)) {
        report_lines.push_back(line);
      }
      tui.show_report_popup("Model tune", report_lines);
      // One-line chat confirmation.
      tui.append_line(ICON_SYS + std::format(
          "Model tune: cache {} MiB, share {:.2f}, ctx {}, gpu_layers {}",
          cfg.moe_cache_mib_, cfg.moe_cache_cpu_share_, cfg.n_ctx_,
          cfg.n_gpu_layers_));
      if (cfg.save_settings()) {
        tui.append_line(ICON_SYS + "Tuned settings saved to " + cfg.settings_path());
      } else {
        tui.append_line(ICON_SYS + "Failed to save tuned settings");
      }
      tui.redraw_all();
    }
  }

  // ── Init WebDev ───────────────────────────────────────────────────
  if (cfg.web_enabled_) {
    if (webview::start(cfg.sandbox_, cfg.web_port_)) {
      tui.append_line(ICON_SYS + std::format("Web mode enabled on port: {}", cfg.web_port_));
    } else {
      tui.append_line(ICON_SYS + "Failed to enable web mode");
    }
  }

  // ── Init agent ────────────────────────────────────────────────────
  Agent agent(cfg, tui, mcp_client);
  if (!cfg.model_path_.empty() || cfg.remote_enabled_) {
    if (agent.setup_model()) {
      if (mcp_client.enabled()) {
        if (cfg.mcp_context_.empty()) {
          tui.append_line(ICON_SYS + "Failed to load MCP context");
        } else {
          tui.append_line(ICON_SYS + "MCP Enabled");
        }
      } else {
        tui.append_line(ICON_SYS + "MCP not enabled");
      }
      // A second popup covers the gap left when the model-load popup closes:
      // building the system prompt, resetting the conversation and loading the
      // embedding model. The embed path shows its own popup, which takes over
      // and dismisses itself; the trailing dismiss is then a no-op.
      tui.show_loading_modal_popup("System context...");
      std::string sysp = cfg.build_system_prompt();
      agent.reset_conversation(sysp);
      bool embed_ok = true;
      if (!cfg.embed_path_.empty() && cfg.rag_enabled_) {
        embed_ok = agent.setup_embed(cfg.embed_path_);
        agent.knowledge().set_active_files(cfg.rag_files_);
      }
      tui.dismiss_modal_popup();
      for (const auto &kf : cfg.knowledge_files_) {
        std::ifstream f(kf);
        if (f) {
          tui.append_line(ICON_SYS + kf);
        }
      }
      if (embed_ok) {
        tui.append_line(ICON_SYS + "System ready 🚀");
      } else {
        tui.append_line(ICON_SYS + "Ready (embedding model unavailable)");
      }
      tui.redraw_all();
    } else {
      tui.append_line(ICON_SYS + "Model failed to load");
      tui.redraw_all();
    }
  } else {
    ui::no_model(tui);
  }

  // ── Stats screen callback (F3) ────────────────────────────────────
  tui.set_stats_callback([&]() {
    auto snap = StatsScreen::capture(agent, tui, cfg);
    StatsScreen::render(tui.nc_handle(), tui.modal_plane(), snap,
                        *tui.active_theme());
  });

  // ── Main loop ─────────────────────────────────────────────────────
  for (;;) {
    if (cfg.web_enabled_) {
      if (webview::has_message()) {
        std::string input = webview::get_message();
        tui.append_line("Web: " + input);
        tui.redraw_all();
        agent.run_turn(input);
        continue;
      }
      if (!tui.has_input()) {
        continue;
      }
    }
    tui.resize();
    std::string input = tui.readline();
    input.erase(0, input.find_first_not_of(" \t"));
    if (!input.empty()) {
      input.erase(input.find_last_not_of(" \t\r\n") + 1);
    }
    if (input.empty()) {
      continue;
    }
    if (input == "exit" || input == "quit") {
      break;
    }
    tui.append_line("You: " + input);
    tui.redraw_all();
    if (input[0] == '/') {
      handle_slash(input, cfg, agent, tui);
    } else {
      agent.run_turn(input);
      if (cfg.audio_user_prompt_) {
        audio::play_user_prompt();
      }
    }
  }

  if (cfg.web_enabled_) {
    webview::stop();
  }

  // Show a "shutting down" popup while cleanup runs.
  tui.show_modal_popup("⏳ Shutting down…", "Saving state and cleaning up");

  log_write(LEVEL_INFO, "main", "hali exiting");

  // Persist settings on exit (unless disabled).
  if (!cfg.disable_save_on_exit_) {
    cfg.save_settings();
  }

  // Usage log is always written (even when save is disabled).
  agent.dump_usage_log(usage_log_path(cfg.sandbox_));

  // Generate SVG badge (tied to disable_save_on_exit).
  if (!cfg.disable_save_on_exit_) {
    agent.generate_badge(cfg.sandbox_);
  }

  log_close();

  // Persist MTP best settings if the model found improvements.
  agent.save_mtp_best_settings();

  // Persist input history for the next session.
  cfg.user_run_allowed_.save(RunAllowed::default_path(cfg.sandbox_));
  tui.history_save(history_path(cfg.sandbox_));
  audio::shutdown();
  curl_close();

  return 0;
}
