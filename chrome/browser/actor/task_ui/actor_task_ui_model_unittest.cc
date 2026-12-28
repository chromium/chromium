// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"

#include <string>

#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

using Action = ActorTaskUiModel::UserResponse::Action;
using Kind = ActorTaskUiModel::UserRequest::Kind;
using UserRequest = ActorTaskUiModel::UserRequest;
using UserRequestId = ActorTaskUiModel::UserRequestId;
using UserResponse = ActorTaskUiModel::UserResponse;

constexpr UserRequestId kId = UserRequestId::FromUnsafeValue(42);
constexpr UserRequestId kOtherId = UserRequestId::FromUnsafeValue(43);

TEST(ActorTaskUiModelValidationTest, RejectsNullOrMismatchedRequestId) {
  const UserRequest passive{.kind = Kind::kConfirmation};
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      passive,
      UserResponse{.request_id = UserRequestId(), .action = Action::kConfirm}));

  const UserRequest active{.id = kId, .kind = Kind::kConfirmation};
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      active,
      UserResponse{.request_id = kOtherId, .action = Action::kConfirm}));
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      active,
      UserResponse{.request_id = UserRequestId(), .action = Action::kConfirm}));
}

TEST(ActorTaskUiModelValidationTest, RejectsUnanswerableKinds) {
  for (const Kind kind : {Kind::kActOnPage, Kind::kOther}) {
    const UserRequest request{
        .id = kId, .kind = kind, .options = {"A"}, .allows_free_text = true};
    EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kConfirm}));
    EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kDismiss}));
    EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kReply,
                              .selected_option_index = 0}));
  }
}

TEST(ActorTaskUiModelValidationTest, ConfirmationAndSignInWithoutOptions) {
  for (const Kind kind : {Kind::kConfirmation, Kind::kSignIn}) {
    const UserRequest request{
        .id = kId, .kind = kind, .allows_free_text = true};

    EXPECT_TRUE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kConfirm}));
    EXPECT_TRUE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kDismiss}));
    // Default action is `kDismiss` (fail-safe).
    EXPECT_TRUE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId}));

    // Rejects option index when no options exist, reply text on
    // confirm/dismiss, and `kReply` action on confirmation/sign-in prompts.
    EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kConfirm,
                              .selected_option_index = 0}));
    EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kConfirm,
                              .reply_text = "yes"}));
    EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kDismiss,
                              .reply_text = "no"}));
    EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
        request,
        UserResponse{
            .request_id = kId, .action = Action::kReply, .reply_text = "yes"}));
  }
}

TEST(ActorTaskUiModelValidationTest, ConfirmationAndSignInWithOptions) {
  for (const Kind kind : {Kind::kConfirmation, Kind::kSignIn}) {
    const UserRequest request{
        .id = kId, .kind = kind, .options = {"a@example.com", "b@example.com"}};

    EXPECT_TRUE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kConfirm,
                              .selected_option_index = 1}));
    EXPECT_TRUE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kDismiss}));

    // Requires a valid in-range option index on `kConfirm`, forbids payload on
    // `kDismiss`, and rejects `kReply`.
    EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kConfirm}));
    EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kConfirm,
                              .selected_option_index = 2}));
    EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kDismiss,
                              .selected_option_index = 0}));
    EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kReply,
                              .selected_option_index = 0}));
  }
}

TEST(ActorTaskUiModelValidationTest, ReplyOptionsFreeTextAndByteBoundaries) {
  const UserRequest options_only{
      .id = kId, .kind = Kind::kReply, .options = {"Home", "Work"}};
  EXPECT_TRUE(ActorTaskUiModel::IsValidUserResponse(
      options_only, UserResponse{.request_id = kId,
                                 .action = Action::kReply,
                                 .selected_option_index = 0}));
  EXPECT_TRUE(ActorTaskUiModel::IsValidUserResponse(
      options_only,
      UserResponse{.request_id = kId, .action = Action::kDismiss}));
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      options_only,
      UserResponse{.request_id = kId, .action = Action::kConfirm}));
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      options_only, UserResponse{.request_id = kId, .action = Action::kReply}));
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      options_only, UserResponse{.request_id = kId,
                                 .action = Action::kReply,
                                 .selected_option_index = 2}));
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      options_only, UserResponse{.request_id = kId,
                                 .action = Action::kReply,
                                 .reply_text = "disallowed"}));

  const UserRequest hybrid{.id = kId,
                           .kind = Kind::kReply,
                           .options = {"Home"},
                           .allows_free_text = true};
  // Accepts option OR free text, not both.
  EXPECT_TRUE(ActorTaskUiModel::IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kReply,
                           .selected_option_index = 0}));
  EXPECT_TRUE(ActorTaskUiModel::IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kReply,
                           .reply_text = "Leave by the side gate"}));
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kReply,
                           .selected_option_index = 0,
                           .reply_text = "Home"}));
  // `kDismiss` on `kReply` must not carry an option or reply text.
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kDismiss,
                           .selected_option_index = 0}));
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      hybrid,
      UserResponse{
          .request_id = kId, .action = Action::kDismiss, .reply_text = "no"}));
  // Rejects empty string, embedded NUL, invalid UTF-8, and
  // >kMaxUserReplyTextBytes; accepts exact kMaxUserReplyTextBytes boundary.
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kReply,
                           .reply_text = std::string("a\0b", 3)}));
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      hybrid,
      UserResponse{
          .request_id = kId, .action = Action::kReply, .reply_text = ""}));
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kReply,
                           .reply_text = "\xFF\xFE"}));
  EXPECT_TRUE(ActorTaskUiModel::IsValidUserResponse(
      hybrid,
      UserResponse{.request_id = kId,
                   .action = Action::kReply,
                   .reply_text = std::string(
                       ActorTaskUiModel::kMaxUserReplyTextBytes, 'a')}));
  EXPECT_FALSE(ActorTaskUiModel::IsValidUserResponse(
      hybrid,
      UserResponse{.request_id = kId,
                   .action = Action::kReply,
                   .reply_text = std::string(
                       ActorTaskUiModel::kMaxUserReplyTextBytes + 1, 'a')}));
}

TEST(ActorTaskUiModelValidationTest, IsAnswerableUserRequest) {
  EXPECT_TRUE(ActorTaskUiModel::IsAnswerableUserRequest(
      UserRequest{.kind = Kind::kConfirmation}));
  EXPECT_TRUE(ActorTaskUiModel::IsAnswerableUserRequest(
      UserRequest{.kind = Kind::kSignIn}));
  EXPECT_TRUE(ActorTaskUiModel::IsAnswerableUserRequest(
      UserRequest{.kind = Kind::kReply, .options = {"A"}}));
  EXPECT_TRUE(ActorTaskUiModel::IsAnswerableUserRequest(
      UserRequest{.kind = Kind::kReply, .allows_free_text = true}));
  EXPECT_FALSE(ActorTaskUiModel::IsAnswerableUserRequest(
      UserRequest{.kind = Kind::kReply}));
  EXPECT_FALSE(ActorTaskUiModel::IsAnswerableUserRequest(
      UserRequest{.kind = Kind::kActOnPage}));
  EXPECT_FALSE(ActorTaskUiModel::IsAnswerableUserRequest(
      UserRequest{.kind = Kind::kOther}));
}

}  // namespace
}  // namespace actor
