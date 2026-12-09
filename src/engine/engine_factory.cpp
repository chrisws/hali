// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "engine_factory.h"
#include "llama/llama_sb.h"
#include "strata/strata_engine.h"
std::unique_ptr<Engine> create_engine(const std::string &strata_config_path) {
  if (!strata_config_path.empty()) {
    return std::make_unique<StrataEngine>();
  }
  return std::make_unique<Llama>();
}
