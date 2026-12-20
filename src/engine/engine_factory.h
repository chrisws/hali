// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#ifndef ENGINE_FACTORY_H
#define ENGINE_FACTORY_H
#include <memory>
#include "engine.h"
#include "web/web_config.h"
#include "basalt/basalt_config.h"
// Create the default local llama.cpp engine.
std::unique_ptr<Engine> create_engine();
// Create a remote OpenAI-compatible HTTP engine pre-loaded with `config`.
// The engine is already configured, so load_model() needs neither a config
// path nor environment variables.
std::unique_ptr<Engine> create_web_engine(const WebConfig &config);
// Create a Basalt connector engine pre-loaded with `config`.
// The engine is already configured, so load_model() uses the config values.
std::unique_ptr<Engine> create_basalt_engine(const BasaltConfig &config);
#endif // ENGINE_FACTORY_H