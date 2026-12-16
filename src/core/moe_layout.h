// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// Single source of truth for "which GGUF tensors are MoE expert weights".
//
// The tuner (src/core/model_tune.cpp) sizes the expert cache from these
// tensors, and the engine (src/engine/llama/llama_sb.cpp) places them in a
// CPU buffer so llama.cpp can cache them on the device. Both must agree, or
// the tuner counts tensors that never enter the cache. The pattern matches
// LLM_FFN_EXPS_REGEX in llama.cpp and scripts/moe-cache-tune.py.
//
// This header deliberately has no engine dependency so the engine layer can
// include it without inverting the DI boundary.
#ifndef MOE_LAYOUT_H
#define MOE_LAYOUT_H
#include <string>
namespace moe_layout {
//
// Regex matching ".ffn_up_exps", ".ffn_down_exps", ".ffn_gate_exps" and
// ".ffn_gate_up_exps", plus their channel-merged ("ch") variants.
//
constexpr const char * kExpsRegex =
    "\\.ffn_(up|down|gate|gate_up)_(ch|)exps";
//
// True when a tensor name is an expert weight tensor.
//
bool is_expert(const std::string &name);
} // namespace moe_layout
#endif