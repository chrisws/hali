// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <termios.h>
#include <filesystem>
#include <fstream>
#include <format>
#include <mutex>
#include <poll.h>
#include <system_error>
#include <memory>
#include <vector>
#include <notcurses/notcurses.h>

#include "tui.h"
#include "icon.h"
#include "util/string_utils.h"
#include "util/logging.h"
#include "file.h"
#include "engine.h"

// max scan for NCTYPE_PRESS in kity-term or NCTYPE_UNKNOWN in gnome terminal
#define MAX_FIND_PRESS 4

static notcurses *s_nc_ = nullptr;

InputEvent::InputEvent(notcurses *nc) {
  notcurses_get_blocking(nc, &in_);
  int iter = 0;
  while (in_.evtype != NCTYPE_PRESS && in_.evtype != NCTYPE_UNKNOWN && ++iter < MAX_FIND_PRESS) {
    notcurses_get_blocking(nc, &in_);
  }
}

Tui::Tui()
    : nc_(nullptr)
    , stdpl_(nullptr)
    , header_(nullptr)
    , chatpl_(nullptr)
    , inputpl_(nullptr)
    , modal_plane_(nullptr)
    , current_model_("none")
    , tokens_per_sec_(0.0f)
    , kv_used_(0)
    , kv_total_(1)
    , kv_percent_(0)
    , vram_used_(0)
    , vram_total_(1)
    , term_rows_(0)
    , term_cols_(0)
    , thinking_(false)
    , spinner_frame_(0) {
  chat_lines_.clear();
  current_theme_ = ThemeMode::DARK;
  theme_ = std::make_unique<Color::DarkTheme::Impl>();
}

Tui::~Tui() {
  if (nc_) {
    notcurses_stop(nc_);
    nc_ = nullptr;
  }
}

void Tui::cleanup() {
  if (s_nc_) {
    notcurses_stop(s_nc_);
    s_nc_ = nullptr;
  }
}

// ─── Theme management ───────────────────────────────────────────────────
void Tui::set_theme(ThemeMode mode) {
  current_theme_ = mode;
  switch (mode) {
    case ThemeMode::DARK:
      theme_ = std::make_unique<Color::DarkTheme::Impl>();
      break;
    case ThemeMode::LIGHT:
      theme_ = std::make_unique<Color::LightTheme::Impl>();
      break;
    case ThemeMode::SOLARIZED:
      theme_ = std::make_unique<Color::SolarizedTheme::Impl>();
      break;
  }
  setup_backgrounds();
  redraw_all();
}

void Tui::toggle_theme() {
  switch (current_theme_) {
    case ThemeMode::DARK:
      set_theme(ThemeMode::LIGHT);
      break;
    case ThemeMode::LIGHT:
      set_theme(ThemeMode::SOLARIZED);
      break;
    case ThemeMode::SOLARIZED:
      set_theme(ThemeMode::DARK);
      break;
  }
}

void Tui::toggle_stats() {
  if (stats_visible_) {
    // Hide: dismiss the popup and redraw
    stats_visible_ = false;
    dismiss_modal_popup();
  } else if (stats_callback_) {
    // Show: create a centered popup with 2-row/col margins
    int margin = 2;
    int pw = std::max(40, term_cols_ - 2 * margin);
    int ph = std::max(20, term_rows_ - 2 * margin);
    int py = std::max(0, (term_rows_ - ph) / 2);
    int px = std::max(0, (term_cols_ - pw) / 2);

    ncplane_options opts{};
    opts.y = py; opts.x = px;
    opts.rows = static_cast<unsigned>(ph);
    opts.cols = static_cast<unsigned>(pw);
    modal_plane_ = ncplane_create(stdpl_, &opts);
    if (modal_plane_) {
      draw_popup_box(modal_plane_, ph, pw);
      stats_callback_();
      stats_visible_ = true;
    }
  }
  notcurses_render(nc_);
}

// Apply foreground (text) color to a plane
void Tui::set_plane_fg(struct ncplane *pl, Color::ColorElement elem) const {
  const auto fg = theme_->get_color(elem);
  ncplane_set_fg_rgb8(pl, fg.r, fg.g, fg.b);
}

// Apply background (text) color to a plane
void Tui::set_plane_bg(struct ncplane *pl, Color::ColorElement elem) const {
  const auto bg = theme_->get_color(elem);
  ncplane_set_bg_rgb8(pl, bg.r, bg.g, bg.b);
}

uint64_t Tui::chat_ch(uint32_t r, uint32_t g, uint32_t b) const {
  const auto bg = theme_->get_color(Color::ColorElement::CHAT_BACKGROUND);
  return NCCHANNELS_INITIALIZER(r, g, b, bg.r, bg.g, bg.b);
}

uint64_t Tui::chat_ch(const Color::ColorElement elem) const {
  const auto bg = theme_->get_color(Color::ColorElement::CHAT_BACKGROUND);
  const auto fg = theme_->get_color(elem);
  return NCCHANNELS_INITIALIZER(fg.r, fg.g, fg.b, bg.r, bg.g, bg.b);
}

uint64_t Tui::inp_ch(uint32_t r, uint32_t g, uint32_t b) const {
  const auto bg = theme_->get_color(Color::ColorElement::INPUT_BACKGROUND);
  return NCCHANNELS_INITIALIZER(r, g, b, bg.r, bg.g, bg.b);
}

// Apply background color to a plane
void Tui::set_plane_base(struct ncplane *pl, Color::ColorElement elem) const {
  const auto bg = theme_->get_color(elem);
  uint64_t channels = NCCHANNELS_INITIALIZER(bg.r, bg.g, bg.b, bg.r, bg.g, bg.b);
  ncplane_set_base(pl, " ", 0, channels);
}

void Tui::setup_backgrounds() const {
  set_plane_base(stdpl_, Color::ColorElement::CHAT_BACKGROUND);
  set_plane_base(header_, Color::ColorElement::HEADER_BACKGROUND);
  set_plane_base(chatpl_, Color::ColorElement::CHAT_BACKGROUND);
  set_plane_base(inputpl_, Color::ColorElement::INPUT_BACKGROUND);
}

// ─── Tui::draw_popup_box ───────────────────────────────────────────────
// Draws a single-line themed popup border on the given plane.
// Sets the plane base to the theme popup background and draws the box
// using ncplane_box_sized with the theme popup border color.
//
void Tui::draw_popup_box(ncplane *pl, int height, int width) const {
  auto bg = theme_->get_popup_background();
  uint64_t base_ch = NCCHANNELS_INITIALIZER(bg.r, bg.g, bg.b, bg.r, bg.g, bg.b);
  ncplane_set_base(pl, " ", 0, base_ch);

  auto border = theme_->get_popup_border();
  uint64_t border_ch = 0;
  ncchannels_set_fg_rgb8(&border_ch, border.r, border.g, border.b);
  ncchannels_set_bg_rgb8(&border_ch, bg.r, bg.g, bg.b);

  auto load = [&](nccell &c, const char *s) {
    nccell_load(pl, &c, s);
    c.channels = border_ch;
  };

  nccell ul = {}, ur = {}, ll = {}, lr = {}, hl = {}, vl = {};
  load(ul, "┌"); load(ur, "┐"); load(ll, "└");
  load(lr, "┘"); load(hl, "─"); load(vl, "│");

  ncplane_cursor_move_yx(pl, 0, 0);
  ncplane_box_sized(pl, &ul, &ur, &ll, &lr, &hl, &vl, height, width, 0);

  nccell_release(pl, &ul); nccell_release(pl, &ur);
  nccell_release(pl, &ll); nccell_release(pl, &lr);
  nccell_release(pl, &hl); nccell_release(pl, &vl);
}

// ─── Tui::init ──────────────────────────────────────────────────────────
void Tui::init() {
  notcurses_options opts{};
  opts.flags = NCOPTION_SUPPRESS_BANNERS;
  nc_ = notcurses_init(&opts, nullptr);
  if (!nc_) {
    std::fputs("notcurses_init failed\n", stderr);
    std::exit(1);
  }
  s_nc_ = nc_;
  signal(SIGTSTP, SIG_IGN);  // inhibit Ctrl+Z suspend
  struct termios tio;
  if (tcgetattr(STDIN_FILENO, &tio) == 0) {
    tio.c_iflag &= ~(IXON | IXOFF);  // inhibit Ctrl+S/Ctrl+Q flow control
    tcsetattr(STDIN_FILENO, TCSANOW, &tio);
  }
  stdpl_ = notcurses_stdplane(nc_);
  notcurses_term_dim_yx(nc_, reinterpret_cast<unsigned*>(&term_rows_), reinterpret_cast<unsigned*>(&term_cols_));

  ncplane_erase(stdpl_);
  ncplane_options hopt{};
  hopt.y = 0;
  hopt.x = 0;
  hopt.rows = 1;
  hopt.cols = static_cast<unsigned>(term_cols_);
  header_ = ncplane_create(stdpl_, &hopt);
  int chat_rows = std::max(1, term_rows_ - 3);
  ncplane_options copt{};
  copt.y = 1;
  copt.x = 0;
  copt.rows = static_cast<unsigned>(chat_rows); copt.cols = static_cast<unsigned>(term_cols_);
  chatpl_ = ncplane_create(stdpl_, &copt);
  ncplane_set_base(chatpl_, " ", 0, 0);  // Will be set by redraw_chat
  ncplane_options iopt{};
  iopt.y = term_rows_ - 2; iopt.x = 0;
  iopt.rows = 2; iopt.cols = static_cast<unsigned>(term_cols_);
  inputpl_ = ncplane_create(stdpl_, &iopt);
  ncplane_set_base(inputpl_, " ", 0, 0);  // Will be set by redraw_input
  notcurses_mice_enable(nc_, NCMICE_BUTTON_EVENT);
  setup_backgrounds();
  redraw_all();
}

void Tui::resize() {
  unsigned rows = 0, cols = 0;
  notcurses_stddim_yx(nc_, &rows, &cols);
  if (static_cast<int>(rows) != term_rows_ || static_cast<int>(cols) != term_cols_) {
    notcurses_term_dim_yx(nc_, reinterpret_cast<unsigned*>(&term_rows_), reinterpret_cast<unsigned*>(&term_cols_));
    ncplane_resize_simple(header_, 1, static_cast<unsigned>(term_cols_));
    int cr = std::max(1, term_rows_ - 3);
    ncplane_resize_simple(chatpl_, static_cast<unsigned>(cr), static_cast<unsigned>(term_cols_));
    ncplane_move_yx(inputpl_, term_rows_ - 2, 0);
    ncplane_resize_simple(inputpl_, 2, static_cast<unsigned>(term_cols_));
    redraw_all();
  }
}

// ─── Tui::redraw ───────────────────────────────────────────────────────
void Tui::redraw_header() const {
  ncplane_erase(header_);

  float kv_pct   = kv_total_   > 0 ? 100.f * static_cast<float>(kv_used_)   / static_cast<float>(kv_total_)   : 0.f;
  float vram_pct = vram_total_  > 0 ? 100.f * static_cast<float>(vram_used_) / static_cast<float>(vram_total_) : 0.f;

  static const char *const SPIN[] = { "⣾","⣽","⣻","⢿","⡿","⣟","⣯","⣷" };
  const char *spin_str = thinking_ ? SPIN[spinner_frame_ % 8] : " ";
  char buf[512];
  int n = std::snprintf(buf, sizeof(buf),
                        " 🪶 HALI │ %-32s │ %5.1f tok/s │ KV %4.1f%% │ VRAM %4.1f%% %s  %s",
                        current_model_.c_str(), static_cast<double>(tokens_per_sec_),
                        static_cast<double>(kv_pct), static_cast<double>(vram_pct),
                        mode_str_.c_str(), spin_str);
  if (n > term_cols_) buf[term_cols_] = '\0';

  // Apply header text color from theme
  set_plane_fg(header_, Color::ColorElement::HEADER_TEXT);
  ncplane_putstr_yx(header_, 0, 0, buf);
}

uint64_t Tui::get_line_color(const std::string &line) const {
  uint64_t result;
  if (line.rfind("[logo_", 0) == 0 && line.size() > 7 && line[7] == ']') {
    // Gradient logo: extract row number and use gradient colors
    int logo_row = line[6] - '0';
    static const uint32_t GRAD_R[] = {  0,  20,  60, 120, 180, 210, 220 };
    static const uint32_t GRAD_G[] = { 230, 255, 255, 255, 200, 130,  80 };
    static const uint32_t GRAD_B[] = { 255, 200, 140,  80, 100, 200, 255 };
    int gi = std::max(0, std::min(logo_row, 6));
    result = chat_ch(GRAD_R[gi], GRAD_G[gi], GRAD_B[gi]);
  } else if (line.rfind("You: ",    0) == 0) {
    result = chat_ch(Color::ColorElement::COLOR_CHAT_USER);
  } else if (line.rfind("Hali: ",  0) == 0) {
    result = chat_ch(Color::ColorElement::COLOR_CHAT_HALI);
  } else if (line.rfind(ICON_SYS,   0) == 0) {
    result = chat_ch(Color::ColorElement::COLOR_CHAT_SYSTEM);
  } else if (line.rfind(ICON_TOOL,  0) == 0) {
    result = chat_ch(Color::ColorElement::COLOR_CHAT_TOOL);
  } else if (line.rfind(ICON_ERR,   0) == 0) {
    result = chat_ch(Color::ColorElement::COLOR_CHAT_ERROR);
  } else if (line.rfind(ICON_THINK, 0) == 0) {
    result = chat_ch(Color::ColorElement::COLOR_CHAT_THINKING);
  } else {
    result = chat_ch(Color::ColorElement::COLOR_CHAT_DEFAULT);
  }
  return result;
}

void Tui::redraw_chat() {
  ncplane_erase(chatpl_);
  unsigned rows, cols;
  ncplane_dim_yx(chatpl_, &rows, &cols);

  std::lock_guard lk(lines_mutex_);

  struct VisualLine {
    std::string text;
    uint64_t    ch;
  };

  std::vector<VisualLine> visual;
  visual.reserve(chat_lines_.size());

  for (const std::string &line : chat_lines_) {
    if (utils::is_blank(line)) {
      continue;
    }
    const auto ch = get_line_color(line);
    const auto display = (line.rfind("[logo_", 0) == 0 && line.size() > 8) ? line.substr(8) : line;
    for (const auto &segment : utils::split_utf8_string(display, cols)) {
      visual.push_back({segment + "\n", ch});
    }
  }

  const int total   = static_cast<int>(visual.size());
  const int visible = static_cast<int>(rows);
  const int start   = std::max(0, total - visible - input_.get_scroll_offset());
  const int end     = std::min(total, start + visible);

  for (int i = start, row = 0; i < end; ++i, ++row) {
    ncplane_set_channels(chatpl_, visual[i].ch);
    const int result = ncplane_puttext(chatpl_, row, NCALIGN_LEFT, visual[i].text.c_str(), nullptr);
    if (result > 0 && result > (int)cols) {
      log_write(LEVEL_INFO, "tui", "ncplane_puttext wrapped text row:%d cols:%d result:%d", row, cols, result);
      const int extra = (result / cols);
      row += extra;
    }
  }
}

void Tui::redraw_input() const {
  ncplane_erase(inputpl_);
  set_plane_bg(inputpl_, Color::ColorElement::INPUT_BACKGROUND);
  if (thinking_) {
    static constexpr const char *BLOCKS[] = { "·", "∙", "•", "◦", "∙", "·" };
    static constexpr int    N_BLOCKS = 6;
    static constexpr double FREQ     = 0.25;
    static constexpr double SPEED    = 0.15;
    static constexpr int    DELAY    = 12;
    if (spinner_frame_ < DELAY) {
      // gentle gradient separator during the pause
      for (int col = 0; col < term_cols_; ++col) {
        float t = static_cast<float>(col) / std::max(1, term_cols_ - 1);
        int r = 55 + static_cast<int>(t * 25);
        int g = 85 + static_cast<int>(t * 35);
        int b = 120 + static_cast<int>(t * 45);
        ncplane_set_channels(inputpl_, inp_ch(r, g, b));
        ncplane_putstr_yx(inputpl_, 0, col, "─");
      }
    } else {
      int frame = spinner_frame_ - DELAY;
      double pulse = 0.85 + 0.15 * std::sin(frame * 0.08);
      for (int col = 0; col < term_cols_; ++col) {
        double phase = (col * FREQ) - (frame * SPEED);
        double wave = (std::sin(phase) + 1.0) * 0.5;
        int idx = static_cast<int>(wave * (N_BLOCKS - 1));
        idx = std::max(0, std::min(idx, N_BLOCKS - 1));
        int r = static_cast<int>((60 + wave * 30) * pulse);
        int g = static_cast<int>((120 + wave * 80) * pulse);
        int b = static_cast<int>((180 + wave * 60) * pulse);
        ncplane_set_channels(inputpl_, inp_ch(r, g, b));
        ncplane_putstr_yx(inputpl_, 0, col, BLOCKS[idx]);
      }
    }
    ncplane_set_channels(inputpl_, inp_ch(140, 140, 180));
    ncplane_putstr_yx(inputpl_, 1, 2, thinking_phrase_.c_str());
  } else {
    // gradient border
    for (int col = 0; col < term_cols_; ++col) {
      float t = static_cast<float>(col) / std::max(1, term_cols_ - 1);
      int r = 55 + static_cast<int>(t * 25);
      int g = 85 + static_cast<int>(t * 35);
      int b = 120 + static_cast<int>(t * 45);
      ncplane_set_channels(inputpl_, inp_ch(r, g, b));
      ncplane_putstr_yx(inputpl_, 0, col, "─");
    }

    // draw the prompt character
    const std::string prompt = " ❯ ";
    const int prompt_cols = 4;
    set_plane_fg(inputpl_, Color::ColorElement::INPUT_PROMPT);
    ncplane_putstr_yx(inputpl_, 1, 0, prompt.c_str());

    // draw the input text before the cursor
    int max_w = std::max(0, term_cols_ - prompt_cols - 1);
    std::string visible = input_.get_input_buf();
    int view_offset = 0;
    if (visible.size() > (size_t)max_w && max_w > 0) {
      view_offset = static_cast<int>(visible.size() - max_w);
      visible = visible.substr(view_offset);
    }
    int cur_in_view = std::max(0, static_cast<int>(input_.get_cursor_pos() - view_offset));
    cur_in_view = std::min(cur_in_view, static_cast<int>(visible.size()));
    std::string before = visible.substr(0, cur_in_view);
    std::string after  = cur_in_view < static_cast<int>(visible.size()) ? visible.substr(cur_in_view + 1) : "";
    char cursor_ch_val = cur_in_view < static_cast<int>(visible.size()) ? visible[cur_in_view] : ' ';
    set_plane_fg(inputpl_, Color::ColorElement::INPUT_TEXT);
    ncplane_putstr_yx(inputpl_, 1, prompt_cols, before.c_str());

    // draw the cursor
    int cx = prompt_cols + cur_in_view;
    set_plane_fg(inputpl_, Color::ColorElement::INPUT_BACKGROUND);
    set_plane_bg(inputpl_, Color::ColorElement::INPUT_CURSOR);
    char cbuf[2] = { cursor_ch_val, '\0' };
    ncplane_putstr_yx(inputpl_, 1, cx, cbuf);

    // reset colors
    set_plane_bg(inputpl_, Color::ColorElement::INPUT_BACKGROUND);
    set_plane_fg(inputpl_, Color::ColorElement::INPUT_TEXT);

    // draw any text following the cursor
    if (!after.empty()) {
      ncplane_putstr_yx(inputpl_, 1, cx + 1, after.c_str());
    }

    // draw completion suffix in dimmed color
    if (input_.completion_active()) {
      set_plane_fg(inputpl_, Color::ColorElement::INPUT_COMPLETION);
      ncplane_putstr_yx(inputpl_, 1, cx + 1 + static_cast<int>(after.size()),
                        input_.completion_suffix().c_str());
    }
  }
}

void Tui::redraw_all() {
  redraw_header();
  redraw_chat();
  redraw_input();
  notcurses_render(nc_);
}

void Tui::tick_spinner() {
  ++spinner_frame_;
  redraw_header();
  redraw_input();
  notcurses_render(nc_);
}

void Tui::set_thinking(bool on) {
  thinking_ = on;
  if (on) {
    static const char *PHRASES[] = {
      "thinking…",
      "pondering…",
      "mulling…",
      "chewing on that…",
      "ruminating…",
      "contemplating…",
      "deliberating…",
      "waxing philosophical…",
      "stroking my digital beard…",
      "consulting my inner monologue…",
      "vibing…",
      "simulating intelligence…",
      "warming up the neurons…",
      "aligning the tokens…",
      "dreaming in vectors…",
      "brewing thoughts…",
      "tapping into the latent space…",
      "meditating on embeddings…",
      "spinning up synapses…",
      "cooking up a response…",
    };
    static const int N = sizeof(PHRASES) / sizeof(PHRASES[0]);
    thinking_phrase_ = PHRASES[std::rand() % N];
  } else {
    spinner_frame_ = 0;
  }
  redraw_header();
  redraw_input();
  notcurses_render(nc_);
}

void Tui::update_usage(float tokens_sec, const ModelMemoryInfo &mem) {
  tokens_per_sec_ = tokens_sec;
  kv_used_    = mem.kv_used;
  kv_total_   = mem.kv_total;
  kv_percent_ = mem.kv_percent;
  vram_used_  = mem.vram_used;
  vram_total_ = mem.vram_total;
}

//
// TuiState content helpers
//
void Tui::append_line(const std::string &line) {
  std::lock_guard<std::mutex> lk(lines_mutex_);
  chat_lines_.push_back(line);
}

void Tui::append_lines(const std::vector<std::string> &lines) {
  for (const auto &line : lines) {
    append_line(line);
  }
  redraw_all();
}

void Tui::append_token(const std::string &token) {
  append_line(token);
  redraw_chat();
  notcurses_render(nc_);
}

//
// Creates a centred floating plane with a border and a status message.
// The popup sits above all other planes and blocks until explicitly dismissed.
//
void Tui::show_modal_popup(const std::string &title, const std::string &message) {
  // Dismiss any previous popup first.
  dismiss_modal_popup();

  // Clamp popup size to terminal.
  int popup_w = std::min(static_cast<int>(message.size()) + 8, term_cols_ - 4);
  popup_w = std::max(popup_w, 20);
  int popup_h = 5;
  int py = std::max(0, (term_rows_ - popup_h) / 2);
  int px = std::max(0, (term_cols_ - popup_w) / 2);

  ncplane_options opts{};
  opts.y    = py; opts.x    = px;
  opts.rows = static_cast<unsigned>(popup_h);
  opts.cols = static_cast<unsigned>(popup_w);
  modal_plane_ = ncplane_create(stdpl_, &opts);
  if (!modal_plane_) return;

  // Themed popup box (single-line border, theme colors).
  draw_popup_box(modal_plane_, popup_h, popup_w);

  // Title bar.
  auto tc = theme_->get_popup_color();
  auto bg = theme_->get_popup_background();
  uint64_t text_ch = NCCHANNELS_INITIALIZER(tc.r, tc.g, tc.b, bg.r, bg.g, bg.b);
  ncplane_set_channels(modal_plane_, text_ch);
  ncplane_putstr_yx(modal_plane_, 0, 2, title.c_str());

  // Message.
  ncplane_set_channels(modal_plane_, text_ch);
  int max_msg = popup_w - 4;
  std::string display = message.size() > static_cast<size_t>(max_msg)
    ? message.substr(0, max_msg)
    : message;
  ncplane_putstr_yx(modal_plane_, 2, 2, display.c_str());

  notcurses_render(nc_);
}

void Tui::dismiss_modal_popup() {
  if (modal_plane_) {
    ncplane_destroy(modal_plane_);
    modal_plane_ = nullptr;
    redraw_all();
  }
}

//
// ─── Report Popup ───────────────────────────────────────────────────
// Centred floating plane sized to fit multi-line report content.
// Blocks until the user presses Enter or Esc, then dismisses itself.
//
void Tui::show_report_popup(const std::string &title,
                             const std::vector<std::string> &lines) {
  if (lines.empty()) {
    return;
  }
  // Find the longest line to size the popup width.
  size_t max_len = 0;
  for (const auto &line : lines) {
    if (line.size() > max_len) {
      max_len = line.size();
    }
  }
  // Clamp popup dimensions to terminal.
  int popup_w = std::min(static_cast<int>(max_len) + 4, term_cols_ - 4);
  popup_w = std::max(popup_w, 20);
  int popup_h = static_cast<int>(lines.size()) + 2;
  popup_h = std::min(popup_h, term_rows_ - 4);
  popup_h = std::max(popup_h, 5);
  int py = std::max(0, (term_rows_ - popup_h) / 2);
  int px = std::max(0, (term_cols_ - popup_w) / 2);
  ncplane_options opts{};
  opts.y    = py;
  opts.x    = px;
  opts.rows = static_cast<unsigned>(popup_h);
  opts.cols = static_cast<unsigned>(popup_w);
  modal_plane_ = ncplane_create(stdpl_, &opts);
  if (!modal_plane_) {
    return;
  }
  draw_popup_box(modal_plane_, popup_h, popup_w);
  auto tc = theme_->get_popup_color();
  auto bg = theme_->get_popup_background();
  uint64_t text_ch = NCCHANNELS_INITIALIZER(tc.r, tc.g, tc.b, bg.r, bg.g, bg.b);
  // Title on row 0.
  ncplane_set_channels(modal_plane_, text_ch);
  ncplane_putstr_yx(modal_plane_, 0, 2, title.c_str());
  // Content lines starting at row 2.
  int max_line = popup_w - 4;
  for (size_t i = 0; i < lines.size() && static_cast<int>(i) + 2 < popup_h; i++) {
    std::string display = lines[i];
    if (static_cast<int>(display.size()) > max_line) {
      display = display.substr(0, max_line);
    }
    ncplane_putstr_yx(modal_plane_, static_cast<int>(i) + 2, 2, display.c_str());
  }
  // Hint line at the bottom.
  uint32_t dim_r = tc.r * 60 / 100;
  uint32_t dim_g = tc.g * 60 / 100;
  uint32_t dim_b = tc.b * 60 / 100;
  uint64_t hint_ch = NCCHANNELS_INITIALIZER(dim_r, dim_g, dim_b, bg.r, bg.g, bg.b);
  ncplane_set_channels(modal_plane_, hint_ch);
  ncplane_putstr_yx(modal_plane_, popup_h - 1, 2, "Press Enter or Esc to close");
  notcurses_render(nc_);
  // Block until Enter or Esc.
  for (;;) {
    InputEvent ev = get_event();
    if (ev.is(Key::ENTER) || ev.is(Key::NL) || ev.is(Key::CR) ||
        ev.is(Key::ESCAPE)) {
      break;
    }
  }
  dismiss_modal_popup();
}
//
// ─── Progress Modal ─────────────────────────────────────────────────
//
void Tui::show_progress_modal(const std::string &, int total) {
  dismiss_modal_popup();
  progress_total_ = total;
  progress_current_ = 0;
  progress_chunks_ = 0;

  int popup_w = std::min(term_cols_ - 8, 50);
  popup_w = std::max(popup_w, 30);
  int popup_h = 5;
  int py = std::max(0, (term_rows_ - popup_h) / 2);
  int px = std::max(0, (term_cols_ - popup_w) / 2);

  ncplane_options opts{};
  opts.y    = py; opts.x    = px;
  opts.rows = static_cast<unsigned>(popup_h);
  opts.cols = static_cast<unsigned>(popup_w);
  modal_plane_ = ncplane_create(stdpl_, &opts);
  if (!modal_plane_) return;

  draw_popup_box(modal_plane_, popup_h, popup_w);
  update_progress(0, total, 0);
}

void Tui::update_progress(int current, int total, int chunks) {
  progress_current_ = current;
  progress_total_ = total;
  progress_chunks_ = chunks;
  if (!modal_plane_) return;

  auto tc = theme_->get_popup_color();
  auto bg = theme_->get_popup_background();
  uint64_t text_ch = NCCHANNELS_INITIALIZER(tc.r, tc.g, tc.b, bg.r, bg.g, bg.b);
  ncplane_set_channels(modal_plane_, text_ch);

  // Title line
  ncplane_erase(modal_plane_);
  draw_popup_box(modal_plane_, 5, ncplane_dim_x(modal_plane_));
  ncplane_set_channels(modal_plane_, text_ch);

  int bar_w = ncplane_dim_x(modal_plane_) - 12;
  int pct = (total > 0) ? (current * 100) / total : 0;

  // Line 1: title
  ncplane_putstr_yx(modal_plane_, 0, 2, "Working…");

  // Line 2: gradient progress bar with shimmer edge
  int filled = (bar_w * pct) / 100;
  for (int i = 0; i < bar_w; i++) {
    float t = static_cast<float>(i) / std::max(1, bar_w - 1);
    if (i < filled) {
      int r = static_cast<int>(30 + t * 20);
      int g = static_cast<int>(100 + t * 100);
      int b = static_cast<int>(200 + t * 55);
      uint64_t ch = NCCHANNELS_INITIALIZER(r, g, b, bg.r, bg.g, bg.b);
      ncplane_set_channels(modal_plane_, ch);
      ncplane_putstr_yx(modal_plane_, 1, 2 + i, "█");
    } else if (i == filled && pct > 0 && pct < 100) {
      uint64_t ch = NCCHANNELS_INITIALIZER(180, 240, 255, bg.r, bg.g, bg.b);
      ncplane_set_channels(modal_plane_, ch);
      ncplane_putstr_yx(modal_plane_, 1, 2 + i, "▐");
    } else {
      uint64_t ch = NCCHANNELS_INITIALIZER(40, 60, 80, bg.r, bg.g, bg.b);
      ncplane_set_channels(modal_plane_, ch);
      ncplane_putstr_yx(modal_plane_, 1, 2 + i, "░");
    }
  }
  ncplane_set_channels(modal_plane_, text_ch);
  std::string pct_str = std::format(" {}%", pct);
  ncplane_putstr_yx(modal_plane_, 1, 2 + bar_w, pct_str.c_str());

  // Line 3: detail
  std::string detail = std::format("  {}/{} files  ({} chunks)",
                                   current, total, chunks);
  ncplane_putstr_yx(modal_plane_, 2, 2, detail.c_str());

  // Line 4: hint
  ncplane_putstr_yx(modal_plane_, 3, 2, "  Esc to abort");

  notcurses_render(nc_);
}

void Tui::dismiss_progress_modal() {
  dismiss_modal_popup();
}

bool Tui::poll_escape() {
  ncinput ni{};
  notcurses_get_nblock(nc_, &ni);
  if (ni.id == NCKEY_ESC) {
    return true;
  }
  if (ni.id == NCKEY_RESIZE) {
    resize();
  }
  return false;
}

//
// ─── Tui::file_picker ────────────────────────────────────────────────
// Unified interactive directory/file browser used by /rag, /model, /embed.
// title_hint appears in the popup header (e.g. "RAG Folder", "Model File").
//
// Keyboard:
//   ↑/↓        navigate list
//   Enter      descend into directory, or select a file
//   a          accept (select) the current directory
//   Backspace  go up one directory
//   Esc        cancel → returns ""
//
// Returns the chosen path, or "" on cancel.
//
std::string Tui::file_picker(const std::string &start_dir,
                             const std::string &title_hint) {
  std::string current_dir = start_dir;
  {
    std::error_code ec;
    auto canon = fs::canonical(start_dir, ec);
    if (!ec) current_dir = canon.string();
  }
  auto load_entries = [](const std::string &dir,
                         std::vector<std::string> &entries)
  {
    entries.clear();
    std::error_code ec;
    if (fs::path(dir).has_parent_path() &&
        fs::path(dir) != fs::path(dir).root_path())
      entries.emplace_back("..");
    std::vector<std::string> dirs, files;
    for (const auto &e : fs::directory_iterator(dir, ec)) {
      if (ec) break;
      std::string name = e.path().filename().string();
      if (name.empty() || name[0] == '.') continue;
      if (e.is_directory()) dirs.push_back(name);
      else                  files.push_back(name);
    }
    ranges::sort(dirs);
    ranges::sort(files);
    for (auto &d : dirs)  entries.push_back(d + "/");
    for (auto &f : files) entries.push_back(f);
  };

  std::vector<std::string> entries;
  int selected = 0;
  int scroll   = 0;

  // Popup dimensions.
  static constexpr int PW = 60;
  static constexpr int PH = 20;
  int py = std::max(0, (term_rows_ - PH) / 2);
  int px = std::max(0, (term_cols_ - PW) / 2);

  ncplane_options opts{};
  opts.y = py; opts.x = px;
  opts.rows = static_cast<unsigned>(PH); opts.cols = static_cast<unsigned>(PW);
  struct ncplane *picker = ncplane_create(stdpl_, &opts);
  if (!picker) return "";

  // Hint line — always shows 'a=select dir' so the user knows how to
  // accept the current directory at any point.
  std::string hint_line = "↑↓ nav  Enter open  a=select dir  Esc cancel";

  // Pre-compute theme colors for the picker.
  auto tc  = theme_->get_popup_color();
  auto bg  = theme_->get_popup_background();
  auto brd = theme_->get_popup_border();

  // Helper: build a channel with the popup background.
  auto ch = [&](uint32_t r, uint32_t g, uint32_t b) -> uint64_t {
    return NCCHANNELS_INITIALIZER(r, g, b, bg.r, bg.g, bg.b);
  };

  auto draw_picker = [&]() {
    ncplane_erase(picker);
    draw_popup_box(picker, PH, PW);

    // Title
    ncplane_set_channels(picker, ch(tc.r, tc.g, tc.b));
    std::string title_str = " 📂 " + title_hint + " Picker ";
    if (static_cast<int>(title_str.size()) > PW - 4) title_str = title_str.substr(0, PW - 4);
    ncplane_putstr_yx(picker, 0, 2, title_str.c_str());

    // Current path (truncated).
    std::string path_display = current_dir;
    if (static_cast<int>(path_display.size()) > PW - 4) {
      path_display = "…" + path_display.substr(path_display.size() - (PW - 5));
    }
    ncplane_set_channels(picker, ch(tc.r, tc.g, tc.b));
    ncplane_putstr_yx(picker, 1, 2, path_display.c_str());

    // Hint line (bottom interior row) — dimmed.
    uint32_t dim_r = tc.r * 70 / 100;
    uint32_t dim_g = tc.g * 70 / 100;
    uint32_t dim_b = tc.b * 70 / 100;
    ncplane_set_channels(picker, ch(dim_r, dim_g, dim_b));
    std::string hint_trunc = hint_line;
    if (static_cast<int>(hint_trunc.size()) > PW - 4) hint_trunc = hint_trunc.substr(0, PW - 4);
    ncplane_putstr_yx(picker, PH - 2, 2, hint_trunc.c_str());

    // Entry list.
    int list_rows = PH - 5;
    if (selected < scroll) {
      scroll = selected;
    }
    if (selected >= scroll + list_rows) {
      scroll = selected - list_rows + 1;
    }
    for (int i = 0; i < list_rows; ++i) {
      int idx = scroll + i;
      if (idx >= static_cast<int>(entries.size())) break;
      bool is_selected = (idx == selected);
      bool is_dir = !entries[idx].empty() && entries[idx].back() == '/';
      uint64_t entry_ch;
      if (is_selected) {
        // Inverted: fg = popup bg, bg = popup border.
        entry_ch = NCCHANNELS_INITIALIZER(bg.r, bg.g, bg.b, brd.r, brd.g, brd.b);
      } else if (is_dir) {
        entry_ch = ch(tc.r, tc.g, tc.b);
      } else {
        // Files: dimmed.
        entry_ch = ch(dim_r, dim_g, dim_b);
      }
      ncplane_set_channels(picker, entry_ch);
      std::string label = (is_selected ? " ▶ " : "   ") + entries[idx];
      if (static_cast<int>(label.size()) > PW - 2) label = label.substr(0, PW - 2);
      while (static_cast<int>(label.size()) < PW - 2) label += ' ';
      ncplane_putstr_yx(picker, 2 + i, 1, label.c_str());
    }
    notcurses_render(nc_);
  };

  std::string result;
  load_entries(current_dir, entries);
  draw_picker();

  for (;;) {
    InputEvent ev = get_event();
    if (ev.is(Key::ESCAPE)) {
      break;
    }
    if (ev.is(Key::UP)) {
      if (selected > 0) --selected;
      draw_picker();
      continue;
    }
    if (ev.is(Key::DOWN)) {
      if (selected + 1 < static_cast<int>(entries.size())) {
        ++selected;
      }
      draw_picker();
      continue;
    }
    // 'a'/'A' — accept (select) the highlighted folder.
    // Only works when the selection is over a folder, not ".." or a file.
    if (ev.val() == 'a' || ev.val() == 'A') {
      if (selected < static_cast<int>(entries.size())) {
        const std::string &entry = entries[selected];
        if (!entry.empty() && entry.back() == '/' && entry != "..") {
          result = current_dir + "/" + entry.substr(0, entry.size() - 1);
          break;
        }
      }
    }
    if (ev.is(Key::BACKSPACE) || ev.is(Key::ESCAPE)) {
      // Go up one level.
      fs::path p(current_dir);
      if (p.has_parent_path() && p != p.root_path()) {
        current_dir = p.parent_path().string();
        load_entries(current_dir, entries);
        selected = 0; scroll = 0;
        draw_picker();
      }
      continue;
    }
    if (ev.is(Key::ENTER) || ev.is(Key::NL) || ev.is(Key::CR)) {
      if (entries.empty()) {
        continue;
      }
      const std::string &entry = entries[selected];
      if (entry == "..") {
        fs::path p(current_dir);
        if (p.has_parent_path() && p != p.root_path()) {
          current_dir = p.parent_path().string();
          load_entries(current_dir, entries);
          selected = 0;
          scroll = 0;
          draw_picker();
        }
      } else if (!entry.empty() && entry.back() == '/') {
        current_dir += "/" + entry.substr(0, entry.size() - 1);
        std::error_code ec;
        auto canon = fs::canonical(current_dir, ec);
        if (!ec) current_dir = canon.string();
        load_entries(current_dir, entries);
        selected = 0;
        scroll = 0;
        draw_picker();
      } else {
        result = current_dir + "/" + entry;
        break;
      }
      continue;
    }
  }

  ncplane_destroy(picker);
  redraw_all();
  return result;
}

//
// ─── Tui::list_picker ───────────────────────────────────────────────
// Centered popup showing a selectable list of items.
//   ↑/↓    navigate
//   Enter  select
//   Esc    cancel → returns -1
//
int Tui::list_picker(const std::vector<std::string> &items,
                     const std::string &title_hint) {
  if (items.empty()) return -1;

  static constexpr int PW = 60;
  static constexpr int PH = 20;
  int py = std::max(0, (term_rows_ - PH) / 2);
  int px = std::max(0, (term_cols_ - PW) / 2);

  ncplane_options opts{};
  opts.y = py; opts.x = px;
  opts.rows = static_cast<unsigned>(PH); opts.cols = static_cast<unsigned>(PW);
  ncplane *picker = ncplane_create(stdpl_, &opts);
  if (!picker) return -1;

  auto tc  = theme_->get_popup_color();
  auto bg  = theme_->get_popup_background();
  auto brd = theme_->get_popup_border();

  auto ch = [&](uint32_t r, uint32_t g, uint32_t b) -> uint64_t {
    return NCCHANNELS_INITIALIZER(r, g, b, bg.r, bg.g, bg.b);
  };

  int selected = 0;
  int scroll   = 0;

  auto draw_picker = [&]() {
    ncplane_erase(picker);
    draw_popup_box(picker, PH, PW);

    // Title
    ncplane_set_channels(picker, ch(tc.r, tc.g, tc.b));
    std::string title_str = " 📋 " + title_hint + " ";
    if (static_cast<int>(title_str.size()) > PW - 4) title_str = title_str.substr(0, PW - 4);
    ncplane_putstr_yx(picker, 0, 2, title_str.c_str());

    // Hint line (bottom interior row) — dimmed.
    uint32_t dim_r = tc.r * 70 / 100;
    uint32_t dim_g = tc.g * 70 / 100;
    uint32_t dim_b = tc.b * 70 / 100;
    ncplane_set_channels(picker, ch(dim_r, dim_g, dim_b));
    std::string hint = "↑↓ nav  Enter select  Esc cancel";
    if (static_cast<int>(hint.size()) > PW - 4) hint = hint.substr(0, PW - 4);
    ncplane_putstr_yx(picker, PH - 2, 2, hint.c_str());

    // Entry list.
    int list_rows = PH - 4;
    if (selected < scroll) scroll = selected;
    if (selected >= scroll + list_rows) scroll = selected - list_rows + 1;
    for (int i = 0; i < list_rows; ++i) {
      int idx = scroll + i;
      if (idx >= static_cast<int>(items.size())) break;
      bool is_selected = (idx == selected);
      uint64_t entry_ch;
      if (is_selected) {
        entry_ch = NCCHANNELS_INITIALIZER(bg.r, bg.g, bg.b, brd.r, brd.g, brd.b);
      } else {
        entry_ch = ch(tc.r, tc.g, tc.b);
      }
      ncplane_set_channels(picker, entry_ch);
      std::string label = (is_selected ? " ▶ " : "   ") + items[idx];
      if (static_cast<int>(label.size()) > PW - 2) label = label.substr(0, PW - 2);
      while (static_cast<int>(label.size()) < PW - 2) label += ' ';
      ncplane_putstr_yx(picker, 1 + i, 1, label.c_str());
    }
    notcurses_render(nc_);
  };

  draw_picker();

  int result = -1;
  for (;;) {
    InputEvent ev = get_event();
    if (ev.is(Key::ESCAPE)) {
      break;
    }
    if (ev.is(Key::UP)) {
      if (selected > 0) --selected;
      draw_picker();
      continue;
    }
    if (ev.is(Key::DOWN)) {
      if (selected + 1 < static_cast<int>(items.size())) ++selected;
      draw_picker();
      continue;
    }
    if (ev.is(Key::ENTER) || ev.is(Key::NL) || ev.is(Key::CR)) {
      result = selected;
      break;
    }
  }

  ncplane_destroy(picker);
  redraw_all();
  return result;
}

// ─── text_editor helpers ─────────────────────────────────────────────

struct VSeg { int lrow; int col; int len; };

struct EditorState {
  std::vector<std::string> lines;
  int cur_lrow = 0;
  int cur_lcol = 0;
  int scroll = 0;
  int text_rows = 0;
  int wrap_w = 0;
};

static std::vector<VSeg> wrap_lines(const EditorState &st) {
  std::vector<VSeg> vis;
  for (int r = 0; r < static_cast<int>(st.lines.size()); ++r) {
    const std::string &ln = st.lines[r];
    int c = 0;
    if (ln.empty()) {
      vis.push_back({r, 0, 0});
      continue;
    }
    while (c < static_cast<int>(ln.size())) {
      int rem = static_cast<int>(ln.size()) - c;
      if (rem <= st.wrap_w) {
        vis.push_back({r, c, rem});
        break;
      }
      int brk = -1;
      for (int i = c + st.wrap_w - 1; i >= c; --i) {
        if (ln[i] == ' ') { brk = i; break; }
      }
      if (brk > c) {
        vis.push_back({r, c, brk - c});
        c = brk + 1;
      } else {
        vis.push_back({r, c, st.wrap_w});
        c += st.wrap_w;
      }
    }
  }
  return vis;
}

static int find_vrow(const std::vector<VSeg> &vis, int lrow, int lcol) {
  for (int i = 0; i < static_cast<int>(vis.size()); ++i) {
    if (vis[i].lrow == lrow && lcol >= vis[i].col &&
        lcol <= vis[i].col + vis[i].len) {
      return i;
    }
  }
  for (int i = 0; i < static_cast<int>(vis.size()); ++i) {
    if (vis[i].lrow == lrow) return i;
  }
  return 0;
}

static void draw_editor_popup(ncplane *editor, int PH, int PW,
                              const EditorState &st, const std::string &title,
                              ColorTheme *theme, notcurses *nc) {
  ncplane_erase(editor);

  auto tc  = theme->get_popup_color();
  auto bg  = theme->get_popup_background();
  auto brd = theme->get_popup_border();

  // Border.
  uint64_t base_ch = NCCHANNELS_INITIALIZER(bg.r, bg.g, bg.b, bg.r, bg.g, bg.b);
  ncplane_set_base(editor, " ", 0, base_ch);
  uint64_t border_ch = 0;
  ncchannels_set_fg_rgb8(&border_ch, brd.r, brd.g, brd.b);
  ncchannels_set_bg_rgb8(&border_ch, bg.r, bg.g, bg.b);
  auto load = [&](nccell &c, const char *s) {
    nccell_load(editor, &c, s);
    c.channels = border_ch;
  };
  nccell ul = {}, ur = {}, ll = {}, lr = {}, hl = {}, vl = {};
  load(ul, "\u250c"); load(ur, "\u2510"); load(ll, "\u2514");
  load(lr, "\u2518"); load(hl, "\u2500"); load(vl, "\u2502");
  ncplane_box_sized(editor, &ul, &ur, &ll, &lr, &hl, &vl, PH, PW, 0);
  nccell_release(editor, &ul); nccell_release(editor, &ur);
  nccell_release(editor, &ll); nccell_release(editor, &lr);
  nccell_release(editor, &hl); nccell_release(editor, &vl);

  auto ch = [&](uint32_t r, uint32_t g, uint32_t b) -> uint64_t {
    return NCCHANNELS_INITIALIZER(r, g, b, bg.r, bg.g, bg.b);
  };

  // Title bar.
  ncplane_set_channels(editor, ch(tc.r, tc.g, tc.b));
  std::string title_str = " \u270f\ufe0f  " + title + " ";
  if (static_cast<int>(title_str.size()) > PW - 4) title_str = title_str.substr(0, PW - 4);
  ncplane_putstr_yx(editor, 0, 2, title_str.c_str());

  // Hint bar.
  uint32_t dim_r = tc.r * 70 / 100;
  uint32_t dim_g = tc.g * 70 / 100;
  uint32_t dim_b = tc.b * 70 / 100;
  ncplane_set_channels(editor, ch(dim_r, dim_g, dim_b));
  std::string hint = "Ctrl+S submit  Esc cancel  \u2191\u2193\u2190\u2192 move  PgUp/PgDn scroll";
  if (static_cast<int>(hint.size()) > PW - 4) hint = hint.substr(0, PW - 4);
  ncplane_putstr_yx(editor, PH - 2, 2, hint.c_str());

  // Compute visual lines.
  std::vector<VSeg> vis = wrap_lines(st);
  int cur_v = find_vrow(vis, st.cur_lrow, st.cur_lcol);

  // Clamp scroll.
  int scroll = st.scroll;
  if (cur_v < scroll) scroll = cur_v;
  if (cur_v >= scroll + st.text_rows) scroll = cur_v - st.text_rows + 1;
  if (scroll < 0) scroll = 0;

  // Draw text area.
  for (int i = 0; i < st.text_rows; ++i) {
    int vi = scroll + i;
    if (vi >= static_cast<int>(vis.size())) break;

    bool is_cursor = (vi == cur_v);
    uint64_t line_ch;
    if (is_cursor) {
      line_ch = NCCHANNELS_INITIALIZER(bg.r, bg.g, bg.b, brd.r, brd.g, brd.b);
    } else {
      line_ch = ch(tc.r, tc.g, tc.b);
    }
    ncplane_set_channels(editor, line_ch);

    std::string display = st.lines[vis[vi].lrow].substr(vis[vi].col, vis[vi].len);
    while (static_cast<int>(display.size()) < st.wrap_w) display += ' ';
    ncplane_putstr_yx(editor, 1 + i, 1, display.c_str());

    if (is_cursor) {
      int cx = 1 + (st.cur_lcol - vis[vi].col);
      if (cx >= 1 && cx < PW - 1) {
        uint64_t cur_ch = NCCHANNELS_INITIALIZER(brd.r, brd.g, brd.b, tc.r, tc.g, tc.b);
        ncplane_set_channels(editor, cur_ch);
        ncplane_putchar_yx(editor, 1 + i, cx, ' ');
      }
    }
  }
  notcurses_render(nc);
}

// Returns false if the editor should exit.
static bool editor_handle_key(const InputEvent &ev, EditorState &st) {
  if (ev.is(Key::ESCAPE)) return false;
  if (ev.is(Key::S) && ev.is_ctrl()) return false;

  if (ev.is(Key::ENTER) || ev.is(Key::NL) || ev.is(Key::CR)) {
    std::string &cur = st.lines[st.cur_lrow];
    std::string second = cur.substr(st.cur_lcol);
    cur = cur.substr(0, st.cur_lcol);
    st.lines.insert(st.lines.begin() + st.cur_lrow + 1, second);
    st.cur_lrow++;
    st.cur_lcol = 0;
    return true;
  }

  if (ev.is(Key::BACKSPACE)) {
    if (st.cur_lcol > 0) {
      st.lines[st.cur_lrow].erase(st.cur_lcol - 1, 1);
      st.cur_lcol--;
    } else if (st.cur_lrow > 0) {
      st.cur_lcol = static_cast<int>(st.lines[st.cur_lrow - 1].size());
      st.lines[st.cur_lrow] = st.lines[st.cur_lrow - 1] + st.lines[st.cur_lrow];
      st.lines.erase(st.lines.begin() + st.cur_lrow - 1);
      st.cur_lrow--;
    }
    return true;
  }

  if (ev.is(Key::DEL)) {
    if (st.cur_lcol < static_cast<int>(st.lines[st.cur_lrow].size())) {
      st.lines[st.cur_lrow].erase(st.cur_lcol, 1);
    } else if (st.cur_lrow + 1 < static_cast<int>(st.lines.size())) {
      st.lines[st.cur_lrow] += st.lines[st.cur_lrow + 1];
      st.lines.erase(st.lines.begin() + st.cur_lrow + 1);
    }
    return true;
  }

  if (ev.is(Key::LEFT)) {
    if (st.cur_lcol > 0) {
      st.cur_lcol--;
    } else if (st.cur_lrow > 0) {
      st.cur_lrow--;
      st.cur_lcol = static_cast<int>(st.lines[st.cur_lrow].size());
    }
    return true;
  }

  if (ev.is(Key::RIGHT)) {
    if (st.cur_lcol < static_cast<int>(st.lines[st.cur_lrow].size())) {
      st.cur_lcol++;
    } else if (st.cur_lrow + 1 < static_cast<int>(st.lines.size())) {
      st.cur_lrow++;
      st.cur_lcol = 0;
    }
    return true;
  }

  if (ev.is(Key::UP)) {
    std::vector<VSeg> vis = wrap_lines(st);
    int cv = find_vrow(vis, st.cur_lrow, st.cur_lcol);
    if (cv > 0) {
      int target = cv - 1;
      int disp_col = st.cur_lcol - vis[cv].col;
      int new_lcol = vis[target].col + std::min(disp_col, vis[target].len);
      st.cur_lrow = vis[target].lrow;
      st.cur_lcol = new_lcol;
    }
    return true;
  }

  if (ev.is(Key::DOWN)) {
    std::vector<VSeg> vis = wrap_lines(st);
    int cv = find_vrow(vis, st.cur_lrow, st.cur_lcol);
    if (cv + 1 < static_cast<int>(vis.size())) {
      int target = cv + 1;
      int disp_col = st.cur_lcol - vis[cv].col;
      int new_lcol = vis[target].col + std::min(disp_col, vis[target].len);
      st.cur_lrow = vis[target].lrow;
      st.cur_lcol = new_lcol;
    }
    return true;
  }

  if (ev.is(Key::HOME)) { st.cur_lcol = 0; return true; }
  if (ev.is(Key::END)) { st.cur_lcol = static_cast<int>(st.lines[st.cur_lrow].size()); return true; }
  if (ev.is(Key::PAGE_UP)) { st.scroll = std::max(0, st.scroll - st.text_rows); return true; }
  if (ev.is(Key::PAGE_DOWN)) { st.scroll = st.scroll + st.text_rows; return true; }

  if (ev.is_edit() && ev.is_ascii()) {
    st.lines[st.cur_lrow].insert(st.cur_lcol, 1, static_cast<char>(ev.val()));
    st.cur_lcol++;
    return true;
  }
  if (ev.is(Key::SPACE)) {
    st.lines[st.cur_lrow].insert(st.cur_lcol, 1, ' ');
    st.cur_lcol++;
    return true;
  }
  return true;
}

//
// ─── Tui::text_editor ───────────────────────────────────────────────
// Centered popup with a multiline text editing area.
//   Ctrl+S      submit → returns the text
//   Esc         cancel → returns empty string
//   ↑↓←→       cursor movement
//   Home/End   line start/end
//   PgUp/PgDn  scroll
//   Backspace/Del  delete characters
//
// Long lines are word-wrapped to fit the display width.
//
std::string Tui::text_editor(const std::string &title,
                             const std::string &initial_text) {
  int PW = std::max(60, std::min(120, term_cols_ * 80 / 100));
  int PH = std::max(15, std::min(30, term_rows_ * 50 / 100));
  int py = std::max(0, (term_rows_ - PH) / 2);
  int px = std::max(0, (term_cols_ - PW) / 2);

  ncplane_options opts{};
  opts.y = py; opts.x = px;
  opts.rows = static_cast<unsigned>(PH); opts.cols = static_cast<unsigned>(PW);
  ncplane *editor = ncplane_create(stdpl_, &opts);
  if (!editor) return "";

  EditorState st;
  st.wrap_w = PW - 2;
  st.text_rows = PH - 4;
  if (initial_text.empty()) {
    st.lines.push_back("");
  } else {
    std::istringstream iss(initial_text);
    std::string line;
    while (std::getline(iss, line)) {
      st.lines.push_back(line);
    }
  }

  draw_editor_popup(editor, PH, PW, st, title, theme_.get(), nc_);

  bool submitted = false;
  for (;;) {
    InputEvent ev = get_event();
    if (ev.is(Key::ESCAPE)) break;
    if (ev.is(Key::S) && ev.is_ctrl()) { submitted = true; break; }
    editor_handle_key(ev, st);
    draw_editor_popup(editor, PH, PW, st, title, theme_.get(), nc_);
  }

  ncplane_destroy(editor);
  redraw_all();

  if (!submitted) return "";

  std::string result;
  for (size_t i = 0; i < st.lines.size(); ++i) {
    result += st.lines[i];
    if (i + 1 < st.lines.size()) result += "\n";
  }
  return result;
}

//
// ─── Tui::confirm_dialog ─────────────────────────────────────────────
// Centered popup dialog for y/n confirmation.
//   y / Y / Enter  → true
//   n / N / Esc    → false
//   other keys     → ignored
//
bool Tui::confirm_dialog(const std::string &prompt) {
  // Create a centered popup plane.
  int popup_w = std::min(static_cast<int>(prompt.size()) + 16, term_cols_ - 4);
  popup_w = std::max(popup_w, 40);
  int popup_h = 6;
  int py = std::max(0, (term_rows_ - popup_h) / 2);
  int px = std::max(0, (term_cols_ - popup_w) / 2);

  ncplane_options opts{};
  opts.y    = py; opts.x    = px;
  opts.rows = static_cast<unsigned>(popup_h);
  opts.cols = static_cast<unsigned>(popup_w);
  ncplane *popup = ncplane_create(stdpl_, &opts);
  if (!popup) return false;

  // Themed popup box (single-line border).
  draw_popup_box(popup, popup_h, popup_w);

  auto tc = theme_->get_popup_color();
  auto bg = theme_->get_popup_background();
  uint64_t text_ch = NCCHANNELS_INITIALIZER(tc.r, tc.g, tc.b, bg.r, bg.g, bg.b);

  // Prompt text (row 1).
  ncplane_set_channels(popup, text_ch);
  std::string display = prompt;
  int max_prompt = popup_w - 4;
  if (static_cast<int>(display.size()) > max_prompt) {
    display = display.substr(0, max_prompt);
  }
  ncplane_putstr_yx(popup, 1, 2, display.c_str());

  // Hint line (row 4) — dimmed.
  uint32_t dim_r = tc.r * 70 / 100;
  uint32_t dim_g = tc.g * 70 / 100;
  uint32_t dim_b = tc.b * 70 / 100;
  uint64_t hint_ch = NCCHANNELS_INITIALIZER(dim_r, dim_g, dim_b, bg.r, bg.g, bg.b);
  ncplane_set_channels(popup, hint_ch);
  ncplane_putstr_yx(popup, 4, 2, "[y]es  [n]o  (Enter confirm, Esc cancel)");

  notcurses_render(nc_);

  // Block until a valid response.
  bool result = false;
  for (;;) {
    InputEvent ev = get_event();
    uint32_t key = ev.val();
    if (key == 'y' || key == 'Y' || ev.is(Key::ENTER) || ev.is(Key::NL) || ev.is(Key::CR)) {
      result = true;
      break;
    }
    if (key == 'n' || key == 'N' || ev.is(Key::ESCAPE)) {
      result = false;
      break;
    }
    // Other keys ignored.
  }

  ncplane_destroy(popup);
  redraw_all();
  return result;
}

bool Tui::has_input() const {
  // 10ms block
  int fd = notcurses_inputready_fd(nc_);
  struct pollfd pfd = { .fd = fd, .events = POLLIN, .revents = 0 };
  return poll(&pfd, 1, 10) > 0 && (pfd.revents & POLLIN);
}

void Tui::poll_mouse_wheel() {
  ncinput ni{};
  if (notcurses_get_nblock(nc_, &ni) != 0) {
    return; // no pending input
  }
  if (ni.id == static_cast<uint32_t>(Key::SCROLL_UP)) {
    input_.set_scroll_offset(input_.get_scroll_offset() + 3);
    redraw_chat();
    notcurses_render(nc_);
  } else if (ni.id == static_cast<uint32_t>(Key::SCROLL_DOWN)) {
    input_.set_scroll_offset(std::max(0, input_.get_scroll_offset() - 3));
    redraw_chat();
    notcurses_render(nc_);
  }
  // Other events are consumed and discarded
}

bool Tui::is_escape() {
  ncinput ni{};
  notcurses_get_nblock(nc_, &ni);
  if (ni.id == NCKEY_ESC) {
    set_thinking(false);
    append_line(ICON_ERR + "Generation cancelled by user (Escape)");
    redraw_all();
    return true;
  }
  if (ni.id == NCKEY_RESIZE) {
    resize();
    redraw_all();
  }
  if (ni.id == static_cast<uint32_t>(Key::SCROLL_UP)) {
    input_.set_scroll_offset(input_.get_scroll_offset() + 3);
    redraw_all();
  }
  if (ni.id == static_cast<uint32_t>(Key::SCROLL_DOWN)) {
    input_.set_scroll_offset(std::max(0, input_.get_scroll_offset() - 3));
    redraw_all();
  }
  return false;
}

void Tui::setup_model(const std::string &model_name, const ModelMemoryInfo &mem, bool thinking) {
  update_usage(0.0f, mem);
  current_model_ = model_name;
  append_line(ICON_SYS + "Model ready: " + current_model_);
  append_line(ICON_SYS + "" + mem.advice);
  append_line(ICON_SYS + "Thinking mode: " + (thinking ? "enabled" : "disabled"));
  redraw_all();
}

void Tui::enable_mouse(bool enable) {
  if (enable) {
    notcurses_mice_enable(nc_, NCMICE_BUTTON_EVENT);
  } else {
    notcurses_mice_disable(nc_);
  }
}

void Tui::show_tool(const std::string &tool) {
  append_line(ICON_TOOL + "→ " + tool);
  redraw_all();
};

std::string Tui::save_chat(const std::string &file) const {
  // Check if file exists
  std::error_code ec;
  if (fs::exists(file, ec) && !ec) {
    return std::format("Cannot save, file exists");
  }

  // Filter lines to remove icons at the start
  std::vector<std::string> filtered;
  filtered.reserve(chat_lines_.size());

  for (const std::string &line : chat_lines_) {
    if (line.empty() == false &&
        line.rfind(ICON_SYS,   0) != 0 &&
        line.rfind("[logo_",   0) != 0) {
      const auto text = utils::trim(line);
      if (!utils::is_blank(text)) {
        filtered.push_back(text);
      }
    }
  }

  // Save to file
  std::ofstream ofs(file);
  if (!ofs) {
    return std::format("Failed to save chat to {}", file);
  }

  for (const std::string &line : filtered) {
    ofs << line << "\n";
  }

  ofs.close();
  return std::format("Transcript saved to {}", file);
}

std::string Tui::save_session(const std::string &file) const {
  auto lines = get_chat();
  if (lines.empty()) {
    return "Nothing to save";
  }
  std::string content = format_session_md(lines);
  std::ofstream ofs(file);
  if (!ofs) {
    return std::format("Failed to save session to {}", file);
  }
  ofs << content;
  ofs.close();
  return std::format("Session saved to {}", file);
}

//
// Returns the raw chat lines
//
std::vector<std::string> Tui::get_chat() const {
  std::vector<std::string> result;
  result.reserve(chat_lines_.size());

  for (const std::string &line : chat_lines_) {
    if (line.empty() == false &&
        line.rfind(ICON_SYS,   0) != 0 &&
        line.rfind("[logo_",   0) != 0) {
      if (!utils::is_blank(line)) {
        result.push_back(line);
      }
    }
  }

  return result;
}
