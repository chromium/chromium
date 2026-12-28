// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"

#include "base/notreached.h"
#include "base/strings/string_util.h"

namespace actor {

// static
bool ActorTaskUiModel::IsAnswerableUserRequest(const UserRequest& request) {
  switch (request.kind) {
    case UserRequest::Kind::kConfirmation:
    case UserRequest::Kind::kSignIn:
      return true;
    case UserRequest::Kind::kReply:
      return !request.options.empty() || request.allows_free_text;
    case UserRequest::Kind::kActOnPage:
    case UserRequest::Kind::kOther:
      return false;
  }
  NOTREACHED();
}

// static
bool ActorTaskUiModel::IsValidUserResponse(const UserRequest& request,
                                           const UserResponse& response) {
  if (request.id.is_null() || request.id != response.request_id) {
    return false;
  }
  const bool has_option = response.selected_option_index.has_value();
  const bool has_reply_text = response.reply_text.has_value();

  if (has_option && *response.selected_option_index >= request.options.size()) {
    return false;
  }
  if (has_reply_text) {
    if (!request.allows_free_text || response.reply_text->empty() ||
        response.reply_text->size() > kMaxUserReplyTextBytes ||
        response.reply_text->find('\0') != std::string::npos ||
        !base::IsStringUTF8(*response.reply_text)) {
      return false;
    }
  }

  switch (request.kind) {
    case UserRequest::Kind::kConfirmation:
    case UserRequest::Kind::kSignIn:
      switch (response.action) {
        case UserResponse::Action::kConfirm:
          // Confirmation/sign-in never carries free-text reply copy, and
          // requires a selected option iff discrete choices were offered.
          return !has_reply_text && (has_option != request.options.empty());
        case UserResponse::Action::kDismiss:
          return !has_option && !has_reply_text;
        case UserResponse::Action::kReply:
          return false;
      }
      NOTREACHED();
    case UserRequest::Kind::kReply:
      switch (response.action) {
        case UserResponse::Action::kReply:
          // A reply carries either a selected option or free text, not both.
          return has_option != has_reply_text;
        case UserResponse::Action::kDismiss:
          return !has_option && !has_reply_text;
        case UserResponse::Action::kConfirm:
          return false;
      }
      NOTREACHED();
    case UserRequest::Kind::kActOnPage:
    case UserRequest::Kind::kOther:
      return false;
  }
  NOTREACHED();
}

ActorTaskUiModel::TaskView::TaskView() = default;
ActorTaskUiModel::TaskView::TaskView(const TaskView&) = default;
ActorTaskUiModel::TaskView& ActorTaskUiModel::TaskView::operator=(
    const TaskView&) = default;
ActorTaskUiModel::TaskView::TaskView(TaskView&&) noexcept = default;
ActorTaskUiModel::TaskView& ActorTaskUiModel::TaskView::operator=(
    TaskView&&) noexcept = default;
ActorTaskUiModel::TaskView::~TaskView() = default;

}  // namespace actor
