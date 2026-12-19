// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
#include <cassert>
#include <cstdio>
#include <string>
#include "web_http.h"

// Verify "data: {...}" yields the payload with one leading space removed.
static void test_sse_data_with_space() {
  std::string payload = "untouched";
  webhttp::SseEvent ev = webhttp::parse_sse_line("data: {\"a\":1}", payload);
  assert(ev == webhttp::SseEvent::Data);
  assert(payload == "{\"a\":1}");
  printf("  PASS: test_sse_data_with_space\n");
}

// Verify "data:{...}" (no space) is accepted per the SSE spec.
static void test_sse_data_without_space() {
  std::string payload;
  webhttp::SseEvent ev = webhttp::parse_sse_line("data:{\"a\":1}", payload);
  assert(ev == webhttp::SseEvent::Data);
  assert(payload == "{\"a\":1}");
  printf("  PASS: test_sse_data_without_space\n");
}

// Verify only a single leading space is stripped, not all of them.
static void test_sse_data_only_one_space_stripped() {
  std::string payload;
  webhttp::SseEvent ev = webhttp::parse_sse_line("data:  two", payload);
  assert(ev == webhttp::SseEvent::Data);
  assert(payload == " two");
  printf("  PASS: test_sse_data_only_one_space_stripped\n");
}

// Verify the "[DONE]" sentinel ends the stream and leaves payload empty.
static void test_sse_done_sentinel() {
  std::string payload = "stale";
  webhttp::SseEvent ev = webhttp::parse_sse_line("data: [DONE]", payload);
  assert(ev == webhttp::SseEvent::Done);
  assert(payload.empty());
  printf("  PASS: test_sse_done_sentinel\n");
}

// Verify an empty data field yields Data with an empty payload.
static void test_sse_empty_data_payload() {
  std::string payload = "stale";
  webhttp::SseEvent ev = webhttp::parse_sse_line("data:", payload);
  assert(ev == webhttp::SseEvent::Data);
  assert(payload.empty());
  printf("  PASS: test_sse_empty_data_payload\n");
}

// Verify a blank line is ignored (SSE event separator).
static void test_sse_blank_line_ignored() {
  std::string payload = "stale";
  webhttp::SseEvent ev = webhttp::parse_sse_line("", payload);
  assert(ev == webhttp::SseEvent::Ignore);
  assert(payload.empty());
  printf("  PASS: test_sse_blank_line_ignored\n");
}

// Verify a comment line (leading colon) is ignored.
static void test_sse_comment_ignored() {
  std::string payload = "stale";
  webhttp::SseEvent ev = webhttp::parse_sse_line(": keep-alive", payload);
  assert(ev == webhttp::SseEvent::Ignore);
  assert(payload.empty());
  printf("  PASS: test_sse_comment_ignored\n");
}

// Verify non-data fields (event:, id:, retry:) are ignored.
static void test_sse_other_fields_ignored() {
  std::string payload = "stale";
  assert(webhttp::parse_sse_line("event: message", payload) ==
         webhttp::SseEvent::Ignore);
  assert(webhttp::parse_sse_line("id: 42", payload) == webhttp::SseEvent::Ignore);
  assert(webhttp::parse_sse_line("retry: 1000", payload) ==
         webhttp::SseEvent::Ignore);
  assert(payload.empty());
  printf("  PASS: test_sse_other_fields_ignored\n");
}

// Verify a payload containing spaces and JSON is preserved verbatim.
static void test_sse_payload_preserved_verbatim() {
  const std::string json = "{\"choices\":[{\"delta\":{\"content\":\"hi there\"}}]}";
  std::string payload;
  webhttp::SseEvent ev = webhttp::parse_sse_line("data: " + json, payload);
  assert(ev == webhttp::SseEvent::Data);
  assert(payload == json);
  printf("  PASS: test_sse_payload_preserved_verbatim\n");
}

void run_web_http_tests() {
  printf("web_http tests:\n");
  test_sse_data_with_space();
  test_sse_data_without_space();
  test_sse_data_only_one_space_stripped();
  test_sse_done_sentinel();
  test_sse_empty_data_payload();
  test_sse_blank_line_ignored();
  test_sse_comment_ignored();
  test_sse_other_fields_ignored();
  test_sse_payload_preserved_verbatim();
  printf("web_http: all tests passed\n\n");
}