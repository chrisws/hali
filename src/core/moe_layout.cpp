// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
#include "core/moe_layout.h"
#include <regex>
namespace moe_layout {
namespace {
// Compiled once at first use. std::regex matching is const and thread-safe.
const std::regex kExps(kExpsRegex, std::regex::ECMAScript);
} // namespace
bool is_expert(const std::string &name) {
  return std::regex_search(name, kExps);
}
} // namespace moe_layout