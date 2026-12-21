// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include "engine_factory.h"
#include "llama/llama_sb.h"
#include "web/web_engine.h"
#include "basalt/basalt_engine.h"

std::unique_ptr<Engine> create_engine() {
  return std::make_unique<Llama>();
}

std::unique_ptr<Engine> create_web_engine(const WebConfig &config) {
  auto engine = std::make_unique<WebEngine>();
  engine->set_config(config);
  return engine;
}

std::unique_ptr<Engine> create_basalt_engine(const BasaltConfig &config) {
  auto engine = std::make_unique<BasaltEngine>();
  engine->set_config(config);
  return engine;
}
