// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include "stats_screen.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sstream>

#include "agent.h"
#include "config.h"
#include "gpu_info.h"

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

namespace {

// Box-drawing codepoints
constexpr char32_t CP_HLINE    = 0x2500; // ─
constexpr char32_t CP_VLINE    = 0x2502; // │
constexpr char32_t CP_ULCORNER = 0x250C; // ┌
constexpr char32_t CP_URCORNER = 0x2510; // ┐
constexpr char32_t CP_LLCORNER = 0x2514; // └
constexpr char32_t CP_LRCORNER = 0x2518; // ┘
constexpr char32_t CP_BLOCK    = 0x2591; // ░

// Place a single ASCII character with given channels at (y, x).
inline void put_ascii(ncplane *n, int y, int x, char c, uint64_t ch) {
  nccell ce;
  nccell_init(&ce);
  ce.gcluster = (unsigned char)c;
  ce.width = 1;
  ce.channels = ch;
  ce.stylemask = 0;
  ncplane_putc_yx(n, y, x, &ce);
}

// Place a single codepoint (EGC) with given channels at (y, x).
inline void put_cp(ncplane *n, int y, int x, char32_t cp, uint64_t ch) {
  nccell ce;
  nccell_init(&ce);
  ce.gcluster = cp;
  ce.width = 1;
  ce.channels = ch;
  ce.stylemask = 0;
  ncplane_putc_yx(n, y, x, &ce);
}

// Place a string of ASCII chars starting at (y, x) with given channels.
inline void put_str(ncplane *n, int y, int x, const char *s, uint64_t ch) {
  for (const char *p = s; *p; ++p) {
    put_ascii(n, y, x++, *p, ch);
  }
}

std::string format_bytes(size_t bytes) {
  if (bytes >= 1024 * 1024 * 1024) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%.1f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    return buf;
  }
  if (bytes >= 1024 * 1024) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%.0f MB", (double)bytes / (1024.0 * 1024.0));
    return buf;
  }
  char buf[32];
  snprintf(buf, sizeof(buf), "%.0f KB", (double)bytes / 1024.0);
  return buf;
}

std::string format_duration(double seconds) {
  if (seconds < 60.0) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%.1fs", seconds);
    return buf;
  }
  int mins = (int)(seconds / 60.0);
  int secs = (int)(seconds - mins * 60.0);
  char buf[32];
  snprintf(buf, sizeof(buf), "%dm %02ds", mins, secs);
  return buf;
}

std::string format_time_now() {
  auto now = std::chrono::system_clock::now();
  auto t = std::chrono::system_clock::to_time_t(now);
  struct tm tm_buf;
  localtime_r(&t, &tm_buf);
  char buf[32];
  strftime(buf, sizeof(buf), "%H:%M:%S", &tm_buf);
  return buf;
}

std::string truncate(const std::string &s, size_t max_len) {
  if (s.size() <= max_len) {
    return s;
  }
  return s.substr(0, max_len - 3) + "...";
}

uint64_t make_ch(const Color::RGB &c) {
  return NCCHANNELS_INITIALIZER(c.r, c.g, c.b, 0, 0, 0);
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// capture
// ---------------------------------------------------------------------------

StatsScreen::Snapshot StatsScreen::capture(const Agent &agent, const Tui &tui,
                                            const HaliConfig &cfg) {
  Snapshot s;

  // Model
  s.model_path = cfg.model_path_;
  auto pos = cfg.model_path_.find_last_of('/');
  s.model_name = (pos != std::string::npos) ? cfg.model_path_.substr(pos + 1) : cfg.model_path_;
  s.n_ctx = cfg.n_ctx_;
  s.n_batch = cfg.n_batch_;
  s.n_gpu_layers = cfg.n_gpu_layers_;
  s.temperature = cfg.temperature_;
  s.top_p = cfg.top_p_;
  s.top_k = cfg.top_k_;
  s.min_p = cfg.min_p_;

  // Memory
  const auto &mem = agent.last_mem_info();
  s.kv_used = mem.kv_used;
  s.kv_total = mem.kv_total;
  s.kv_percent = mem.kv_percent;
  s.vram_used = mem.vram_used;
  s.vram_total = mem.vram_total;
  s.vram_percent = mem.vram_percent;
  s.kv_restart_threshold = gpu_info::kv_restart_threshold();
  s.n_layers_gpu = mem.n_layers_gpu;
  s.n_layers_cpu = mem.n_layers_cpu;
  s.native_max_ctx = mem.model_native_max_ctx;

  // Performance
  s.tokens_per_sec = tui.get_tokens_per_sec();
  s.session_elapsed_sec = agent.session_elapsed();
  const auto &log = agent.usage_log();
  s.total_tokens = log.total_tokens;
  s.total_llm_ms = log.total_llm_ms;
  s.peak_kv_pct = log.peak_kv_pct;

  // Session
  const auto &turn = agent.turn_state();
  s.turn_number = turn.number;
  s.tool_calls = turn.tool_calls;
  s.tool_errors = turn.tool_errors;
  s.files_read = turn.files_read;
  s.files_written = turn.files_written;

  // Recent turns (last 5)
  const auto &turns = log.turns;
  int start = std::max(0, (int)turns.size() - 5);
  for (int i = start; i < (int)turns.size(); i++) {
    s.recent_turns.push_back(turns[i]);
  }
  std::reverse(s.recent_turns.begin(), s.recent_turns.end());

  // Cumulative
  s.cum_turns = log.cumulative_turns;
  s.cum_tokens = log.cumulative_tokens;
  s.cum_tool_calls = log.cumulative_tool_calls;
  s.cum_tool_errors = log.cumulative_tool_errors;

  // Config extras
  s.mtp_enabled = cfg.mtp_enabled_;
  s.mtp_n_max = cfg.mtp_n_max_;
  s.mtp_n_min = cfg.mtp_n_min_;
  s.mtp_p_min = cfg.mtp_p_min_;
  s.mtp_pos_threshold = cfg.mtp_pos_threshold_;
  s.mtp_adaptive = cfg.mtp_adaptive_;
  s.suffix_enabled = cfg.suffix_enabled_;
  s.suffix_ngram = cfg.suffix_ngram_;
  s.suffix_max_draft = cfg.suffix_max_draft_;
  s.rag_db_count = (int)cfg.rag_files_.size();
  s.knowledge_file_count = (int)cfg.knowledge_files_.size();
  s.sandbox = cfg.sandbox_;
  s.session_key = cfg.session_key_;

  // Timestamp
  s.captured_at = format_time_now();

  return s;
}

// ---------------------------------------------------------------------------
// render
// ---------------------------------------------------------------------------

void StatsScreen::render(notcurses *nc, ncplane *pl, const Snapshot &snap,
                         const ColorTheme &theme) {
  unsigned rows, cols;
  ncplane_dim_yx(pl, &rows, &cols);

  ncplane_erase(pl);

  // ── Popup theme colours ────────────────────────────────────────────
  auto tc  = theme.get_popup_color();
  auto bg  = theme.get_popup_background();
  auto brd = theme.get_popup_border();

  // Build channels with popup background.
  auto ch = [&](uint32_t r, uint32_t g, uint32_t b) -> uint64_t {
    return NCCHANNELS_INITIALIZER(r, g, b, bg.r, bg.g, bg.b);
  };

  uint64_t title_ch  = ch(tc.r, tc.g, tc.b);
  uint32_t dim_r = tc.r * 70 / 100;
  uint32_t dim_g = tc.g * 70 / 100;
  uint32_t dim_b = tc.b * 70 / 100;
  uint64_t label_ch  = ch(dim_r, dim_g, dim_b);
  uint64_t value_ch  = ch(tc.r, tc.g, tc.b);
  uint64_t border_ch = ch(brd.r, brd.g, brd.b);
  uint64_t bar_fill_ch = ch(tc.r, tc.g, tc.b);
  uint64_t bar_empty_ch = ch(brd.r, brd.g, brd.b);
  // Warning: shift towards red
  uint64_t warn_ch = ch(220, 80, 60);

  // ── Content area: rows 1..rows-2, cols 1..cols-2 ───────────────────
  int content_w = (int)cols - 2;

  // ── Header bar (row 1) ─────────────────────────────────────────────
  {
    std::string header = " \xe2\x9a\x92 HALI STATS";
    std::string right = " session: " + snap.session_key + "  " + snap.captured_at;
    std::string line = header;
    int pad = content_w - (int)line.size() - (int)right.size();
    if (pad < 1) {
      pad = 1;
    }
    line.append(pad, ' ');
    line += right;
    if ((int)line.size() > content_w) {
      line = line.substr(0, content_w);
    }

    ncplane_set_styles(pl, NCSTYLE_BOLD);
    for (int x = 0; x < (int)line.size(); x++) {
      uint64_t c = (x < (int)header.size()) ? title_ch : label_ch;
      put_ascii(pl, 1, 1 + x, line[x], c);
    }
    ncplane_set_styles(pl, NCSTYLE_NONE);
  }

  // ── Helper lambda: draw a labelled value row ───────────────────────
  auto draw_row = [&](int y, int x, const std::string &label,
                      const std::string &value, uint64_t vch) {
    ncplane_set_styles(pl, NCSTYLE_NONE);
    for (size_t i = 0; i < label.size(); i++) {
      put_ascii(pl, y, x + (int)i, label[i], label_ch);
    }
    for (size_t i = 0; i < value.size(); i++) {
      put_ascii(pl, y, x + (int)label.size() + 1 + (int)i, value[i], vch);
    }
  };

  // ── Helper lambda: draw an inner section box ───────────────────────
  auto draw_box = [&](int y, int x, int h, int w, const std::string &title) {
    for (int i = 0; i < w; i++) {
      put_cp(pl, y, x + i, CP_HLINE, border_ch);
      put_cp(pl, y + h - 1, x + i, CP_HLINE, border_ch);
    }
    for (int i = 1; i < h - 1; i++) {
      put_cp(pl, y + i, x, CP_VLINE, border_ch);
      put_cp(pl, y + i, x + w - 1, CP_VLINE, border_ch);
    }
    put_cp(pl, y, x, CP_ULCORNER, border_ch);
    put_cp(pl, y, x + w - 1, CP_URCORNER, border_ch);
    put_cp(pl, y + h - 1, x, CP_LLCORNER, border_ch);
    put_cp(pl, y + h - 1, x + w - 1, CP_LRCORNER, border_ch);
    if (!title.empty()) {
      ncplane_set_styles(pl, NCSTYLE_BOLD);
      for (size_t i = 0; i < title.size() && i < (size_t)(w - 2); i++) {
        put_ascii(pl, y, x + 1 + (int)i, title[i], title_ch);
      }
      ncplane_set_styles(pl, NCSTYLE_NONE);
    }
  };

  // ── Layout constants (content area starts at y=2, x=1) ─────────────
  int left_x = 1;
  int right_x = 1 + content_w / 2;
  int box_w = content_w / 2 - 2;
  int row0 = 3;

  // ── MODEL box (top-left) ───────────────────────────────────────────
  {
    int h = 10;
    draw_box(row0, left_x, h, box_w, " MODEL ");
    int y = row0 + 1;
    int x = left_x + 2;
    draw_row(y++, x, "name:      ", truncate(snap.model_name, box_w - 14), value_ch);
    draw_row(y++, x, "path:      ", truncate(snap.model_path, box_w - 14), value_ch);
    char buf[64];
    snprintf(buf, sizeof(buf), "%d", snap.n_ctx);
    draw_row(y++, x, "ctx:       ", buf, value_ch);
    snprintf(buf, sizeof(buf), "%d", snap.n_batch);
    draw_row(y++, x, "batch:     ", buf, value_ch);
    snprintf(buf, sizeof(buf), "%d/%d", snap.n_layers_gpu,
             snap.n_layers_gpu + snap.n_layers_cpu);
    draw_row(y++, x, "gpu layers:", buf, value_ch);
    snprintf(buf, sizeof(buf), "%.2f", snap.temperature);
    draw_row(y++, x, "temp:      ", buf, value_ch);
    snprintf(buf, sizeof(buf), "%.2f", snap.top_p);
    draw_row(y++, x, "top_p:     ", buf, value_ch);
    snprintf(buf, sizeof(buf), "%d", snap.top_k);
    draw_row(y, x, "top_k:     ", buf, value_ch);
  }

  // ── MEMORY box (top-right) ─────────────────────────────────────────
  {
    int h = 10;
    draw_box(row0, right_x, h, box_w, " MEMORY ");
    int y = row0 + 1;
    int x = right_x + 2;

    draw_row(y++, x, "KV Cache", "", label_ch);
    {
      int bar_w = box_w - 18;
      int filled = (int)((float)bar_w * snap.kv_percent / 100.0f);
      uint64_t fill = (snap.kv_percent > (float)snap.kv_restart_threshold) ? warn_ch : bar_fill_ch;
      y++;
      char pct[16];
      snprintf(pct, sizeof(pct), " %.1f%%", snap.kv_percent);
      for (int i = 0; i < bar_w; i++) {
        uint64_t c = (i < filled) ? fill : bar_empty_ch;
        put_cp(pl, y, x + i, CP_BLOCK, c);
      }
      put_str(pl, y, x + bar_w, pct, value_ch);
    }
    {
      char buf[64];
      snprintf(buf, sizeof(buf), "%d / %d tokens", snap.kv_used, snap.kv_total);
      y++;
      draw_row(y++, x, "", buf, value_ch);
    }

    draw_row(y++, x, "VRAM", "", label_ch);
    {
      int bar_w = box_w - 18;
      int filled = (int)((float)bar_w * snap.vram_percent / 100.0f);
      uint64_t fill = (snap.vram_percent > 80.0f) ? warn_ch : bar_fill_ch;
      y++;
      char pct[16];
      snprintf(pct, sizeof(pct), " %.1f%%", snap.vram_percent);
      for (int i = 0; i < bar_w; i++) {
        uint64_t c = (i < filled) ? fill : bar_empty_ch;
        put_cp(pl, y, x + i, CP_BLOCK, c);
      }
      put_str(pl, y, x + bar_w, pct, value_ch);
    }
    {
      char buf[64];
      snprintf(buf, sizeof(buf), "%s / %s", format_bytes(snap.vram_used).c_str(),
               format_bytes(snap.vram_total).c_str());
      y++;
      draw_row(y++, x, "", buf, value_ch);
    }
    {
      char buf[64];
      snprintf(buf, sizeof(buf), "Restart at %d%%", snap.kv_restart_threshold);
      draw_row(y, x, "", buf, label_ch);
    }
  }

  // ── PERFORMANCE box (mid-left) ─────────────────────────────────────
  {
    int y0 = row0 + 11;
    int h = 7;
    draw_box(y0, left_x, h, box_w, " PERFORMANCE ");
    int y = y0 + 1;
    int x = left_x + 2;
    char buf[64];
    snprintf(buf, sizeof(buf), "%.1f", snap.tokens_per_sec);
    draw_row(y++, x, "tokens/sec:", " " + std::string(buf), value_ch);
    draw_row(y++, x, "session:  ", " " + format_duration(snap.session_elapsed_sec), value_ch);
    snprintf(buf, sizeof(buf), "%d", snap.total_tokens);
    draw_row(y++, x, "tokens:    ", " " + std::string(buf), value_ch);
    snprintf(buf, sizeof(buf), "%.1fs", snap.total_llm_ms / 1000.0);
    draw_row(y++, x, "LLM time: ", " " + std::string(buf), value_ch);
    snprintf(buf, sizeof(buf), "%.1f%%", snap.peak_kv_pct);
    draw_row(y, x, "peak KV:  ", " " + std::string(buf), value_ch);
  }

  // ── SESSION box (mid-right) ────────────────────────────────────────
  {
    int y0 = row0 + 11;
    int h = 7;
    draw_box(y0, right_x, h, box_w, " SESSION ");
    int y = y0 + 1;
    int x = right_x + 2;
    char buf[64];
    snprintf(buf, sizeof(buf), "%d", snap.turn_number);
    draw_row(y++, x, "turn:       ", " " + std::string(buf), value_ch);
    snprintf(buf, sizeof(buf), "%d", snap.tool_calls);
    draw_row(y++, x, "tool calls:", " " + std::string(buf), value_ch);
    snprintf(buf, sizeof(buf), "%d", snap.tool_errors);
    uint64_t err_ch = (snap.tool_errors > 0) ? warn_ch : value_ch;
    draw_row(y++, x, "tool errors:", " " + std::string(buf), err_ch);
    snprintf(buf, sizeof(buf), "%d", snap.files_read);
    draw_row(y++, x, "files read: ", " " + std::string(buf), value_ch);
    snprintf(buf, sizeof(buf), "%d", snap.files_written);
    draw_row(y, x, "files write:", " " + std::string(buf), value_ch);
  }

  // ── RECENT TURNS table (full width) ────────────────────────────────
  {
    int y0 = row0 + 19;
    int h = 7 + (int)snap.recent_turns.size();
    int w = content_w;
    draw_box(y0, left_x, h, w, " RECENT TURNS ");
    int y = y0 + 1;
    int x = left_x + 2;

    ncplane_set_styles(pl, NCSTYLE_BOLD);
    const char *hdr = "  #   tok/s  tokens  tools  err  kv%    latency";
    put_str(pl, y, x, hdr, label_ch);
    ncplane_set_styles(pl, NCSTYLE_NONE);
    y++;

    for (const auto &t : snap.recent_turns) {
      char buf[128];
      snprintf(buf, sizeof(buf), "  %-3d  %-5.1f  %-6d  %-5d  %-3d  %-4.0f%%  %-6.1fs",
               t.turn_number, t.llm_latency_ms / 1000.0,
               t.completion_tokens, t.tool_call_count,
               t.tool_error_count, t.kv_usage_pct,
               t.llm_latency_ms / 1000.0);
      put_str(pl, y, x, buf, value_ch);
      y++;
    }
  }

  // ── CUMULATIVE bar ─────────────────────────────────────────────────
  {
    int y0 = row0 + 19 + 7 + (int)snap.recent_turns.size() + 1;
    int w = content_w;
    draw_box(y0, left_x, 3, w, " CUMULATIVE (all sessions) ");
    int y = y0 + 1;
    int x = left_x + 2;
    char buf[256];
    snprintf(buf, sizeof(buf),
             "  turns: %-6d  tokens: %-10d  tool calls: %-8d  errors: %d",
             snap.cum_turns, snap.cum_tokens, snap.cum_tool_calls, snap.cum_tool_errors);
    put_str(pl, y, x, buf, value_ch);
  }

  // ── CONFIG box ─────────────────────────────────────────────────────
  {
    int y0 = row0 + 19 + 7 + (int)snap.recent_turns.size() + 4;
    int h = 6;
    int w = content_w;
    draw_box(y0, left_x, h, w, " CONFIG ");
    int y = y0 + 1;
    int x = left_x + 2;
    char buf[256];

    snprintf(buf, sizeof(buf),
             "  MTP: %s (max=%d, min=%d, p=%.2f, pos=%.2f, %s)",
             snap.mtp_enabled ? "on" : "off",
             snap.mtp_n_max, snap.mtp_n_min, snap.mtp_p_min,
             snap.mtp_pos_threshold, snap.mtp_adaptive ? "adaptive" : "fixed");
    put_str(pl, y, x, buf, value_ch);
    y++;

    snprintf(buf, sizeof(buf),
             "  Suffix: %s (ngram=%d, max_draft=%d)",
             snap.suffix_enabled ? "on" : "off",
             snap.suffix_ngram, snap.suffix_max_draft);
    put_str(pl, y, x, buf, value_ch);
    y++;

    snprintf(buf, sizeof(buf),
             "  RAG: %d DB(s)   Knowledge: %d file(s)",
             snap.rag_db_count, snap.knowledge_file_count);
    put_str(pl, y, x, buf, value_ch);
    y++;

    snprintf(buf, sizeof(buf), "  Sandbox: %s", truncate(snap.sandbox, w - 16).c_str());
    put_str(pl, y, x, buf, value_ch);
  }

  // ── Footer (last content row) ──────────────────────────────────────
  {
    const char *footer = " [F3 / Esc] close ";
    int fx = 1 + (content_w - (int)strlen(footer)) / 2;
    put_str(pl, rows - 2, fx, footer, label_ch);
  }

  notcurses_render(nc);
}