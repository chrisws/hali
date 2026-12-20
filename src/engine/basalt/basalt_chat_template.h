// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_chat_template.h - Chat template layer for Basalt engine
//
// Converts messages into model-specific prompt format. Supports per-model
// dialects (qwen, glm4, etc.) with role markers, tool calls, and thinking tags.
#ifndef BASALT_CHAT_TEMPLATE_H
#define BASALT_CHAT_TEMPLATE_H

#include <string>
#include <vector>
#include <memory>

namespace hali {

// Message role
enum class ChatRole {
  SYSTEM,
  USER,
  ASSISTANT,
  TOOL
};

// Single message in a conversation
struct ChatMessage {
  ChatRole role;
  std::string content;
  std::string name;           // for tool messages
  std::string tool_call_id;   // for tool results
  
  ChatMessage(ChatRole r, const std::string &c) 
    : role(r), content(c) {}
};

// Tool call from assistant
struct ToolCall {
  std::string id;
  std::string name;
  std::string arguments;  // JSON string
};

// Model dialect type
enum class ChatDialect {
  QWEN,      // Qwen models (qwen2, qwen3, qwen4)
  GLM4,      // GLM-4 models
  CASED,     // Default cased format
  JOYAI      // JoyAI (DeepSeek 4.1)
};

//
// BasaltChatTemplate renders messages into model-specific prompt format.
// Each dialect has its own role markers, tool call format, and thinking tags.
//
class BasaltChatTemplate {
public:
  BasaltChatTemplate();
  explicit BasaltChatTemplate(ChatDialect dialect);
  ~BasaltChatTemplate();

  // Set the dialect
  void set_dialect(ChatDialect dialect);
  ChatDialect dialect() const { return dialect_; }

  // Render a conversation to a prompt string
  std::string render(const std::vector<ChatMessage> &messages,
                     bool add_generation_prompt = true);

  // Render with tool definitions
  std::string render(const std::vector<ChatMessage> &messages,
                     const std::vector<std::string> &tools,
                     bool add_generation_prompt = true);

  // Parse tool calls from assistant output
  std::vector<ToolCall> parse_tool_calls(const std::string &text);

  // Check if dialect supports tool calls
  bool supports_tool_calls() const;

  // Check if dialect supports parallel tool calls
  bool supports_parallel_tool_calls() const;

  // Check if dialect supports reasoning/thinking
  bool supports_reasoning() const;

  // Get thinking close tag for this dialect
  std::string thinking_close() const;

  // Get stop texts for this dialect
  std::vector<std::string> stop_texts() const;

  // Get role marker string for a role in the current dialect
  std::string role_marker(ChatRole role) const;

private:
  ChatDialect dialect_;
  
  // Dialect-specific rendering
  std::string render_qwen(const std::vector<ChatMessage> &messages,
                          const std::vector<std::string> &tools,
                          bool add_generation_prompt);
  std::string render_glm4(const std::vector<ChatMessage> &messages,
                          const std::vector<std::string> &tools,
                          bool add_generation_prompt);
  std::string render_cased(const std::vector<ChatMessage> &messages,
                           const std::vector<std::string> &tools,
                           bool add_generation_prompt);
  std::string render_joyai(const std::vector<ChatMessage> &messages,
                           const std::vector<std::string> &tools,
                           bool add_generation_prompt);
};

}  // namespace hali

#endif  // BASALT_CHAT_TEMPLATE_H