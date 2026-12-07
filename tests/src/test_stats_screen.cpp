// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <cassert>
#include <iostream>
#include <string>

#include "stats_screen.h"
#include "agent.h"
#include "config.h"
#include "tui.h"
#include "mcp_client.h"

static void test_capture_basic() {
  HaliConfig cfg;
  cfg.model_path_ = "/models/test-model.Q4_K_M.gguf";
  cfg.n_ctx_ = 4096;
  cfg.n_batch_ = 512;
  cfg.n_gpu_layers_ = 33;
  cfg.temperature_ = 0.7f;
  cfg.top_p_ = 0.9f;
  cfg.top_k_ = 40;
  cfg.min_p_ = 0.0f;
  cfg.session_key_ = "test-session";
  cfg.sandbox_ = "/tmp/test";
  cfg.mtp_enabled_ = true;
  cfg.mtp_n_max_ = 8;
  cfg.mtp_n_min_ = 2;
  cfg.mtp_p_min_ = 0.5f;
  cfg.mtp_pos_threshold_ = 0.8f;
  cfg.mtp_adaptive_ = false;
  cfg.suffix_enabled_ = false;
  cfg.suffix_ngram_ = 4;
  cfg.suffix_max_draft_ = 16;

  Tui tui;
  mcp::Client mcp;
  Agent agent(cfg, tui, mcp);

  auto snap = StatsScreen::capture(agent, tui, cfg);

  // Model fields
  assert(snap.model_path == "/models/test-model.Q4_K_M.gguf");
  assert(snap.model_name == "test-model.Q4_K_M.gguf");
  assert(snap.n_ctx == 4096);
  assert(snap.n_batch == 512);
  assert(snap.n_gpu_layers == 33);
  assert(snap.temperature == 0.7f);
  assert(snap.top_p == 0.9f);
  assert(snap.top_k == 40);
  assert(snap.min_p == 0.0f);

  // Session fields
  assert(snap.session_key == "test-session");
  assert(snap.sandbox == "/tmp/test");

  // Config extras
  assert(snap.mtp_enabled == true);
  assert(snap.mtp_n_max == 8);
  assert(snap.mtp_n_min == 2);
  assert(snap.mtp_p_min == 0.5f);
  assert(snap.mtp_pos_threshold == 0.8f);
  assert(snap.mtp_adaptive == false);
  assert(snap.suffix_enabled == false);
  assert(snap.suffix_ngram == 4);
  assert(snap.suffix_max_draft == 16);

  // Timestamp should be non-empty
  assert(!snap.captured_at.empty());

  std::cout << "test_capture_basic passed" << std::endl;
}

static void test_capture_turn_state() {
  HaliConfig cfg;
  cfg.model_path_ = "/models/test.gguf";
  cfg.session_key_ = "s1";

  Tui tui;
  mcp::Client mcp;
  Agent agent(cfg, tui, mcp);

  // The stubbed agent has default TurnState (all zeros)
  auto snap = StatsScreen::capture(agent, tui, cfg);

  assert(snap.turn_number == 0);
  assert(snap.tool_calls == 0);
  assert(snap.tool_errors == 0);
  assert(snap.files_read == 0);
  assert(snap.files_written == 0);

  std::cout << "test_capture_turn_state passed" << std::endl;
}

static void test_capture_usage_log() {
  HaliConfig cfg;
  cfg.model_path_ = "/models/test.gguf";
  cfg.session_key_ = "s2";

  Tui tui;
  mcp::Client mcp;
  Agent agent(cfg, tui, mcp);

  auto snap = StatsScreen::capture(agent, tui, cfg);

  // Stubbed agent has empty usage log
  assert(snap.total_tokens == 0);
  assert(snap.total_llm_ms == 0);
  assert(snap.peak_kv_pct == 0.0f);
  assert(snap.recent_turns.empty());
  assert(snap.cum_turns == 0);
  assert(snap.cum_tokens == 0);
  assert(snap.cum_tool_calls == 0);
  assert(snap.cum_tool_errors == 0);

  std::cout << "test_capture_usage_log passed" << std::endl;
}

static void test_capture_memory() {
  HaliConfig cfg;
  cfg.model_path_ = "/models/test.gguf";
  cfg.session_key_ = "s3";

  Tui tui;
  mcp::Client mcp;
  Agent agent(cfg, tui, mcp);

  auto snap = StatsScreen::capture(agent, tui, cfg);

  // Stubbed agent has default ModelMemoryInfo (zeros)
  assert(snap.kv_used == 0);
  assert(snap.kv_total == 0);
  assert(snap.kv_percent == 0.0f);
  assert(snap.vram_used == 0);
  assert(snap.vram_total == 0);
  assert(snap.vram_percent == 0.0f);
  assert(snap.n_layers_gpu == 0);
  assert(snap.n_layers_cpu == 0);

  std::cout << "test_capture_memory passed" << std::endl;
}

static void test_snapshot_defaults() {
  StatsScreen::Snapshot s;
  assert(s.model_path.empty());
  assert(s.model_name.empty());
  assert(s.n_ctx == 0);
  assert(s.n_batch == 0);
  assert(s.n_gpu_layers == 0);
  assert(s.temperature == 0.0f);
  assert(s.top_p == 0.0f);
  assert(s.top_k == 0);
  assert(s.min_p == 0.0f);
  assert(s.kv_used == 0);
  assert(s.kv_total == 0);
  assert(s.kv_percent == 0.0f);
  assert(s.vram_used == 0);
  assert(s.vram_total == 0);
  assert(s.vram_percent == 0.0f);
  assert(s.tokens_per_sec == 0.0);
  assert(s.session_elapsed_sec == 0.0);
  assert(s.total_tokens == 0);
  assert(s.total_llm_ms == 0);
  assert(s.peak_kv_pct == 0.0f);
  assert(s.turn_number == 0);
  assert(s.tool_calls == 0);
  assert(s.tool_errors == 0);
  assert(s.files_read == 0);
  assert(s.files_written == 0);
  assert(s.recent_turns.empty());
  assert(s.cum_turns == 0);
  assert(s.cum_tokens == 0);
  assert(s.cum_tool_calls == 0);
  assert(s.cum_tool_errors == 0);
  assert(s.mtp_enabled == false);
  assert(s.suffix_enabled == false);
  assert(s.rag_db_count == 0);
  assert(s.knowledge_file_count == 0);
  assert(s.sandbox.empty());
  assert(s.session_key.empty());
  assert(s.captured_at.empty());

  std::cout << "test_snapshot_defaults passed" << std::endl;
}

void stats_screen_test() {
  test_capture_basic();
  test_capture_turn_state();
  test_capture_usage_log();
  test_capture_memory();
  test_snapshot_defaults();
}