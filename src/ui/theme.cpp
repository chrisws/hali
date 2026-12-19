// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include "theme.h"

#include <cctype>
#include <cstdlib>

namespace theme {

//
// Theme-aware "thinking" phrases.  The audio theme selects the phrase set so
// the status text matches the sound theme (e.g. stargate → "zatting…").
// Key terms are repeated in the arrays so they appear more often.
//
static const char *const HALI_PHRASES[] = {
  "thinking…", "pondering…", "mulling…", "chewing on that…", "ruminating…",
  "contemplating…", "deliberating…", "waxing philosophical…",
  "stroking my digital beard…", "consulting my inner monologue…", "vibing…",
  "simulating intelligence…", "warming up the neurons…", "aligning the tokens…",
  "dreaming in vectors…", "brewing thoughts…", "tapping into the latent space…",
  "meditating on embeddings…", "spinning up synapses…", "cooking up a response…",
};

static const char *const R2D2_PHRASES[] = {
  "beeping…", "beeping…", "whistling…", "boop-booping…", "chirping…",
  "beep-beep…", "trilling…", "processing in binary…", "whistling…",
  "thinking…", "pondering…",
};

static const char *const STARTREK_PHRASES[] = {
  "consulting the main computer…", "running diagnostic…", "engaging…",
  "scanning…", "shields up…", "warp core nominal…", "computer: analysing…",
  "calculating warp trajectory…", "sensors online…", "thinking…", "pondering…",
};

static const char *const STARGATE_PHRASES[] = {
  "zatting…", "dialling…", "chevron seven encoded…", "chevron seven locked…",
  "wormhole established…", "gate closing…", "address is correct…",
  "we are clear…", "transporting…",
  "things will not calm down. they will, in fact, calm up…",
  "i guess i'm supposed to say something... profound. nothing comes to mind…",
};

Theme theme_from_string(const std::string &name) {
  std::string lower;
  for (char c : name) {
    lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  if (lower == "r2d2") {
    return Theme::R2D2;
  }
  if (lower == "startrek") {
    return Theme::Startrek;
  }
  if (lower == "stargate") {
    return Theme::Stargate;
  }
  return Theme::Hali;
}

const char *theme_name(Theme t) {
  switch (t) {
    case Theme::R2D2:
      return "r2d2";
    case Theme::Startrek:
      return "startrek";
    case Theme::Stargate:
      return "stargate";
    case Theme::Hali:
      break;
  }
  return "hali";
}

std::string thinking_phrase(Theme t) {
  const char *const *items = HALI_PHRASES;
  int count = static_cast<int>(sizeof(HALI_PHRASES) / sizeof(char *));
  switch (t) {
    case Theme::R2D2:
      items = R2D2_PHRASES;
      count = static_cast<int>(sizeof(R2D2_PHRASES) / sizeof(char *));
      break;
    case Theme::Startrek:
      items = STARTREK_PHRASES;
      count = static_cast<int>(sizeof(STARTREK_PHRASES) / sizeof(char *));
      break;
    case Theme::Stargate:
      items = STARGATE_PHRASES;
      count = static_cast<int>(sizeof(STARGATE_PHRASES) / sizeof(char *));
      break;
    case Theme::Hali:
      break;
  }
  return items[std::rand() % count];
}

PhraseRotator::PhraseRotator(Theme t, std::chrono::seconds interval)
    : theme_(t)
    , interval_(interval)
    , phrase_(thinking_phrase(t))
    , next_change_(Clock::now() + interval) {
}

void PhraseRotator::set_theme(Theme t, Clock::time_point now) {
  theme_ = t;
  phrase_ = thinking_phrase(t);
  next_change_ = now + interval_;
}

const std::string &PhraseRotator::update(Clock::time_point now) {
  if (now >= next_change_) {
    phrase_ = thinking_phrase(theme_);
    next_change_ = now + interval_;
  }
  return phrase_;
}

} // namespace theme
