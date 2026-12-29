// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_user_request.h"

#include <string>

#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

using Action = UserResponse::Action;
using Kind = UserRequest::Kind;

constexpr UserRequestId kId = UserRequestId::FromUnsafeValue(42);
constexpr UserRequestId kOtherId = UserRequestId::FromUnsafeValue(43);

TEST(ActorUserRequestValidationTest, RejectsNullOrMismatchedRequestId) {
  const UserRequest passive{.kind = Kind::kConfirmation};
  EXPECT_FALSE(IsValidUserResponse(
      passive,
      UserResponse{.request_id = UserRequestId(), .action = Action::kConfirm}));

  const UserRequest active{.id = kId, .kind = Kind::kConfirmation};
  EXPECT_FALSE(IsValidUserResponse(
      active,
      UserResponse{.request_id = kOtherId, .action = Action::kConfirm}));
  EXPECT_FALSE(IsValidUserResponse(
      active,
      UserResponse{.request_id = UserRequestId(), .action = Action::kConfirm}));
}

TEST(ActorUserRequestValidationTest, RejectsUnanswerableKinds) {
  for (const Kind kind : {Kind::kActOnPage, Kind::kOther}) {
    const UserRequest request{
        .id = kId, .kind = kind, .options = {"A"}, .allows_free_text = true};
    EXPECT_FALSE(IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kConfirm}));
    EXPECT_FALSE(IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kDismiss}));
    EXPECT_FALSE(IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kReply,
                              .selected_option_index = 0}));
  }
}

TEST(ActorUserRequestValidationTest, ConfirmationAndSignInWithoutOptions) {
  for (const Kind kind : {Kind::kConfirmation, Kind::kSignIn}) {
    const UserRequest request{
        .id = kId, .kind = kind, .allows_free_text = true};

    EXPECT_TRUE(IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kConfirm}));
    EXPECT_TRUE(IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kDismiss}));
    // Default action is `kDismiss` (fail-safe).
    EXPECT_TRUE(IsValidUserResponse(request, UserResponse{.request_id = kId}));

    // Rejects option index when no options exist, reply text on
    // confirm/dismiss, and `kReply` action on confirmation/sign-in prompts.
    EXPECT_FALSE(IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kConfirm,
                              .selected_option_index = 0}));
    EXPECT_FALSE(IsValidUserResponse(request,
                                     UserResponse{.request_id = kId,
                                                  .action = Action::kConfirm,
                                                  .reply_text = "yes"}));
    EXPECT_FALSE(IsValidUserResponse(request,
                                     UserResponse{.request_id = kId,
                                                  .action = Action::kDismiss,
                                                  .reply_text = "no"}));
    EXPECT_FALSE(IsValidUserResponse(
        request,
        UserResponse{
            .request_id = kId, .action = Action::kReply, .reply_text = "yes"}));
  }
}

TEST(ActorUserRequestValidationTest, ConfirmationAndSignInWithOptions) {
  for (const Kind kind : {Kind::kConfirmation, Kind::kSignIn}) {
    const UserRequest request{
        .id = kId, .kind = kind, .options = {"a@example.com", "b@example.com"}};

    EXPECT_TRUE(IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kConfirm,
                              .selected_option_index = 1}));
    EXPECT_TRUE(IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kDismiss}));

    // Requires a valid in-range option index on `kConfirm`, forbids payload on
    // `kDismiss`, and rejects `kReply`.
    EXPECT_FALSE(IsValidUserResponse(
        request, UserResponse{.request_id = kId, .action = Action::kConfirm}));
    EXPECT_FALSE(IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kConfirm,
                              .selected_option_index = 2}));
    EXPECT_FALSE(IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kDismiss,
                              .selected_option_index = 0}));
    EXPECT_FALSE(IsValidUserResponse(
        request, UserResponse{.request_id = kId,
                              .action = Action::kReply,
                              .selected_option_index = 0}));
  }
}

TEST(ActorUserRequestValidationTest, ReplyOptionsFreeTextAndByteBoundaries) {
  const UserRequest options_only{
      .id = kId, .kind = Kind::kReply, .options = {"Home", "Work"}};
  EXPECT_TRUE(IsValidUserResponse(
      options_only, UserResponse{.request_id = kId,
                                 .action = Action::kReply,
                                 .selected_option_index = 0}));
  EXPECT_TRUE(IsValidUserResponse(
      options_only,
      UserResponse{.request_id = kId, .action = Action::kDismiss}));
  EXPECT_FALSE(IsValidUserResponse(
      options_only,
      UserResponse{.request_id = kId, .action = Action::kConfirm}));
  EXPECT_FALSE(IsValidUserResponse(
      options_only, UserResponse{.request_id = kId, .action = Action::kReply}));
  EXPECT_FALSE(IsValidUserResponse(
      options_only, UserResponse{.request_id = kId,
                                 .action = Action::kReply,
                                 .selected_option_index = 2}));
  EXPECT_FALSE(IsValidUserResponse(
      options_only, UserResponse{.request_id = kId,
                                 .action = Action::kReply,
                                 .reply_text = "disallowed"}));

  const UserRequest hybrid{.id = kId,
                           .kind = Kind::kReply,
                           .options = {"Home"},
                           .allows_free_text = true};
  // Accepts option OR free text, not both.
  EXPECT_TRUE(IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kReply,
                           .selected_option_index = 0}));
  EXPECT_TRUE(IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kReply,
                           .reply_text = "Leave by the side gate"}));
  EXPECT_FALSE(IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kReply,
                           .selected_option_index = 0,
                           .reply_text = "Home"}));
  // `kDismiss` on `kReply` must not carry an option or reply text.
  EXPECT_FALSE(IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kDismiss,
                           .selected_option_index = 0}));
  EXPECT_FALSE(IsValidUserResponse(
      hybrid,
      UserResponse{
          .request_id = kId, .action = Action::kDismiss, .reply_text = "no"}));
  // Rejects empty string, embedded NUL, invalid UTF-8, and
  // >kMaxUserReplyTextBytes; accepts exact kMaxUserReplyTextBytes boundary.
  EXPECT_FALSE(IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kReply,
                           .reply_text = std::string("a\0b", 3)}));
  EXPECT_FALSE(IsValidUserResponse(
      hybrid,
      UserResponse{
          .request_id = kId, .action = Action::kReply, .reply_text = ""}));
  EXPECT_FALSE(IsValidUserResponse(
      hybrid, UserResponse{.request_id = kId,
                           .action = Action::kReply,
                           .reply_text = "\xFF\xFE"}));
  EXPECT_TRUE(IsValidUserResponse(
      hybrid,
      UserResponse{.request_id = kId,
                   .action = Action::kReply,
                   .reply_text = std::string(kMaxUserReplyTextBytes, 'a')}));
  EXPECT_FALSE(IsValidUserResponse(
      hybrid,
      UserResponse{
          .request_id = kId,
          .action = Action::kReply,
          .reply_text = std::string(kMaxUserReplyTextBytes + 1, 'a')}));
}

TEST(ActorUserRequestValidationTest, IsAnswerableUserRequest) {
  EXPECT_TRUE(IsAnswerableUserRequest(UserRequest{.kind = Kind::kConfirmation}));
  EXPECT_TRUE(IsAnswerableUserRequest(UserRequest{.kind = Kind::kSignIn}));
  EXPECT_TRUE(
      IsAnswerableUserRequest(UserRequest{.kind = Kind::kReply, .options = {"A"}}));
  EXPECT_TRUE(IsAnswerableUserRequest(
      UserRequest{.kind = Kind::kReply, .allows_free_text = true}));
  EXPECT_FALSE(IsAnswerableUserRequest(UserRequest{.kind = Kind::kReply}));
  EXPECT_FALSE(IsAnswerableUserRequest(UserRequest{.kind = Kind::kActOnPage}));
  EXPECT_FALSE(IsAnswerableUserRequest(UserRequest{.kind = Kind::kOther}));
}

}  // namespace
}  // namespace actor
