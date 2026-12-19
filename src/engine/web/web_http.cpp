// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include "web_http.h"
#include <cstring>
#include <sstream>

namespace webhttp {
// ---------------------------------------------------------------------------
// SSE line parsing (pure, testable)
// ---------------------------------------------------------------------------
SseEvent parse_sse_line(const std::string &line, std::string &payload) {
  payload.clear();
  if (line.empty()) {
    return SseEvent::Ignore;
  }
  // A leading colon marks an SSE comment (": keep-alive", ": heartbeat").
  if (line[0] == ':') {
    return SseEvent::Ignore;
  }
  const std::string prefix = "data:";
  if (line.compare(0, prefix.size(), prefix) != 0) {
    // event:, id:, retry:, or any other field - not a data payload.
    return SseEvent::Ignore;
  }
  std::string value = line.substr(prefix.size());
  // The SSE spec removes a single leading space after the colon.
  if (!value.empty() && value[0] == ' ') {
    value.erase(0, 1);
  }
  if (value == "[DONE]") {
    return SseEvent::Done;
  }
  payload = value;
  return SseEvent::Data;
}

// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------
namespace {
struct StreamCtx {
  StreamCb on_line;
  std::string buffer;
  bool aborted = false;
};

size_t write_callback(char *data, size_t size, size_t nmemb, void *userp) {
  StreamCtx *ctx = static_cast<StreamCtx *>(userp);
  size_t total = size * nmemb;
  ctx->buffer.append(data, total);
  // Process complete lines from the buffer.
  while (true) {
    size_t nl = ctx->buffer.find('\n');
    if (nl == std::string::npos) {
      break;
    }
    std::string line = ctx->buffer.substr(0, nl);
    ctx->buffer.erase(0, nl + 1);
    // Strip trailing \r
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    std::string payload;
    switch (parse_sse_line(line, payload)) {
      case SseEvent::Done:
        ctx->aborted = true;
        return total;
      case SseEvent::Data:
        if (!ctx->on_line(payload)) {
          ctx->aborted = true;
          return total;
        }
        break;
      case SseEvent::Ignore:
        break;
    }
  }
  return total;
}

size_t write_body_callback(char *data, size_t size, size_t nmemb, void *userp) {
  std::string *body = static_cast<std::string *>(userp);
  body->append(data, size * nmemb);
  return size * nmemb;
}

CURL *make_curl(int timeout_secs) {
  CURL *curl = curl_easy_init();
  if (!curl) {
    return nullptr;
  }
  curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeout_secs));
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  return curl;
}

void set_headers(CURL *curl, const std::vector<std::string> &headers) {
  struct curl_slist *header_list = nullptr;
  for (const auto &h : headers) {
    header_list = curl_slist_append(header_list, h.c_str());
  }
  if (header_list) {
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, header_list);
    curl_easy_cleanup(header_list);
  }
}
} // anonymous namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
void init() {
  curl_global_init(CURL_GLOBAL_DEFAULT);
}

void close() {
  curl_global_cleanup();
}

HttpResponse post(const std::string &url,
                  const std::string &body,
                  const std::vector<std::string> &headers,
                  int timeout_secs) {
  HttpResponse resp;
  CURL *curl = make_curl(timeout_secs);
  if (!curl) {
    resp.error = "curl_easy_init failed";
    return resp;
  }
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_POST, 1L);
  curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
  curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_body_callback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
  set_headers(curl, headers);
  CURLcode res = curl_easy_perform(curl);
  if (res != CURLE_OK) {
    resp.error = curl_easy_strerror(res);
  } else {
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.status_code);
  }
  curl_easy_cleanup(curl);
  return resp;
}

int post_stream(const std::string &url,
                const std::string &body,
                const std::vector<std::string> &headers,
                int timeout_secs,
                StreamCb on_line) {
  CURL *curl = make_curl(timeout_secs);
  if (!curl) {
    return 0;
  }
  StreamCtx ctx;
  ctx.on_line = on_line;
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_POST, 1L);
  curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
  curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
  set_headers(curl, headers);
  CURLcode res = curl_easy_perform(curl);
  long status = 0;
  if (res != CURLE_OK) {
    // Transport error - return 0
    status = 0;
  } else {
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
  }
  curl_easy_cleanup(curl);
  return static_cast<int>(status);
}

HttpResponse get(const std::string &url,
                 const std::vector<std::string> &headers,
                 int timeout_secs) {
  HttpResponse resp;
  CURL *curl = make_curl(timeout_secs);
  if (!curl) {
    resp.error = "curl_easy_init failed";
    return resp;
  }
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_body_callback);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
  set_headers(curl, headers);
  CURLcode res = curl_easy_perform(curl);
  if (res != CURLE_OK) {
    resp.error = curl_easy_strerror(res);
  } else {
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.status_code);
  }
  curl_easy_cleanup(curl);
  return resp;
}
} // namespace webhttp
