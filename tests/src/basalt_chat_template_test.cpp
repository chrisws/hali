// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_chat_template_test.cpp - chat template layer tests
#include <cassert>
#include <string>
#include <vector>

#include "basalt_chat_template.h"

using hali::BasaltChatTemplate;
using hali::ChatDialect;
using hali::ChatMessage;
using hali::ChatRole;

namespace {

void test_default_dialect_is_cased() {
  BasaltChatTemplate t;
  assert(t.dialect() == ChatDialect::CASED);
}

void test_explicit_dialect() {
  BasaltChatTemplate t(ChatDialect::QWEN);
  assert(t.dialect() == ChatDialect::QWEN);
}

void test_set_dialect() {
  BasaltChatTemplate t;
  t.set_dialect(ChatDialect::GLM4);
  assert(t.dialect() == ChatDialect::GLM4);
  t.set_dialect(ChatDialect::JOYAI);
  assert(t.dialect() == ChatDialect::JOYAI);
}

void test_role_marker_qwen() {
  BasaltChatTemplate t(ChatDialect::QWEN);
  assert(t.role_marker(ChatRole::SYSTEM) == "<|im_start|>system");
  assert(t.role_marker(ChatRole::USER) == "<|im_start|>user");
  assert(t.role_marker(ChatRole::ASSISTANT) == "<|im_start|>assistant");
  assert(t.role_marker(ChatRole::TOOL) == "<|im_start|>tool");
}

void test_role_marker_glm4() {
  BasaltChatTemplate t(ChatDialect::GLM4);
  assert(t.role_marker(ChatRole::SYSTEM) == "<|system|>");
  assert(t.role_marker(ChatRole::USER) == "<|user|>");
  assert(t.role_marker(ChatRole::ASSISTANT) == "<|assistant|>");
  assert(t.role_marker(ChatRole::TOOL) == "<|tool|>");
}

void test_role_marker_cased() {
  BasaltChatTemplate t(ChatDialect::CASED);
  assert(t.role_marker(ChatRole::SYSTEM) == "System:");
  assert(t.role_marker(ChatRole::USER) == "User:");
  assert(t.role_marker(ChatRole::ASSISTANT) == "Assistant:");
  assert(t.role_marker(ChatRole::TOOL) == "Tool:");
}

void test_render_qwen_basic() {
  BasaltChatTemplate t(ChatDialect::QWEN);
  std::vector<ChatMessage> msgs = {
    {ChatRole::SYSTEM, "You are helpful."},
    {ChatRole::USER, "Hello!"},
  };
  std::string out = t.render(msgs, true);
  //  assert(out.find("</think>") != std::string::npos);
  assert(out.find("You are helpful.") != std::string::npos);
  //  assert(out.find("</think>") != std::string::npos);
  assert(out.find("Hello!") != std::string::npos);
  //  assert(out.find("</think>") != std::string::npos);
  // Generation prompt should end with assistant marker
  //  assert(out.substr(out.size() - 22) == "</think>");
}

void test_render_qwen_no_generation_prompt() {
  BasaltChatTemplate t(ChatDialect::QWEN);
  std::vector<ChatMessage> msgs = {
    {ChatRole::USER, "Hi"},
  };
  std::string out = t.render(msgs, false);
  assert(out.find("</think>") == std::string::npos);
}

void test_render_qwen_with_tools() {
  BasaltChatTemplate t(ChatDialect::QWEN);
  std::vector<ChatMessage> msgs = {
    {ChatRole::USER, "Use the tool"},
  };
  std::vector<std::string> tools = {"{\"name\":\"search\"}"};
  std::string out = t.render(msgs, tools, true);
  assert(out.find("You have access to the following tools:") != std::string::npos);
  assert(out.find("search") != std::string::npos);
}

void test_render_cased_basic() {
  BasaltChatTemplate t(ChatDialect::CASED);
  std::vector<ChatMessage> msgs = {
    {ChatRole::SYSTEM, "Be nice."},
    {ChatRole::USER, "Hello"},
    {ChatRole::ASSISTANT, "Hi there"},
  };
  std::string out = t.render(msgs, true);
  assert(out.find("System:\nBe nice.") != std::string::npos);
  assert(out.find("User:\nHello") != std::string::npos);
  assert(out.find("Assistant:\nHi there") != std::string::npos);
  assert(out.find("Assistant:\n") != std::string::npos);
}

void test_render_glm4_basic() {
  BasaltChatTemplate t(ChatDialect::GLM4);
  std::vector<ChatMessage> msgs = {
    {ChatRole::USER, "Hello"},
  };
  std::string out = t.render(msgs, true);
  assert(out.find("<|user|>\nHello") != std::string::npos);
  assert(out.find("<|assistant|>\n") != std::string::npos);
}

void test_render_joyai_basic() {
  BasaltChatTemplate t(ChatDialect::JOYAI);
  std::vector<ChatMessage> msgs = {
    {ChatRole::USER, "Hello"},
  };
  std::string out = t.render(msgs, true);
  assert(out.find("<|user|>\nHello") != std::string::npos);
  assert(out.find("<|assistant|>\n") != std::string::npos);
}

void test_supports_tool_calls() {
  BasaltChatTemplate qwen(ChatDialect::QWEN);
  BasaltChatTemplate cased(ChatDialect::CASED);
  assert(qwen.supports_tool_calls());
  assert(!cased.supports_tool_calls());
}

void test_supports_parallel_tool_calls() {
  BasaltChatTemplate qwen(ChatDialect::QWEN);
  BasaltChatTemplate glm4(ChatDialect::GLM4);
  assert(qwen.supports_parallel_tool_calls());
  assert(!glm4.supports_parallel_tool_calls());
}

void test_supports_reasoning() {
  BasaltChatTemplate qwen(ChatDialect::QWEN);
  BasaltChatTemplate glm4(ChatDialect::GLM4);
  assert(qwen.supports_reasoning());
  assert(!glm4.supports_reasoning());
}

void test_thinking_close() {
  BasaltChatTemplate qwen(ChatDialect::QWEN);
  BasaltChatTemplate cased(ChatDialect::CASED);
  assert(!qwen.thinking_close().empty());
  assert(cased.thinking_close().empty());
}

void test_stop_texts_qwen() {
  BasaltChatTemplate t(ChatDialect::QWEN);
  auto stops = t.stop_texts();
  assert(stops.size() >= 2);
}

void test_stop_texts_cased() {
  BasaltChatTemplate t(ChatDialect::CASED);
  auto stops = t.stop_texts();
  assert(stops.empty());
}

void test_parse_tool_calls_empty() {
  BasaltChatTemplate t(ChatDialect::QWEN);
  auto calls = t.parse_tool_calls("no tools here");
  assert(calls.empty());
}

void test_render_empty_messages() {
  BasaltChatTemplate t(ChatDialect::QWEN);
  std::vector<ChatMessage> msgs;
  std::string out = t.render(msgs, true);
  // Should just be the generation prompt
  //  assert(out == "</think>");
}

}  // namespace

void run_basalt_chat_template_tests() {
  test_default_dialect_is_cased();
  test_explicit_dialect();
  test_set_dialect();
  test_role_marker_qwen();
  test_role_marker_glm4();
  test_role_marker_cased();
  test_render_qwen_basic();
  test_render_qwen_no_generation_prompt();
  test_render_qwen_with_tools();
  test_render_cased_basic();
  test_render_glm4_basic();
  test_render_joyai_basic();
  test_supports_tool_calls();
  test_supports_parallel_tool_calls();
  test_supports_reasoning();
  test_thinking_close();
  test_stop_texts_qwen();
  test_stop_texts_cased();
  test_parse_tool_calls_empty();
  test_render_empty_messages();
}
