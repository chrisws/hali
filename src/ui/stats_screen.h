// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#ifndef STATS_SCREEN_H
#define STATS_SCREEN_H

#include <string>
#include <vector>

#include <notcurses/notcurses.h>

#include "usage_log.h"
#include "tui.h"

struct Agent;
struct HaliConfig;

//
// StatsScreen - full-screen overlay showing a static snapshot of session stats
//
struct StatsScreen {
  struct Snapshot {
    // model
    std::string model_name;
    std::string model_path;
    int n_ctx = 0;
    int n_batch = 0;
    int n_gpu_layers = 0;
    float temperature = 0.0f;
    float top_p = 0.0f;
    int top_k = 0;
    float min_p = 0.0f;

    // memory
    int kv_used = 0;
    int kv_total = 0;
    float kv_percent = 0.0f;
    size_t vram_used = 0;
    size_t vram_total = 0;
    float vram_percent = 0.0f;
    int kv_restart_threshold = 0;
    int n_layers_gpu = 0;
    int n_layers_cpu = 0;
    int native_max_ctx = 0;

    // performance
    float tokens_per_sec = 0.0f;
    double session_elapsed_sec = 0.0;
    int total_tokens = 0;
    double total_llm_ms = 0.0;
    float peak_kv_pct = 0.0f;

    // session
    int turn_number = 0;
    int tool_calls = 0;
    int tool_errors = 0;
    int files_read = 0;
    int files_written = 0;

    // recent turns (last 5)
    std::vector<TurnMetrics> recent_turns;

    // cumulative
    int cum_turns = 0;
    int cum_tokens = 0;
    int cum_tool_calls = 0;
    int cum_tool_errors = 0;

    // config extras
    bool mtp_enabled = false;
    int mtp_n_max = 0;
    int mtp_n_min = 0;
    float mtp_p_min = 0.0f;
    float mtp_pos_threshold = 0.0f;
    bool mtp_adaptive = false;
    bool suffix_enabled = false;
    int suffix_ngram = 0;
    int suffix_max_draft = 0;
    int rag_db_count = 0;
    int knowledge_file_count = 0;
    std::string sandbox;
    std::string session_key;

    // timestamp
    std::string captured_at;
  };

  static Snapshot capture(const Agent &agent, const Tui &tui, const HaliConfig &cfg);
  static void render(notcurses *nc, ncplane *pl, const Snapshot &snap,
                     const ColorTheme &theme);
};

#endif