// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_task_entry.h"

#import <algorithm>
#import <utility>
#import <variant>

#import "base/check.h"
#import "base/check_op.h"
#import "base/notreached.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_task.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_updates_observer.h"
#import "ios/web/public/web_state.h"
#import "third_party/abseil-cpp/absl/functional/overload.h"

namespace actor {

ActorTaskEntry::PendingCreation::PendingCreation(ActorTaskOptions options,
                                                 CreateTaskCallback on_created)
    : options(std::move(options)), on_created(std::move(on_created)) {}

ActorTaskEntry::PendingCreation::PendingCreation(PendingCreation&&) noexcept =
    default;

ActorTaskEntry::PendingCreation& ActorTaskEntry::PendingCreation::operator=(
    PendingCreation&&) noexcept = default;

ActorTaskEntry::PendingCreation::~PendingCreation() = default;

ActorTaskEntry::ActorTaskEntry(ActorTaskOptions options,
                               CreateTaskCallback on_created)
    : state_(State::kCreating),
      pending_creation_(std::in_place,
                        std::move(options),
                        std::move(on_created)) {}

ActorTaskEntry::ActorTaskEntry(std::unique_ptr<ActorTask> task)
    : state_(State::kActive), task_(std::move(task)) {
  CHECK(task_);
}

ActorTaskEntry::ActorTaskEntry(ActorTaskEntry&&) noexcept = default;

ActorTaskEntry& ActorTaskEntry::operator=(ActorTaskEntry&&) = default;

ActorTaskEntry::~ActorTaskEntry() = default;

ActorTaskOptions ActorTaskEntry::TakeCreateOptions() {
  CHECK_EQ(state_, State::kCreating);
  CHECK(pending_creation_->options.has_value());
  ActorTaskOptions options = std::move(*pending_creation_->options);
  pending_creation_->options.reset();
  return options;
}

CreateTaskCallback ActorTaskEntry::TakeCreateCallback() {
  CHECK_EQ(state_, State::kCreating);
  return std::move(pending_creation_->on_created);
}

size_t ActorTaskEntry::Activate(std::unique_ptr<ActorTask> task) {
  CHECK_EQ(state_, State::kCreating);
  CHECK(task);
  task_ = std::move(task);
  state_ = State::kActive;
  PendingCreation pending = std::move(*pending_creation_);
  pending_creation_.reset();
  if (pending.navigation_confirmation_callback) {
    task_->SetNavigationConfirmationCallback(
        std::move(pending.navigation_confirmation_callback));
  }
  if (pending.intervention_delegate) {
    task_->SetInterventionDelegate(pending.intervention_delegate);
  }
  for (id<ActorTaskUpdatesObserver> observer : pending.observers) {
    if (observer) {
      task_->AddObserver(observer);
    }
  }
  return pending_commands_.size();
}

void ActorTaskEntry::SetInterventionDelegate(
    id<ActorTaskInterventionDelegate> delegate) {
  switch (state_) {
    case State::kCreating:
      pending_creation_->intervention_delegate = delegate;
      return;
    case State::kActive:
      task_->SetInterventionDelegate(delegate);
      return;
    case State::kStopping:
      // Allow clearing while stopping so teardown detaches; ignore new ones.
      if (!delegate) {
        CHECK(task_);
        task_->SetInterventionDelegate(nil);
      }
      return;
  }
  NOTREACHED();
}

void ActorTaskEntry::SetNavigationConfirmationCallback(
    NavigationConfirmationCallback callback) {
  switch (state_) {
    case State::kCreating:
      pending_creation_->navigation_confirmation_callback = std::move(callback);
      return;
    case State::kActive:
      task_->SetNavigationConfirmationCallback(std::move(callback));
      return;
    case State::kStopping:
      // Allow clearing while stopping so teardown detaches; ignore new ones.
      if (!callback) {
        CHECK(task_);
        task_->SetNavigationConfirmationCallback({});
      }
      return;
  }
  NOTREACHED();
}

bool ActorTaskEntry::AddObserver(id<ActorTaskUpdatesObserver> observer) {
  CHECK(observer);
  switch (state_) {
    case State::kCreating:
      std::erase_if(pending_creation_->observers,
                    [](id<ActorTaskUpdatesObserver> entry) { return !entry; });
      for (id<ActorTaskUpdatesObserver> entry : pending_creation_->observers) {
        if (entry == observer) {
          return true;
        }
      }
      pending_creation_->observers.push_back(observer);
      return true;
    case State::kActive:
      task_->AddObserver(observer);
      return true;
    case State::kStopping:
      return false;
  }
  NOTREACHED();
}

void ActorTaskEntry::RemoveObserver(id<ActorTaskUpdatesObserver> observer) {
  if (!observer) {
    return;
  }
  switch (state_) {
    case State::kCreating:
      std::erase_if(pending_creation_->observers,
                    [observer](id<ActorTaskUpdatesObserver> entry) {
                      return !entry || entry == observer;
                    });
      return;
    case State::kActive:
    case State::kStopping:
      CHECK(task_);
      task_->RemoveObserver(observer);
      return;
  }
  NOTREACHED();
}

void ActorTaskEntry::AddPendingControlledWebState(web::WebState* web_state) {
  CHECK(!is_stopping());
  CHECK(web_state);
  const web::WebStateID web_state_id = web_state->GetUniqueIdentifier();
  CHECK(web_state_id.valid());
  pending_controlled_web_states_.push_back(web_state_id);
  if (state_ == State::kCreating) {
    pending_creation_->web_states.push_back(web_state->GetWeakPtr());
  }
}

bool ActorTaskEntry::AllInitialWebStatesDestroyed() const {
  CHECK_EQ(state_, State::kCreating);
  if (pending_creation_->web_states.empty()) {
    return false;
  }

  return std::ranges::none_of(
      pending_creation_->web_states,
      [](const base::WeakPtr<web::WebState>& web_state) {
        return static_cast<bool>(web_state);
      });
}

void ActorTaskEntry::RemovePendingControlledWebState(
    web::WebStateID web_state_id) {
  auto it = std::ranges::find(pending_controlled_web_states_, web_state_id);
  CHECK(it != pending_controlled_web_states_.end());
  pending_controlled_web_states_.erase(it);
}

bool ActorTaskEntry::ControlsOrWillControlWebState(
    web::WebState* web_state) const {
  CHECK(web_state);
  switch (state_) {
    case State::kCreating:
      return std::ranges::contains(pending_controlled_web_states_,
                                   web_state->GetUniqueIdentifier());
    case State::kActive:
      return task_->IsControllingWebState(web_state) ||
             std::ranges::contains(pending_controlled_web_states_,
                                   web_state->GetUniqueIdentifier());
    case State::kStopping:
      return false;
  }
  NOTREACHED();
}

bool ActorTaskEntry::EnqueueActive(base::OnceClosure command) {
  if (state_ == State::kStopping) {
    return false;
  }
  pending_commands_.push_back(std::move(command));
  return state_ == State::kActive;
}

bool ActorTaskEntry::EnqueueReply(ReplyCommand command) {
  if (state_ == State::kStopping) {
    cancelled_replies_.push_back(std::move(command));
    return false;
  }
  pending_commands_.push_back(std::move(command));
  return state_ == State::kActive;
}

void ActorTaskEntry::RunNextCommand() {
  if (state_ != State::kActive) {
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
  if (state_ == State::kStopping) {
    return false;
  }
  state_ = State::kStopping;
  pending_creation_.reset();
  pending_controlled_web_states_.clear();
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
  CHECK(is_stopping());
  return std::exchange(cancelled_replies_, {});
}

}  // namespace actor
