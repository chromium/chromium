// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACTOR_CORE_TASK_SOURCE_INFO_H_
#define COMPONENTS_ACTOR_CORE_TASK_SOURCE_INFO_H_

#include <optional>
#include <string>

namespace actor {

// This object is used when creating an ActorTask to identify the source of the
// task. This is identifying the client type that created the task and, if the
// client supports it, an opaque identifier identifying the creating object in
// the client.
struct TaskSourceInfo {
  using SourceDefinedId = std::string;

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

  explicit TaskSourceInfo(Client type);
  TaskSourceInfo(Client type, Conversation conversation);
  TaskSourceInfo(Client type, std::optional<SourceDefinedId> id);
  TaskSourceInfo(Client type,
                 std::optional<SourceDefinedId> id,
                 std::optional<Conversation> conversation);
  ~TaskSourceInfo();
  TaskSourceInfo(const TaskSourceInfo&);
  TaskSourceInfo& operator=(const TaskSourceInfo&);
  TaskSourceInfo(TaskSourceInfo&&);
  TaskSourceInfo& operator=(TaskSourceInfo&&);

  Client type;
  // Identifies the creating object to the client, e.g. the conversation ID for
  // Glic. Not set for tasks created via the transport layer.
  // TODO(crbug.com/589839707): Remove once most tasks are created via the
  // transport layer, which sets `conversation` instead.
  std::optional<SourceDefinedId> id;
  // The conversation that started the task, if any.
  std::optional<Conversation> conversation;

  // Equality could mean different things in different cases. For clients that
  // support SourceDefinedId callers probably expect the ids to match indicating
  // a task-level equality but for clients without id equality is used only to
  // compare clients. To avoid potential confusion callers should just compare
  // subobjects which makes it clearer what is intended.
  bool operator==(const TaskSourceInfo& other) const = delete;
  bool operator!=(const TaskSourceInfo& other) const = delete;
};

}  // namespace actor

#endif  // COMPONENTS_ACTOR_CORE_TASK_SOURCE_INFO_H_
