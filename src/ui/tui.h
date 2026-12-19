// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#ifndef TUI_H
#define TUI_H

#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include <memory>

#include <notcurses/notcurses.h>
#include "engine.h"
#include "tui_context.h"
#include "input.h"
#include "theme.h"

// Theme enum for switching
enum class ThemeMode {
  DARK = 0,       // Material Design 3 dark
  LIGHT = 1,      // Modern light
  SOLARIZED = 2   // Solarized dark palette
};

//
// Color theme system ───────────────────────────────────────────────────
// Multiple palettes: Modern Dark, Solarized, Light, Navy
//
namespace Color {
  struct RGB {
    uint8_t r;
    uint8_t g;
    uint8_t b;
  };

  enum class ColorElement {
    INPUT_BORDER,
    INPUT_PROMPT,
    INPUT_TEXT,
    INPUT_CURSOR,
    INPUT_COMPLETION,
    CHAT_BACKGROUND,
    INPUT_BACKGROUND,
    HEADER_BACKGROUND,
    HEADER_TEXT,
    POPUP_BACKGROUND,
    POPUP_BORDER,
    POPUP_TEXT,
    COLOR_CHAT_LOGO_GRADIENT,
    COLOR_CHAT_USER,
    COLOR_CHAT_HALI,
    COLOR_CHAT_SYSTEM,
    COLOR_CHAT_TOOL,
    COLOR_CHAT_ERROR,
    COLOR_CHAT_THINKING,
    COLOR_CHAT_DEFAULT,
  };
}

// Color theme base class
class ColorTheme {
  public:
  virtual ~ColorTheme() = default;
  virtual Color::RGB get_color(Color::ColorElement element) const = 0;
  virtual Color::RGB get_popup_color() const = 0;
  virtual Color::RGB get_popup_background() const = 0;
  virtual Color::RGB get_popup_border() const = 0;
};

// Solarized Dark theme (legacy)
namespace Color {
  namespace Chat {
    constexpr RGB COLOR_CHAT_HALI = {180, 255, 180};
    constexpr RGB COLOR_CHAT_SYSTEM = {160,  82,  45};
    constexpr RGB COLOR_CHAT_TOOL = {255, 180,  80};
    constexpr RGB COLOR_CHAT_ERROR = {255,  80,  80};
    constexpr RGB COLOR_CHAT_THINKING = {140, 140, 200};
    constexpr RGB COLOR_CHAT_DEFAULT = {210, 210, 210};
  }

  namespace SolarizedTheme {
    constexpr RGB INPUT_BORDER              = {80, 120, 160};
    constexpr RGB INPUT_PROMPT              = {100, 210, 255};
    constexpr RGB INPUT_TEXT                = {230, 230, 230};
    constexpr RGB INPUT_CURSOR              = {180, 230, 255};
    constexpr RGB INPUT_COMPLETION          = {115, 115, 115};
    constexpr RGB CHAT_BACKGROUND           = {  0, 29, 38 };
    constexpr RGB INPUT_BACKGROUND          = {  6, 35, 45 };
    constexpr RGB HEADER_BACKGROUND         = {  0, 35, 45 };
    constexpr RGB HEADER_TEXT               = {147, 161, 161};
    constexpr RGB POPUP_BACKGROUND          = { 40, 65, 74 };
    constexpr RGB POPUP_BORDER              = {181, 137,   0};
    constexpr RGB POPUP_TEXT                = {253, 246, 227};

    struct Impl : ColorTheme {
      Color::RGB get_color(Color::ColorElement element) const override {
        switch (element) {
          case Color::ColorElement::INPUT_BORDER:
            return INPUT_BORDER;
          case Color::ColorElement::INPUT_TEXT:
            return INPUT_TEXT;
          case Color::ColorElement::INPUT_PROMPT:
            return INPUT_PROMPT;
          case Color::ColorElement::INPUT_CURSOR:
            return INPUT_CURSOR;
          case Color::ColorElement::INPUT_COMPLETION:
            return INPUT_COMPLETION;
          case Color::ColorElement::CHAT_BACKGROUND:
            return CHAT_BACKGROUND;
          case Color::ColorElement::INPUT_BACKGROUND:
            return INPUT_BACKGROUND;
          case Color::ColorElement::HEADER_BACKGROUND:
            return HEADER_BACKGROUND;
          case Color::ColorElement::HEADER_TEXT:
            return HEADER_TEXT;
          case Color::ColorElement::POPUP_BACKGROUND:
            return POPUP_BACKGROUND;
          case Color::ColorElement::POPUP_BORDER:
            return POPUP_BORDER;
          case Color::ColorElement::POPUP_TEXT:
            return POPUP_TEXT;
          case Color::ColorElement::COLOR_CHAT_LOGO_GRADIENT:
            return CHAT_BACKGROUND;
          case Color::ColorElement::COLOR_CHAT_USER:
            return INPUT_PROMPT;
          case Color::ColorElement::COLOR_CHAT_HALI:
            return Color::Chat::COLOR_CHAT_HALI;
          case Color::ColorElement::COLOR_CHAT_SYSTEM:
            return Color::Chat::COLOR_CHAT_SYSTEM;
          case Color::ColorElement::COLOR_CHAT_TOOL:
            return Color::Chat::COLOR_CHAT_TOOL;
          case Color::ColorElement::COLOR_CHAT_ERROR:
            return Color::Chat::COLOR_CHAT_ERROR;
          case Color::ColorElement::COLOR_CHAT_THINKING:
            return Color::Chat::COLOR_CHAT_THINKING;
          case Color::ColorElement::COLOR_CHAT_DEFAULT:
            return Color::Chat::COLOR_CHAT_DEFAULT;
          default:
            return INPUT_PROMPT;
        }
      }

      Color::RGB get_popup_color() const override { return POPUP_TEXT; }
      Color::RGB get_popup_background() const override { return POPUP_BACKGROUND; }
      Color::RGB get_popup_border() const override { return POPUP_BORDER; }
    };
  }

  // Modern Dark theme (Material Design 3 dark)
  namespace DarkTheme {
    constexpr RGB INPUT_BORDER              = {142, 142, 147};  // outline #8E8E93
    constexpr RGB INPUT_PROMPT              = {187, 134, 252};  // primary #BB86FC
    constexpr RGB INPUT_TEXT                = {230, 225, 229};  // on-surface #E6E1E5
    constexpr RGB INPUT_CURSOR              = {  3, 218, 198};  // secondary #03DAC6
    constexpr RGB INPUT_COMPLETION          = {115, 112, 114};  // dimmed on-surface
    constexpr RGB CHAT_BACKGROUND           = { 18,  18,  18};  // background #121212
    constexpr RGB INPUT_BACKGROUND          = { 30,  30,  30};  // surface #1E1E1E
    constexpr RGB HEADER_BACKGROUND         = { 41,  41,  41};  // surface-variant #292929
    constexpr RGB HEADER_TEXT               = {202, 196, 208};  // on-surface-variant #CAC4D0
    constexpr RGB POPUP_BACKGROUND          = { 41,  41,  41};  // surface-variant #292929
    constexpr RGB POPUP_BORDER              = {187, 134, 252};  // primary #BB86FC
    constexpr RGB POPUP_TEXT                = {230, 225, 229};  // on-surface #E6E1E5

    // Chat colors tuned for Material dark backgrounds
    constexpr RGB CHAT_USER                 = {255, 183,  77};  // tertiary amber
    constexpr RGB CHAT_HALI                 = {  3, 218, 198};  // secondary teal
    constexpr RGB CHAT_SYSTEM               = {255, 180, 171};  // error/warm
    constexpr RGB CHAT_TOOL                 = {255, 204, 128};  // amber
    constexpr RGB CHAT_ERROR                = {255, 180, 171};  // error #FFB4AB
    constexpr RGB CHAT_THINKING             = {187, 134, 252};  // primary purple
    constexpr RGB CHAT_DEFAULT              = {230, 225, 229};  // on-surface

    struct Impl : ColorTheme {
      Color::RGB get_color(Color::ColorElement element) const override {
        switch (element) {
          case Color::ColorElement::INPUT_BORDER:
            return INPUT_BORDER;
          case Color::ColorElement::INPUT_TEXT:
            return INPUT_TEXT;
          case Color::ColorElement::INPUT_PROMPT:
            return INPUT_PROMPT;
          case Color::ColorElement::INPUT_CURSOR:
            return INPUT_CURSOR;
          case Color::ColorElement::INPUT_COMPLETION:
            return INPUT_COMPLETION;
          case Color::ColorElement::CHAT_BACKGROUND:
            return CHAT_BACKGROUND;
          case Color::ColorElement::INPUT_BACKGROUND:
            return INPUT_BACKGROUND;
          case Color::ColorElement::HEADER_BACKGROUND:
            return HEADER_BACKGROUND;
          case Color::ColorElement::HEADER_TEXT:
            return HEADER_TEXT;
          case Color::ColorElement::POPUP_BACKGROUND:
            return POPUP_BACKGROUND;
          case Color::ColorElement::POPUP_BORDER:
            return POPUP_BORDER;
          case Color::ColorElement::POPUP_TEXT:
            return POPUP_TEXT;
          case Color::ColorElement::COLOR_CHAT_LOGO_GRADIENT:
            return CHAT_BACKGROUND;
          case Color::ColorElement::COLOR_CHAT_USER:
            return CHAT_USER;
          case Color::ColorElement::COLOR_CHAT_HALI:
            return CHAT_HALI;
          case Color::ColorElement::COLOR_CHAT_SYSTEM:
            return CHAT_SYSTEM;
          case Color::ColorElement::COLOR_CHAT_TOOL:
            return CHAT_TOOL;
          case Color::ColorElement::COLOR_CHAT_ERROR:
            return CHAT_ERROR;
          case Color::ColorElement::COLOR_CHAT_THINKING:
            return CHAT_THINKING;
          case Color::ColorElement::COLOR_CHAT_DEFAULT:
            return CHAT_DEFAULT;
          default:
            return INPUT_PROMPT;
        }
      }

      Color::RGB get_popup_color() const override { return POPUP_TEXT; }
      Color::RGB get_popup_background() const override { return POPUP_BACKGROUND; }
      Color::RGB get_popup_border() const override { return POPUP_BORDER; }
    };
  }

  // Modern Light theme (clean white, dark text, blue accent)
  namespace LightTheme {
    constexpr RGB INPUT_BORDER              = {180, 190, 205};
    constexpr RGB INPUT_PROMPT              = { 37,  99, 235};
    constexpr RGB INPUT_TEXT                = { 31,  41,  55};
    constexpr RGB INPUT_CURSOR              = { 37,  99, 235};
    constexpr RGB INPUT_COMPLETION          = {140, 148, 160};
    constexpr RGB CHAT_BACKGROUND           = {255, 255, 255};
    constexpr RGB INPUT_BACKGROUND          = {245, 247, 250};
    constexpr RGB HEADER_BACKGROUND         = {240, 242, 245};
    constexpr RGB HEADER_TEXT               = { 55,  65,  81};
    constexpr RGB POPUP_BACKGROUND          = {250, 251, 252};
    constexpr RGB POPUP_BORDER              = {180, 190, 205};
    constexpr RGB POPUP_TEXT                = { 31,  41,  55};

    // Chat colors tuned for light backgrounds
    constexpr RGB CHAT_HALI                 = { 22, 163,  74};
    constexpr RGB CHAT_SYSTEM               = {146,  64,  14};
    constexpr RGB CHAT_TOOL                 = {217, 119,   6};
    constexpr RGB CHAT_ERROR                = {220,  38,  38};
    constexpr RGB CHAT_THINKING             = {109,  40, 217};
    constexpr RGB CHAT_DEFAULT              = { 31,  41,  55};

    struct Impl : ColorTheme {
      Color::RGB get_color(Color::ColorElement element) const override {
        switch (element) {
          case Color::ColorElement::INPUT_BORDER:
            return INPUT_BORDER;
          case Color::ColorElement::INPUT_TEXT:
            return INPUT_TEXT;
          case Color::ColorElement::INPUT_PROMPT:
            return INPUT_PROMPT;
          case Color::ColorElement::INPUT_CURSOR:
            return INPUT_CURSOR;
          case Color::ColorElement::INPUT_COMPLETION:
            return INPUT_COMPLETION;
          case Color::ColorElement::CHAT_BACKGROUND:
            return CHAT_BACKGROUND;
          case Color::ColorElement::INPUT_BACKGROUND:
            return INPUT_BACKGROUND;
          case Color::ColorElement::HEADER_BACKGROUND:
            return HEADER_BACKGROUND;
          case Color::ColorElement::HEADER_TEXT:
            return HEADER_TEXT;
          case Color::ColorElement::POPUP_BACKGROUND:
            return POPUP_BACKGROUND;
          case Color::ColorElement::POPUP_BORDER:
            return POPUP_BORDER;
          case Color::ColorElement::POPUP_TEXT:
            return POPUP_TEXT;
          case Color::ColorElement::COLOR_CHAT_LOGO_GRADIENT:
            return CHAT_BACKGROUND;
          case Color::ColorElement::COLOR_CHAT_USER:
            return INPUT_PROMPT;
          case Color::ColorElement::COLOR_CHAT_HALI:
            return CHAT_HALI;
          case Color::ColorElement::COLOR_CHAT_SYSTEM:
            return CHAT_SYSTEM;
          case Color::ColorElement::COLOR_CHAT_TOOL:
            return CHAT_TOOL;
          case Color::ColorElement::COLOR_CHAT_ERROR:
            return CHAT_ERROR;
          case Color::ColorElement::COLOR_CHAT_THINKING:
            return CHAT_THINKING;
          case Color::ColorElement::COLOR_CHAT_DEFAULT:
            return CHAT_DEFAULT;
          default:
            return INPUT_PROMPT;
        }
      }

      Color::RGB get_popup_color() const override { return POPUP_TEXT; }
      Color::RGB get_popup_background() const override { return POPUP_BACKGROUND; }
      Color::RGB get_popup_border() const override { return POPUP_BORDER; }
    };
  }

  // Navy theme - the original Hali color scheme
  namespace NavyTheme {
    constexpr RGB INPUT_BORDER              = {80, 120, 160};
    constexpr RGB INPUT_PROMPT              = {100, 210, 255};
    constexpr RGB INPUT_TEXT                = {230, 230, 230};
    constexpr RGB INPUT_CURSOR              = {180, 230, 255};
    constexpr RGB INPUT_COMPLETION          = {115, 115, 115};
    constexpr RGB CHAT_BACKGROUND           = {18, 22, 30};
    constexpr RGB INPUT_BACKGROUND          = {22, 28, 38};
    constexpr RGB HEADER_BACKGROUND         = {30, 40, 55};
    constexpr RGB HEADER_TEXT               = {210, 210, 210};
    constexpr RGB POPUP_BACKGROUND          = {25, 30, 40};
    constexpr RGB POPUP_BORDER              = {80, 160, 200};
    constexpr RGB POPUP_TEXT                = {210, 210, 210};

    struct Impl : ColorTheme {
      Color::RGB get_color(Color::ColorElement element) const override {
        switch (element) {
          case Color::ColorElement::INPUT_BORDER:
            return INPUT_BORDER;
          case Color::ColorElement::INPUT_TEXT:
            return INPUT_TEXT;
          case Color::ColorElement::INPUT_PROMPT:
            return INPUT_PROMPT;
          case Color::ColorElement::INPUT_CURSOR:
            return INPUT_CURSOR;
          case Color::ColorElement::INPUT_COMPLETION:
            return INPUT_COMPLETION;
          case Color::ColorElement::CHAT_BACKGROUND:
            return CHAT_BACKGROUND;
          case Color::ColorElement::INPUT_BACKGROUND:
            return INPUT_BACKGROUND;
          case Color::ColorElement::HEADER_BACKGROUND:
            return HEADER_BACKGROUND;
          case Color::ColorElement::HEADER_TEXT:
            return HEADER_TEXT;
          case Color::ColorElement::POPUP_BACKGROUND:
            return POPUP_BACKGROUND;
          case Color::ColorElement::POPUP_BORDER:
            return POPUP_BORDER;
          case Color::ColorElement::POPUP_TEXT:
            return POPUP_TEXT;
          case Color::ColorElement::COLOR_CHAT_LOGO_GRADIENT:
            return CHAT_BACKGROUND;
          case Color::ColorElement::COLOR_CHAT_USER:
            return INPUT_PROMPT;
          case Color::ColorElement::COLOR_CHAT_HALI:
            return Color::Chat::COLOR_CHAT_HALI;
          case Color::ColorElement::COLOR_CHAT_SYSTEM:
            return Color::Chat::COLOR_CHAT_SYSTEM;
          case Color::ColorElement::COLOR_CHAT_TOOL:
            return Color::Chat::COLOR_CHAT_TOOL;
          case Color::ColorElement::COLOR_CHAT_ERROR:
            return Color::Chat::COLOR_CHAT_ERROR;
          case Color::ColorElement::COLOR_CHAT_THINKING:
            return Color::Chat::COLOR_CHAT_THINKING;
          case Color::ColorElement::COLOR_CHAT_DEFAULT:
            return Color::Chat::COLOR_CHAT_DEFAULT;
          default:
            return INPUT_PROMPT;
        }
      }

      Color::RGB get_popup_color() const override { return POPUP_TEXT; }
      Color::RGB get_popup_background() const override { return POPUP_BACKGROUND; }
      Color::RGB get_popup_border() const override { return POPUP_BORDER; }
    };
  }
}

//
// Notcurses TUI
//
class Tui final: TuiContext {
  public:
  Tui();
  virtual ~Tui() override;

  // ── lifecycle ─────────────────────────────────────────────────────
  void init();
  static void cleanup();
  void resize();
  bool is_escape();
  bool has_input() const;
  void poll_mouse_wheel();
  void setup_model(const std::string &model_name, const ModelMemoryInfo &mem, bool thinking);
  void tick_spinner();
  void set_thinking(bool on, theme::Theme t = theme::Theme::Hali);
  void update_usage(float tokens_sec, const ModelMemoryInfo &mem);
  void set_tokens_per_sec(float tokens_per_sec) { tokens_per_sec_ = tokens_per_sec; }
  void set_mode_str(const std::string &s) { mode_str_ = s; }
  void show_tool(const std::string &tool);
  int get_term_rows() const override { return term_rows_; }
  const std::vector<std::string> &chat_lines() const { return chat_lines_; }
  std::mutex &lines_mutex() { return lines_mutex_; }
  void set_chat_lines(const std::vector<std::string> &lines) {
    std::lock_guard lock(lines_mutex_);
    chat_lines_ = lines;
  }
  int get_term_cols() const { return term_cols_; }

  // ── draw ──────────────────────────────────────────────────────────
  void redraw_header() const;
  void redraw_chat() override;
  void redraw_input() const override;
  void redraw_all();

  // ── content helpers ───────────────────────────────────────────────
  void append_line(const std::string &line);
  void append_lines(const std::vector<std::string> &lines);
  void append_token(const std::string &token);

  // ── interaction ───────────────────────────────────────────────────
  bool confirm_dialog(const std::string &prompt);
  std::string readline() { return input_.readline(*this); }
  std::string save_chat(const std::string &file) const;
  std::string save_session(const std::string &file) const;
  std::vector<std::string> get_chat() const;

  // Modal popup overlay while a long operation runs.
  void show_modal_popup(const std::string &title, const std::string &message);
  void show_loading_modal_popup(const std::string &message) {
    show_modal_popup("⏳ Loading… ", message);
  }
  void dismiss_modal_popup();
  // ── report popup (multi-line, blocks until Enter/Esc) ─────────────
  // Centred floating plane sized to fit the report lines. Blocks until the
  // user presses Enter or Esc, then dismisses itself.
  void show_report_popup(const std::string &title,
                         const std::vector<std::string> &lines);

  // ── progress modal (0-100% bar, Escape to abort) ──────────────
  // Shows a modal with a progress bar. Returns immediately.
  void show_progress_modal(const std::string &title, int total);
  // Update the bar. Call from the worker loop.
  void update_progress(int current, int total, int chunks);
  // Dismiss the progress modal.
  void dismiss_progress_modal();
  // Non-blocking Escape check. Returns true if Escape was pressed.
  bool poll_escape();

  // ── folder picker popup ───────────────────────────────────────
  std::string file_picker(const std::string &start_dir,
                          const std::string &title_hint = "File");
  std::string rag_folder_picker(const std::string &start_dir) {
    return file_picker(start_dir, "RAG Folder");
  }

  // ── list picker popup ───────────────────────────────────────────
  // Shows a selectable list of items. Returns the selected index,
  // or -1 if the user cancelled (Esc).
  int list_picker(const std::vector<std::string> &items,
                  const std::string &title_hint = "Select",
                  int width = 60);

  // ── multiline text editor popup ─────────────────────────────────
  // Centered popup with a multiline text editing area.
  //   Ctrl+Enter  submit → returns the text
  //   Esc         cancel → returns empty string
  std::string text_editor(const std::string &title,
                          const std::string &initial_text = "");

  double get_tokens_per_sec() const { return tokens_per_sec_; }
  double get_kv_percent() const { return kv_percent_; }

  // TuiContext
  InputEvent get_event() const override { return InputEvent(nc_); }
  void render() override { notcurses_render(nc_); }
  void enable_mouse(bool enable) override;

  // ── history ────────────────────────────────────────────────────────
  void history_load(const std::string &path) { input_.load(path); }
  void history_save(const std::string &path) const { input_.save(path); }

  // ── search ────────────────────────────────────────────────────────
  void start_search(const std::string &term);
  void find_next();
  void find_previous();
  void clear_search();
  bool is_searching() const { return search_active_; }
  std::string get_search_term() const { return search_term_; }
  int get_match_index() const { return match_index_; }
  int get_total_matches() const { return total_matches_; }

  // ── theme management ───────────────────────────────────────────────
  void toggle_theme() override;

  // ── stats screen ───────────────────────────────────────────────────
  void toggle_stats() override;
  void set_stats_callback(std::function<void()> cb) { stats_callback_ = std::move(cb); }
  bool stats_visible() const { return stats_visible_; }
  notcurses *nc_handle() const { return nc_; }
  ncplane *std_plane() const { return stdpl_; }
  ncplane *modal_plane() const { return modal_plane_; }
  const ColorTheme *active_theme() const { return theme_.get(); }

  private:
  // ── notcurses handles ──────────────────────────────────────────────
  notcurses *nc_;
  ncplane *stdpl_;
  ncplane *header_;
  ncplane *chatpl_;
  ncplane *inputpl_;
  ncplane *modal_plane_;

  // ── theme management ───────────────────────────────────────────────
  void set_theme(ThemeMode mode);
  void set_plane_base(ncplane *pl, Color::ColorElement elem) const;
  void set_plane_fg(ncplane *pl, Color::ColorElement elem) const;
  void set_plane_bg(ncplane *pl, Color::ColorElement elem) const;
  uint64_t chat_ch(const Color::ColorElement elem) const;
  uint64_t chat_ch(uint32_t r, uint32_t g, uint32_t b) const;
  uint64_t inp_ch(uint32_t r, uint32_t g, uint32_t b) const;
  void setup_backgrounds() const;

  // ── popup helper ──────────────────────────────────────────────────
  void draw_popup_box(ncplane *pl, int height, int width) const;

  // ── utils ─────────────────────────────────────────────────────────
  uint64_t get_line_color(const std::string &line) const;

  // ── status bar values ─────────────────────────────────────────────
  std::string current_model_;
  std::string mode_str_;
  float tokens_per_sec_;
  int kv_used_;
  int kv_total_;
  float kv_percent_;
  size_t vram_used_;
  size_t vram_total_;

  // ── dimensions ────────────────────────────────────────────────────
  int term_rows_;
  int term_cols_;

  // ── chat buffer ───────────────────────────────────────────────────
  std::vector<std::string> chat_lines_;
  std::mutex lines_mutex_;

  // ── streaming accumulator ─────────────────────────────────────────
  std::string token_acc_;

  // ── thinking spinner ──────────────────────────────────────────────
  bool thinking_;
  int spinner_frame_;
  std::string thinking_phrase_;
  theme::Theme thinking_theme_ = theme::Theme::Hali;

  // ── input ─────────────────────────────────────────────────────────
  Input input_;

  // ── search ────────────────────────────────────────────────────────
  bool search_active_ = false;
  std::string search_term_;
  int match_index_ = 0;
  int total_matches_ = 0;
  std::vector<std::pair<int, int>> match_positions_;

  // ── progress modal state ─────────────────────────────────────────
  int progress_total_ = 0;
  int progress_current_ = 0;
  int progress_chunks_ = 0;

  // ── theme ─────────────────────────────────────────────────────────
  ThemeMode current_theme_;
  std::unique_ptr<ColorTheme> theme_;

  // ── stats screen ──────────────────────────────────────────────────
  bool stats_visible_ = false;
  std::function<void()> stats_callback_;
};


#endif