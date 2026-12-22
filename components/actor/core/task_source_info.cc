// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/actor/core/task_source_info.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"

namespace actor {

TaskSourceInfo::TaskSourceInfo(Client type,
                               std::optional<Conversation> conversation)
    : type(type), conversation(std::move(conversation)) {
  CHECK(!this->conversation || !this->conversation->id.empty());
}

TaskSourceInfo::~TaskSourceInfo() = default;

TaskSourceInfo::TaskSourceInfo(const TaskSourceInfo&) = default;

TaskSourceInfo& TaskSourceInfo::operator=(const TaskSourceInfo&) = default;

TaskSourceInfo::TaskSourceInfo(TaskSourceInfo&&) = default;

TaskSourceInfo& TaskSourceInfo::operator=(TaskSourceInfo&&) = default;

std::optional<std::string_view> GetConversationId(
    const TaskSourceInfo& source_info) {
  if (!source_info.conversation.has_value() ||
      source_info.conversation->id.empty()) {
    return std::nullopt;
  }
  return source_info.conversation->id;
}

}  // namespace actor
