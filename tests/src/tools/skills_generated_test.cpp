// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
#include <stdexcept>
#include <string>
#include "skills_generated.h"
// The /skill picker renders "name — summary", so every baked skill must carry
// a real one-line blurb rather than an empty or placeholder value.
void skills_generated_test() {
  if (SKILL_COUNT <= 0) {
    throw std::runtime_error("no skills were generated");
  }
  for (int i = 0; i < SKILL_COUNT; i++) {
    const std::string name = SKILLS[i].name;
    const std::string summary = SKILLS[i].summary;
    if (name.empty()) {
      throw std::runtime_error("skill entry " + std::to_string(i) + " has no name");
    }
    if (summary.empty()) {
      throw std::runtime_error("skill '" + name + "' has an empty summary");
    }
    if (summary == "skill_summary") {
      throw std::runtime_error("skill '" + name + "' has a placeholder summary");
    }
    if (summary.find('\n') != std::string::npos) {
      throw std::runtime_error("skill '" + name + "' summary is not one line");
    }
    if (summary.size() > 55) {
      throw std::runtime_error("skill '" + name + "' summary exceeds 55 chars");
    }
    if (SKILLS[i].text == nullptr || std::string(SKILLS[i].text).empty()) {
      throw std::runtime_error("skill '" + name + "' has no body text");
    }
  }
  if (skill_lookup("planning") == nullptr) {
    throw std::runtime_error("skill_lookup failed for a known skill");
  }
  if (skill_display_names().size() != static_cast<size_t>(SKILL_COUNT)) {
    throw std::runtime_error("skill_display_names count mismatch");
  }
}