// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <cassert>
#include <chrono>
#include <set>
#include <string>

#include "theme.h"

using Clock = theme::PhraseRotator::Clock;

// The default cadence keeps the status text readable.
static void test_default_interval() {
  assert(theme::kPhraseInterval == std::chrono::seconds{30});
  theme::PhraseRotator rotator;
  assert(rotator.interval() == std::chrono::seconds{30});
  assert(!rotator.text().empty());
}

// The phrase must stay put until the interval has elapsed.
static void test_holds_until_interval_elapses() {
  const auto start = Clock::now();
  theme::PhraseRotator rotator(theme::Theme::Hali, std::chrono::seconds{30});
  const std::string first = rotator.text();

  // Well inside the first window nothing changes.
  assert(rotator.update(start) == first);
  assert(rotator.update(start + std::chrono::seconds{29}) == first);

  // Past the window the phrase rotates and the timer restarts.
  const std::string rotated = rotator.update(start + std::chrono::seconds{60});
  assert(!rotated.empty());
  assert(rotator.update(start + std::chrono::seconds{60}) == rotated);
}

// A custom interval is honoured exactly.
static void test_custom_interval() {
  const auto start = Clock::now();
  theme::PhraseRotator rotator(theme::Theme::R2D2, std::chrono::seconds{5});
  const std::string first = rotator.text();

  assert(rotator.update(start) == first);
  const std::string rotated = rotator.update(start + std::chrono::seconds{10});
  assert(!rotated.empty());
  assert(rotator.update(start + std::chrono::seconds{10}) == rotated);
}

// Rotating across many intervals yields more than one phrase.
static void test_rotation_produces_variety() {
  const auto start = Clock::now();
  theme::PhraseRotator rotator(theme::Theme::Hali, std::chrono::seconds{30});
  std::set<std::string> seen;
  for (int i = 1; i <= 200; ++i) {
    seen.insert(rotator.update(start + std::chrono::seconds{i * 30}));
  }
  assert(seen.size() > 1);
}

// Switching theme restarts the timer and swaps the phrase set.
static void test_set_theme_restarts_timer() {
  const auto start = Clock::now();
  theme::PhraseRotator rotator(theme::Theme::Hali, std::chrono::seconds{30});
  rotator.set_theme(theme::Theme::Stargate, start);

  assert(rotator.theme() == theme::Theme::Stargate);
  const std::string phrase = rotator.text();
  assert(!phrase.empty());
  assert(rotator.update(start) == phrase);
  assert(!rotator.update(start + std::chrono::seconds{60}).empty());
}

// Every theme has a usable phrase set.
static void test_every_theme_has_phrases() {
  const theme::Theme themes[] = { theme::Theme::Hali, theme::Theme::R2D2,
                                  theme::Theme::Startrek, theme::Theme::Stargate };
  for (theme::Theme t : themes) {
    assert(!theme::thinking_phrase(t).empty());
    assert(theme::theme_name(t) != nullptr);
  }
}

void theme_test() {
  test_default_interval();
  test_holds_until_interval_elapses();
  test_custom_interval();
  test_rotation_produces_variety();
  test_set_theme_restarts_timer();
  test_every_theme_has_phrases();
}