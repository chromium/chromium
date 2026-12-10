// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_task_entry.h"

#import <utility>
#import <variant>

#import "base/check.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task.h"
#import "third_party/abseil-cpp/absl/functional/overload.h"

namespace actor {

ActorTaskEntry::ActorTaskEntry(std::unique_ptr<ActorTask> task)
    : task_(std::move(task)) {
  CHECK(task_);
}

ActorTaskEntry::ActorTaskEntry(ActorTaskEntry&&) noexcept = default;

ActorTaskEntry& ActorTaskEntry::operator=(ActorTaskEntry&&) = default;

ActorTaskEntry::~ActorTaskEntry() = default;

bool ActorTaskEntry::EnqueueActive(base::OnceClosure command) {
  if (stopping_) {
    return false;
  }
  pending_commands_.push_back(std::move(command));
  return true;
}

bool ActorTaskEntry::EnqueueReply(ReplyCommand command) {
  if (stopping_) {
    cancelled_replies_.push_back(std::move(command));
    return false;
  }
  pending_commands_.push_back(std::move(command));
  return true;
}

void ActorTaskEntry::RunNextCommand() {
  if (stopping_) {
    // Tasks posted before the stop find an empty queue.
    return;
  }
  CHECK(!pending_commands_.empty());
  QueuedCommand command = std::move(pending_commands_.front());
  pending_commands_.pop_front();
  std::visit(
      absl::Overload{[](base::OnceClosure&& active_command) {
                       std::move(active_command).Run();
                     },
                     [](ReplyCommand&& reply_command) {
                       std::move(reply_command).Run(CommandStatus::kActive);
                     }},
      std::move(command));
}

bool ActorTaskEntry::MarkStopping() {
  if (stopping_) {
    return false;
  }
  stopping_ = true;
  while (!pending_commands_.empty()) {
    QueuedCommand command = std::move(pending_commands_.front());
    pending_commands_.pop_front();
    if (auto* reply_command = std::get_if<ReplyCommand>(&command)) {
      cancelled_replies_.push_back(std::move(*reply_command));
    }
  }
  return true;
}

base::circular_deque<ActorTaskEntry::ReplyCommand>
ActorTaskEntry::TakeCancelledReplies() {
  CHECK(stopping_);
  return std::exchange(cancelled_replies_, {});
}

}  // namespace actor
