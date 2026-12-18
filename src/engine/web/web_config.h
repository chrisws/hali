// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// web_config.h - Web endpoint engine configuration
//
// Holds the connection parameters for a remote OpenAPI-style
// inference endpoint (e.g. OpenAI-compatible /v1/chat/completions).

#ifndef WEB_CONFIG_H
#define WEB_CONFIG_H

#include <string>

struct WebConfig {
  // Base URL of the API server (e.g. "http://localhost:8080/v1")
  std::string base_url;
  // API key (may be empty for local servers)
  std::string api_key;
  // Model identifier to send in requests
  std::string model_name;
  // Request timeout in seconds
  int timeout_secs = 120;
  // Path to the chat completions endpoint (relative to base_url)
  std::string endpoint_path = "/chat/completions";
  // Path to the models listing endpoint (relative to base_url)
  std::string models_path = "/models";
  // Build the full URL for the chat completions endpoint.
  std::string completions_url() const {
    return base_url + endpoint_path;
  }
  // Build the full URL for the models endpoint.
  std::string models_url() const {
    return base_url + models_path;
  }
  // Validate that required fields are set.
  // Returns true if valid; `err` receives a message on failure.
  bool validate(std::string &err) const {
    if (base_url.empty()) {
      err = "base_url is empty";
      return false;
    }
    if (model_name.empty()) {
      err = "model_name is empty";
      return false;
    }
    return true;
  }
};

// Load a web endpoint config from a JSON file.
// Expected JSON fields: base_url, api_key, model_name, timeout_secs,
//                       endpoint_path, models_path
// Returns true on success; `err` receives a message on failure.
bool web_config_load(const std::string &json_path,
                     WebConfig &out,
                     std::string &err);

// Load a web endpoint config from environment variables.
//   HALI_WEB_BASE_URL  - base URL (required)
//   HALI_WEB_API_KEY   - API key (optional)
//   HALI_WEB_MODEL     - model name (required)
//   HALI_WEB_TIMEOUT   - timeout in seconds (optional, default 120)
// Returns true on success; `err` receives a message on failure.
bool web_config_from_env(WebConfig &out, std::string &err);

#endif // WEB_CONFIG_H
