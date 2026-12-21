// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// web_http.h - streaming HTTP helper for the web endpoint engine
//
// Wraps libcurl to perform POST requests with streaming response
// handling. Used by WebEngine to communicate with remote inference
// endpoints (OpenAI-compatible /v1/chat/completions).

#ifndef WEB_HTTP_H
#define WEB_HTTP_H
#include <curl/curl.h>
#include <functional>
#include <string>
#include <vector>

namespace webhttp {
// Callback invoked for each SSE data line received during streaming.
// The line content is the JSON payload (without "data: " prefix).
// Return false to abort the stream.
using StreamCb = std::function<bool(const std::string &line)>;
// Classification of a single Server-Sent Events line.
enum class SseEvent {
  Ignore,  // blank, comment (":..."), or a field we do not act on (event:, id:, retry:)
  Data,    // a data payload; `payload` receives the text after the "data:" field
  Done     // the "[DONE]" sentinel that ends the stream
};

// Parse one SSE line (already stripped of its trailing \r and \n).
// Per the SSE spec the space after "data:" is optional, so both
// "data: {...}" and "data:{...}" are accepted; a single leading space is
// removed from the value. Pure function - exposed for unit testing.
SseEvent parse_sse_line(const std::string &line, std::string &payload);
// Result of an HTTP request.
struct HttpResponse {
  int status_code = 0;
  std::string body;
  std::string error;
  bool success() const { return status_code >= 200 && status_code < 300; }
};

// Perform a non-streaming HTTP POST. Returns the full response body.
// `headers` is a list of "Key: Value" strings.
HttpResponse post(const std::string &url,
                  const std::string &body,
                  const std::vector<std::string> &headers,
                  int timeout_secs);
// Perform a streaming HTTP POST. Invokes `on_line` for each SSE data line.
// Returns the HTTP status code (0 on transport error).
int post_stream(const std::string &url,
               const std::string &body,
               const std::vector<std::string> &headers,
               int timeout_secs,
               StreamCb on_line);
// Perform a non-streaming HTTP GET.
HttpResponse get(const std::string &url,
                const std::vector<std::string> &headers,
                int timeout_secs);
// Initialize the global curl handle (call once at startup).
void init();
// Close the global curl handle.
void close();
} // namespace webhttp
#endif // WEB_HTTP_H
