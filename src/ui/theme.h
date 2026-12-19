// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#ifndef THEME_H
#define THEME_H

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

} // namespace theme

#endif