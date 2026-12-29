// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_task/shared/task_mojom_conversion.h"

#include <utility>
#include <vector>

#include "base/check.h"
#include "base/notreached.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"

namespace actor_task {

namespace {

using Control = actor::ActorTaskUiModel::Control;
using TaskView = actor::ActorTaskUiModel::TaskView;
using WorklogEntry = actor::ActorTaskUiModel::WorklogEntry;

mojom::Lifecycle ToMojom(actor::ActorTaskUiModel::Lifecycle lifecycle) {
  using Lifecycle = actor::ActorTaskUiModel::Lifecycle;
  switch (lifecycle) {
    case Lifecycle::kStarting:
      return mojom::Lifecycle::kStarting;
    case Lifecycle::kRunning:
      return mojom::Lifecycle::kRunning;
    case Lifecycle::kPaused:
      return mojom::Lifecycle::kPaused;
    case Lifecycle::kNeedsUser:
      return mojom::Lifecycle::kNeedsUser;
    case Lifecycle::kUserInControl:
      return mojom::Lifecycle::kUserInControl;
    case Lifecycle::kSucceeded:
      return mojom::Lifecycle::kSucceeded;
    case Lifecycle::kFailed:
      return mojom::Lifecycle::kFailed;
    case Lifecycle::kCancelled:
      return mojom::Lifecycle::kCancelled;
  }
  NOTREACHED();
}

mojom::UserRequestKind ToMojom(
    actor::ActorTaskUiModel::UserRequest::Kind kind) {
  using Kind = actor::ActorTaskUiModel::UserRequest::Kind;
  switch (kind) {
    case Kind::kConfirmation:
      return mojom::UserRequestKind::kConfirmation;
    case Kind::kReply:
      return mojom::UserRequestKind::kReply;
    case Kind::kActOnPage:
      return mojom::UserRequestKind::kActOnPage;
    case Kind::kSignIn:
      return mojom::UserRequestKind::kSignIn;
    case Kind::kOther:
      return mojom::UserRequestKind::kOther;
  }
  NOTREACHED();
}

mojom::SurfaceType ResolveSurfaceType(actor::ActorSurfaceHandle handle) {
  const actor::ActorSurface* surface = handle.Get();
  if (!surface) {
    return mojom::SurfaceType::kNone;
  }
  return surface->IsTab() ? mojom::SurfaceType::kTab
                          : mojom::SurfaceType::kHeadless;
}

}  // namespace

mojom::TaskPtr ToMojom(const TaskView& task) {
  auto result = mojom::Task::New();
  result->id = task.id.value();
  result->caller_id = task.caller_id;
  result->title = task.title;
  result->lifecycle = ToMojom(task.lifecycle);
  result->phase = task.phase;
  if (task.user_request) {
    result->user_request = mojom::UserRequest::New(
        task.user_request->id.value(), ToMojom(task.user_request->kind),
        task.user_request->title, task.user_request->message,
        task.user_request->options, task.user_request->allows_free_text);
  }
  result->outcome_code = task.outcome_code;
  result->worklog.reserve(task.worklog.size());
  for (const WorklogEntry& entry : task.worklog) {
    result->worklog.push_back(mojom::WorklogEntry::New(entry.time, entry.text));
  }
  result->start_time = task.start_time;
  auto allowed_controls = mojom::AllowedControls::New();
  for (Control control : task.allowed_controls) {
    switch (control) {
      case Control::kStop:
        allowed_controls->stop = true;
        break;
      case Control::kPause:
        allowed_controls->pause = true;
        break;
      case Control::kTakeOver:
        allowed_controls->take_over = true;
        break;
      case Control::kResume:
        allowed_controls->resume = true;
        break;
    }
  }
  result->allowed_controls = std::move(allowed_controls);
  result->surface_type = ResolveSurfaceType(task.actor_surface_handle);
  return result;
}

static_assert(actor::ActorTaskUiModel::kMaxUserReplyTextBytes ==
                  mojom::kMaxUserReplyTextBytes,
              "Mojo reply byte limit must match ActorTaskUiModel");

actor::ActorTaskUiModel::UserResponse FromMojom(
    const mojom::UserResponse& response) {
  using Action = actor::ActorTaskUiModel::UserResponse::Action;
  using Tag = mojom::UserResponseData::Tag;
  CHECK(response.data);
  actor::ActorTaskUiModel::UserResponse result{
      .request_id = actor::ActorTaskUiModel::UserRequestId::FromUnsafeValue(
          response.request_id),
  };
  switch (response.data->which()) {
    case Tag::kConfirmation: {
      const mojom::ConfirmationResponsePtr& confirmation =
          response.data->get_confirmation();
      CHECK(confirmation);
      if (!confirmation->approval) {
        result.action = Action::kDismiss;
        return result;
      }
      result.action = Action::kConfirm;
      result.selected_option_index =
          confirmation->approval->selected_option_index;
      return result;
    }
    case Tag::kSignIn: {
      const mojom::SignInResponsePtr& sign_in = response.data->get_sign_in();
      CHECK(sign_in);
      if (!sign_in->approval) {
        result.action = Action::kDismiss;
        return result;
      }
      result.action = Action::kConfirm;
      result.selected_option_index = sign_in->approval->selected_option_index;
      return result;
    }
    case Tag::kReply: {
      const mojom::ReplyResponsePtr& reply = response.data->get_reply();
      CHECK(reply);
      if (!reply->payload) {
        result.action = Action::kDismiss;
        return result;
      }
      result.action = Action::kReply;
      switch (reply->payload->which()) {
        case mojom::ReplyPayload::Tag::kSelectedOptionIndex:
          result.selected_option_index =
              reply->payload->get_selected_option_index();
          return result;
        case mojom::ReplyPayload::Tag::kReplyText:
          result.reply_text = reply->payload->get_reply_text();
          return result;
      }
      NOTREACHED();
    }
  }
  NOTREACHED();
}

}  // namespace actor_task
