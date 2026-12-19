// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#ifndef THEME_H
#define THEME_H

#include <chrono>
#include <string>

namespace theme {

/** @brief Audio/phrase themes. Mirrors the audio theme names. */
enum class Theme {
  Hali,      // default
  R2D2,
  Startrek,
  Stargate,
};

/** @brief Parse a theme name (case-insensitive); unknown → Hali. */
Theme theme_from_string(const std::string &name);

/** @brief Theme name for display / config persistence. */
const char *theme_name(Theme t);

/**
 * @brief Pick a random thinking-status phrase for the given theme.
 * Key terms are weighted so they appear more often.
 */
std::string thinking_phrase(Theme t);

/** @brief Default cadence for rotating the thinking phrase. */
inline constexpr std::chrono::seconds kPhraseInterval{30};

/**
 * @brief Rotates the thinking phrase on a fixed wall-clock cadence.
 *
 * The clock is supplied by the caller so the cadence can be unit tested
 * without sleeping.
 */
class PhraseRotator {
  public:
  using Clock = std::chrono::steady_clock;

  explicit PhraseRotator(Theme t = Theme::Hali,
                         std::chrono::seconds interval = kPhraseInterval);

  /** @brief Switch theme, picking a fresh phrase and restarting the timer. */
  void set_theme(Theme t, Clock::time_point now = Clock::now());

  /** @brief Rotate once the interval has elapsed; returns the current phrase. */
  const std::string &update(Clock::time_point now = Clock::now());

  /** @brief The phrase currently on display. */
  const std::string &text() const { return phrase_; }

  /** @brief The theme whose phrase set is in use. */
  Theme theme() const { return theme_; }

  /** @brief Elapsed time between phrase changes. */
  std::chrono::seconds interval() const { return interval_; }

  private:
  Theme theme_;
  std::chrono::seconds interval_;
  std::string phrase_;
  Clock::time_point next_change_;
};

} // namespace theme

#endif