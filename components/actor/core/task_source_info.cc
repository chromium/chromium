// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/actor/core/task_source_info.h"

#include <optional>
#include <string>
#include <utility>

#include "base/check.h"

namespace actor {

TaskSourceInfo::TaskSourceInfo(Client type) : type(type) {}

TaskSourceInfo::TaskSourceInfo(Client type, Conversation conversation)
    : TaskSourceInfo(type, std::nullopt, std::move(conversation)) {}

TaskSourceInfo::TaskSourceInfo(Client type, std::optional<SourceDefinedId> id)
    : type(type), id(std::move(id)) {}

TaskSourceInfo::TaskSourceInfo(Client type,
                               std::optional<SourceDefinedId> id,
                               std::optional<Conversation> conversation)
    : type(type), id(std::move(id)), conversation(std::move(conversation)) {
  CHECK(!this->conversation || !this->conversation->id.empty());
}

TaskSourceInfo::~TaskSourceInfo() = default;

TaskSourceInfo::TaskSourceInfo(const TaskSourceInfo&) = default;

TaskSourceInfo& TaskSourceInfo::operator=(const TaskSourceInfo&) = default;

TaskSourceInfo::TaskSourceInfo(TaskSourceInfo&&) = default;

TaskSourceInfo& TaskSourceInfo::operator=(TaskSourceInfo&&) = default;

}  // namespace actor
