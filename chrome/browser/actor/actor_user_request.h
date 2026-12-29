// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Types and validation helpers for user requests (confirmations, sign-in
// prompts, replies, and page-takeover requests) owned by `ActorTask` and
// projected to Chrome actor task UI surfaces.

#ifndef CHROME_BROWSER_ACTOR_ACTOR_USER_REQUEST_H_
#define CHROME_BROWSER_ACTOR_ACTOR_USER_REQUEST_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/types/id_type.h"

namespace actor {

// Identifies an answerable `UserRequest` so stale responses to a superseded
// prompt can be ignored.
using UserRequestId = base::IdTypeU32<class UserRequestIdTag>;

// Maximum UTF-8 byte length accepted for `UserResponse::reply_text`. Also
// exported over Mojo (`actor_task.mojom.kMaxUserReplyTextBytes`) so WebUI
// surfaces can enforce the exact UTF-8 byte cap before submitting.
inline constexpr size_t kMaxUserReplyTextBytes = 4096;

// What an actor task needs from the user before it can continue: a
// confirmation, a sign-in, a reply, an action on the page, or something else.
// When `id` is non-null, Chrome task UI surfaces can respond inline via
// `ActorTaskUiModel::AnswerUserRequest()`; when `id` is null, the prompt is
// passive (answered in another surface or directly on the page).
struct UserRequest {
  enum class Kind {
    // Approve or reject an action before it runs.
    kConfirmation,
    // Answer in the surface, for example with text or a choice. The page
    // stays with the task.
    kReply,
    // Do something on the page yourself, then hand control back. Surfaces
    // offer `ActorTaskUiModel::TakeOver()` for it.
    kActOnPage,
    // A common case of `kActOnPage` with its own copy: sign in to the site,
    // on the page or with saved credentials, then let the task continue.
    kSignIn,
    // Anything else the task needs from the user.
    kOther,
  };

  // Monotonic profile-scoped identifier for this request (not persisted across
  // restarts) so stale responses can be ignored. Non-null when this surface can
  // answer inline; null for passive prompts answered elsewhere.
  UserRequestId id;
  Kind kind = Kind::kOther;
  // Short heading for the prompt card (for example, "Confirm action"). Empty
  // when unset.
  std::string title;
  // Text from the task that explains what it needs, ready to show.
  std::string message;
  // Discrete choice labels in display order (selected by zero-based index;
  // not action button verbs). `kReply` with empty `options` and
  // `!allows_free_text` is passive.
  std::vector<std::string> options;
  // Whether a `kReply` prompt accepts a free-text reply from the user. May
  // be combined with `options`. Ignored for other kinds.
  bool allows_free_text = false;

  friend bool operator==(const UserRequest&, const UserRequest&) = default;
};

// A user's answer to an active `UserRequest`.
struct UserResponse {
  enum class Action {
    // Approve or accept a `kConfirmation` or `kSignIn` request.
    kConfirm,
    // Decline or dismiss a `kConfirmation`, `kSignIn`, or `kReply` request.
    kDismiss,
    // Submit a reply (either a selected option or free text) for a `kReply`
    // request.
    kReply,
  };

  // Must match the active `UserRequest::id` for the response to apply.
  UserRequestId request_id;
  // Defaults to `kDismiss` so an uninitialized response fails safe rather
  // than approving an action.
  Action action = Action::kDismiss;
  // Zero-based index into `UserRequest::options` when the user selected an
  // option.
  std::optional<uint32_t> selected_option_index;
  // Free-text reply when `UserRequest::allows_free_text` is true.
  std::optional<std::string> reply_text;

  friend bool operator==(const UserResponse&, const UserResponse&) = default;
};

// Returns true iff `request` has a shape that surfaces can answer inline
// (`kConfirmation`, `kSignIn`, or `kReply` with at least one option or
// `allows_free_text`). `kActOnPage`, `kOther`, and passive `kReply` prompts are
// answered outside inline controls.
bool IsAnswerableUserRequest(const UserRequest& request);

// Returns true iff `response` is a well-formed answer to `request`:
// - `request.id` is non-null and equals `response.request_id`.
// - `kConfirmation` / `kSignIn`: accepts `kConfirm` (requiring a valid
//   `selected_option_index` iff `request.options` is non-empty, and never
//   `reply_text`) or `kDismiss` (no option or text).
// - `kReply`: accepts `kReply` (either a valid `selected_option_index` or
//   non-empty valid UTF-8 `reply_text` within `kMaxUserReplyTextBytes` when
//   `allows_free_text` is true, not both) or `kDismiss` (no option or text).
// - `kActOnPage` / `kOther`: not answerable inline.
bool IsValidUserResponse(const UserRequest& request,
                         const UserResponse& response);

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTOR_USER_REQUEST_H_
