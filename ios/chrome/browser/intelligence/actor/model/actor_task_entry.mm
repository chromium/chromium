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
    : options(std::move(options)), on_created(std::move(on_created)) {
  if (web::WebState* web_state = this->options->initial_web_state.get()) {
    initial_web_state = web_state->GetWeakPtr();
    this->options->initial_web_state = nullptr;
  }
}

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

std::optional<base::WeakPtr<web::WebState>>
ActorTaskEntry::TakeInitialWebState() {
  CHECK_EQ(state_, State::kCreating);
  return std::exchange(pending_creation_->initial_web_state, std::nullopt);
}

CreateTaskCallback ActorTaskEntry::TakeCreateCallback() {
  CHECK_EQ(state_, State::kCreating);
  return std::move(pending_creation_->on_created);
}

size_t ActorTaskEntry::Activate(std::unique_ptr<ActorTask> task,
                                web::WebState* initial_web_state) {
  CHECK_EQ(state_, State::kCreating);
  CHECK(task);
  task_ = std::move(task);
  PendingCreation pending = std::move(*pending_creation_);
  pending_creation_.reset();
  // Keep commands and observers buffered while attaching `initial_web_state`.
  state_ = initial_web_state ? State::kActivating : State::kActive;
  if (pending.navigation_confirmation_callback) {
    task_->SetNavigationConfirmationCallback(
        std::move(pending.navigation_confirmation_callback));
  }
  if (id<ActorTaskInterventionDelegate> delegate =
          pending.intervention_delegate) {
    task_->SetInterventionDelegate(delegate);
  }
  if (initial_web_state) {
    task_->AddControlledWebState(initial_web_state);
    // Attaching `initial_web_state` can synchronously stop the task.
    switch (state_) {
      case State::kActivating:
        break;
      case State::kStopping:
        return 0;
      case State::kCreating:
      case State::kActive:
        NOTREACHED();
    }
    state_ = State::kActive;
  }
  std::vector<__weak id<ActorTaskUpdatesObserver>> observers =
      std::exchange(pending_observers_, {});
  for (id<ActorTaskUpdatesObserver> observer : observers) {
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
    case State::kActivating:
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
    case State::kActivating:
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
    case State::kActivating:
      std::erase_if(pending_observers_,
                    [](id<ActorTaskUpdatesObserver> entry) { return !entry; });
      for (id<ActorTaskUpdatesObserver> entry : pending_observers_) {
        if (entry == observer) {
          return true;
        }
      }
      pending_observers_.push_back(observer);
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
    case State::kActivating:
      std::erase_if(pending_observers_,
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
    case State::kCreating: {
      const bool matches_initial_web_state =
          pending_creation_->initial_web_state &&
          pending_creation_->initial_web_state->get() == web_state;
      return matches_initial_web_state ||
             std::ranges::contains(pending_controlled_web_states_,
                                   web_state->GetUniqueIdentifier());
    }
    case State::kActivating:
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
  pending_observers_.clear();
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
