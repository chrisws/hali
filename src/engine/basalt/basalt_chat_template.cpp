// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//
// basalt_chat_template.cpp - Chat template layer implementation
#include "basalt_chat_template.h"
#include <sstream>
#include <algorithm>

namespace hali {

// ---------------------------------------------------------------------------
// Qwen dialect constants
// ---------------------------------------------------------------------------
static const char *QWEN_IM_END = "\n";
static const char *QWEN_REASONING_CLOSE = "\n\n";

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------
BasaltChatTemplate::BasaltChatTemplate() : dialect_(ChatDialect::CASED) {}

BasaltChatTemplate::BasaltChatTemplate(ChatDialect dialect) : dialect_(dialect) {}

BasaltChatTemplate::~BasaltChatTemplate() = default;

// ---------------------------------------------------------------------------
// Dialect management
// ---------------------------------------------------------------------------
void BasaltChatTemplate::set_dialect(ChatDialect dialect) {
  dialect_ = dialect;
}

// ---------------------------------------------------------------------------
// Role markers per dialect
// ---------------------------------------------------------------------------
std::string BasaltChatTemplate::role_marker(ChatRole role) const {
  switch (dialect_) {
    case ChatDialect::QWEN:
      switch (role) {
        case ChatRole::SYSTEM: return "<|im_start|>system";
        case ChatRole::USER: return "<|im_start|>user";
        case ChatRole::ASSISTANT: return "<|im_start|>assistant";
        case ChatRole::TOOL: return "<|im_start|>tool";
      }
      break;

    case ChatDialect::GLM4:
      switch (role) {
        case ChatRole::SYSTEM: return "<|system|>";
        case ChatRole::USER: return "<|user|>";
        case ChatRole::ASSISTANT: return "<|assistant|>";
        case ChatRole::TOOL: return "<|tool|>";
      }
      break;

    case ChatDialect::JOYAI:
      switch (role) {
        case ChatRole::SYSTEM: return "<|system|>";
        case ChatRole::USER: return "<|user|>";
        case ChatRole::ASSISTANT: return "<|assistant|>";
        case ChatRole::TOOL: return "<|tool|>";
      }
      break;

    case ChatDialect::CASED:
    default:
      switch (role) {
        case ChatRole::SYSTEM: return "System:";
        case ChatRole::USER: return "User:";
        case ChatRole::ASSISTANT: return "Assistant:";
        case ChatRole::TOOL: return "Tool:";
      }
      break;
  }
  return "";
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------
std::string BasaltChatTemplate::render(const std::vector<ChatMessage> &messages,
                                        bool add_generation_prompt) {
  std::vector<std::string> empty_tools;
  return render(messages, empty_tools, add_generation_prompt);
}

std::string BasaltChatTemplate::render(const std::vector<ChatMessage> &messages,
                                        const std::vector<std::string> &tools,
                                        bool add_generation_prompt) {
  switch (dialect_) {
    case ChatDialect::QWEN:
      return render_qwen(messages, tools, add_generation_prompt);
    case ChatDialect::GLM4:
      return render_glm4(messages, tools, add_generation_prompt);
    case ChatDialect::JOYAI:
      return render_joyai(messages, tools, add_generation_prompt);
    case ChatDialect::CASED:
    default:
      return render_cased(messages, tools, add_generation_prompt);
  }
  return "";
}

// ---------------------------------------------------------------------------
// Qwen dialect rendering
// ---------------------------------------------------------------------------
std::string BasaltChatTemplate::render_qwen(const std::vector<ChatMessage> &messages,
                                             const std::vector<std::string> &tools,
                                             bool add_generation_prompt) {
  std::ostringstream oss;

  if (!tools.empty()) {
    oss << role_marker(ChatRole::SYSTEM) << "\n";
    oss << "You have access to the following tools:\n";
    for (const auto &tool : tools) {
      oss << tool << "\n";
    }
    oss << "<|im_end|>" << QWEN_IM_END;
  }

  for (const auto &msg : messages) {
    oss << role_marker(msg.role) << "\n" << msg.content << "<|im_end|>" << QWEN_IM_END;
  }

  if (add_generation_prompt) {
    oss << role_marker(ChatRole::ASSISTANT) << "\n";
  }

  return oss.str();
}

// ---------------------------------------------------------------------------
// GLM4 dialect rendering
// ---------------------------------------------------------------------------
std::string BasaltChatTemplate::render_glm4(const std::vector<ChatMessage> &messages,
                                             const std::vector<std::string> &tools,
                                             bool add_generation_prompt) {
  std::ostringstream oss;

  if (!tools.empty()) {
    oss << role_marker(ChatRole::SYSTEM) << "\n";
    oss << "You have access to the following tools:\n";
    for (const auto &tool : tools) {
      oss << tool << "\n";
    }
    oss << "\n";
  }

  for (const auto &msg : messages) {
    oss << role_marker(msg.role) << "\n" << msg.content << "\n";
  }

  if (add_generation_prompt) {
    oss << role_marker(ChatRole::ASSISTANT) << "\n";
  }

  return oss.str();
}

// ---------------------------------------------------------------------------
// CASED dialect rendering (default)
// ---------------------------------------------------------------------------
std::string BasaltChatTemplate::render_cased(const std::vector<ChatMessage> &messages,
                                              const std::vector<std::string> &tools,
                                              bool add_generation_prompt) {
  std::ostringstream oss;

  if (!tools.empty()) {
    oss << role_marker(ChatRole::SYSTEM) << "\n";
    oss << "You have access to the following tools:\n";
    for (const auto &tool : tools) {
      oss << tool << "\n";
    }
    oss << "\n";
  }

  for (const auto &msg : messages) {
    oss << role_marker(msg.role) << "\n" << msg.content << "\n\n";
  }

  if (add_generation_prompt) {
    oss << role_marker(ChatRole::ASSISTANT) << "\n";
  }

  return oss.str();
}

// ---------------------------------------------------------------------------
// JoyAI dialect rendering
// ---------------------------------------------------------------------------
std::string BasaltChatTemplate::render_joyai(const std::vector<ChatMessage> &messages,
                                              const std::vector<std::string> &tools,
                                              bool add_generation_prompt) {
  std::ostringstream oss;

  if (!tools.empty()) {
    oss << role_marker(ChatRole::SYSTEM) << "\n";
    oss << "You have access to the following tools:\n";
    for (const auto &tool : tools) {
      oss << tool << "\n";
    }
    oss << "\n";
  }

  for (const auto &msg : messages) {
    oss << role_marker(msg.role) << "\n" << msg.content << "\n";
  }

  if (add_generation_prompt) {
    oss << role_marker(ChatRole::ASSISTANT) << "\n";
  }

  return oss.str();
}

// ---------------------------------------------------------------------------
// Tool call parsing
// ---------------------------------------------------------------------------
std::vector<ToolCall> BasaltChatTemplate::parse_tool_calls(const std::string &text) {
  std::vector<ToolCall> calls;
  (void)text;
  return calls;
}

// ---------------------------------------------------------------------------
// Capability checks
// ---------------------------------------------------------------------------
bool BasaltChatTemplate::supports_tool_calls() const {
  return dialect_ != ChatDialect::CASED;
}

bool BasaltChatTemplate::supports_parallel_tool_calls() const {
  return dialect_ == ChatDialect::QWEN;
}

bool BasaltChatTemplate::supports_reasoning() const {
  return dialect_ == ChatDialect::QWEN;
}

std::string BasaltChatTemplate::thinking_close() const {
  if (dialect_ == ChatDialect::QWEN) {
    return QWEN_REASONING_CLOSE;
  }
  return "";
}

std::vector<std::string> BasaltChatTemplate::stop_texts() const {
  switch (dialect_) {
    case ChatDialect::QWEN:
      return {"<|im_end|>", "<|think|>", "</think>"};
    case ChatDialect::GLM4:
      return {"<|user|>", "<|system|>"};
    case ChatDialect::JOYAI:
      return {"<|user|>", "<|system|>"};
    default:
      return {};
  }
}

}  // namespace hali
