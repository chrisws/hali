// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#ifndef PATCH_H
#define PATCH_H
#include <cstddef>
#include <string>
#include <utility>
// the presence of these in file.cpp breaks agent patching there
constexpr std::string PATCH_BEGIN    = "<<<<<<<";
constexpr std::string PATCH_BOUNDARY = "=======";
constexpr std::string PATCH_END      = ">>>>>>>";
//
// True when position i begins a line in text.
//
// Structural markers must sit at column 0. Matching them at every character
// position let banner rules inside a patch body be read as separators, which
// silently truncated the OLD and NEW blocks.
//
bool markerAtLineStart(const std::string &text, size_t i);
//
// True when the boundary marker at i occupies its whole line, trailing spaces
// allowed. A longer run of '=' is a banner, not a separator.
//
bool isBoundaryLine(const std::string &text, size_t i);
//
// True when text carries a conflict marker on a line of its own.
//
bool hasConflictMarker(const std::string &text);
//
// Extract the OLD and NEW blocks from a patch string.
// Defined in file.cpp; declared here so the parser can be unit tested.
//
std::pair<std::string, std::string> parsePatch(const std::string &patch_str);
#endif