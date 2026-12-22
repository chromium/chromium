// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACTOR_CORE_TASK_SOURCE_INFO_H_
#define COMPONENTS_ACTOR_CORE_TASK_SOURCE_INFO_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/compiler_specific.h"

namespace actor {

// Identifies the source of an ActorTask: the client type that created the task
// and, when started from a conversation, the conversation that initiated it.
struct TaskSourceInfo {
  // These values will be persisted so can be added to but existing values must
  // not be renumbered.
  enum class Client {
    kUnknown = 0,
    // Used by internal tests.
    kTest = 1,
    // Tasks created by the experimental_actor extension API.
    kExperimentalActor = 2,
    // Tasks created by Glic.
    kGlic = 3,
    // Tasks created by Contextual Tasks.
    kContextualTasks = 4,
    // Tasks created by TTC.
    kTtc = 5,
    // Tasks created via the browser actuator transport layer.
    kBrowserActuator = 6,
  };

  // A conversation that started a task.
  // TODO(crbug.com/587917726): Code that changes behavior based on this
  // should read options from the task's ActorFlowDelegate instead.
  struct Conversation {
    // Who hosts the conversation.
    enum class Provider {
      kGemini,
    };

    bool operator==(const Conversation&) const = default;

    Provider provider;
    // Identifies the conversation to `provider`.
    std::string id;
  };

  explicit TaskSourceInfo(
      Client type,
      std::optional<Conversation> conversation = std::nullopt);
  ~TaskSourceInfo();
  TaskSourceInfo(const TaskSourceInfo&);
  TaskSourceInfo& operator=(const TaskSourceInfo&);
  TaskSourceInfo(TaskSourceInfo&&);
  TaskSourceInfo& operator=(TaskSourceInfo&&);

  Client type;
  // The conversation that started the task, if any.
  std::optional<Conversation> conversation;

  // Equality could mean different things depending on whether callers want to
  // compare clients or conversations. Callers should compare subobjects
  // directly to make intent explicit.
  bool operator==(const TaskSourceInfo& other) const = delete;
  bool operator!=(const TaskSourceInfo& other) const = delete;
};

// Returns the conversation ID if `source_info` has a non-empty conversation, or
// std::nullopt otherwise.
std::optional<std::string_view> GetConversationId(
    const TaskSourceInfo& source_info LIFETIME_BOUND);

}  // namespace actor

#endif  // COMPONENTS_ACTOR_CORE_TASK_SOURCE_INFO_H_
