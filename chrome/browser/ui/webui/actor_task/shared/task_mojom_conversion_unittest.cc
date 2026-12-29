// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_task/shared/task_mojom_conversion.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/headless_web_contents_manager.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor_task {
namespace {

using Control = actor::ActorTaskUiModel::Control;
using Controls = actor::ActorTaskUiModel::Controls;
using Lifecycle = actor::ActorTaskUiModel::Lifecycle;
using TaskView = actor::ActorTaskUiModel::TaskView;
using UserRequest = actor::ActorTaskUiModel::UserRequest;
using WorklogEntry = actor::ActorTaskUiModel::WorklogEntry;

TEST(TaskMojomConversionTest, CopiesAllFields) {
  const base::Time start_time = base::Time::FromSecondsSinceUnixEpoch(1000);
  const base::Time first_entry_time =
      base::Time::FromSecondsSinceUnixEpoch(1001);
  const base::Time second_entry_time =
      base::Time::FromSecondsSinceUnixEpoch(1002);
  TaskView task;
  task.id = actor::ActorTaskUiModel::TaskUiId(7);
  task.caller_id = "caller";
  task.title = "Book a flight";
  task.lifecycle = Lifecycle::kNeedsUser;
  task.phase = "filling_form";
  task.user_request = UserRequest{
      .id = actor::ActorTaskUiModel::UserRequestId::FromUnsafeValue(42),
      .kind = UserRequest::Kind::kSignIn,
      .title = "Allow auto sign-in?",
      .message = "Sign in",
      .options = {"user@example.com", "alt@example.com"},
      .allows_free_text = true,
  };
  task.outcome_code = "code";
  task.worklog = {
      WorklogEntry{.time = first_entry_time, .text = "Opened the site"},
      WorklogEntry{.time = second_entry_time, .text = "Filled in the form"}};
  task.start_time = start_time;
  task.allowed_controls = Controls({Control::kStop, Control::kTakeOver});

  const mojom::TaskPtr result = ToMojom(task);

  EXPECT_EQ(result->id, 7);
  EXPECT_EQ(result->caller_id, "caller");
  EXPECT_EQ(result->title, "Book a flight");
  EXPECT_EQ(result->lifecycle, mojom::Lifecycle::kNeedsUser);
  EXPECT_EQ(result->phase, "filling_form");
  ASSERT_TRUE(result->user_request);
  EXPECT_EQ(result->user_request->id, 42u);
  EXPECT_EQ(result->user_request->kind, mojom::UserRequestKind::kSignIn);
  EXPECT_EQ(result->user_request->title, "Allow auto sign-in?");
  EXPECT_EQ(result->user_request->message, "Sign in");
  EXPECT_EQ(result->user_request->options,
            (std::vector<std::string>{"user@example.com", "alt@example.com"}));
  EXPECT_TRUE(result->user_request->allows_free_text);
  EXPECT_EQ(result->outcome_code, "code");
  ASSERT_EQ(result->worklog.size(), 2u);
  EXPECT_EQ(result->worklog[0]->time, first_entry_time);
  EXPECT_EQ(result->worklog[0]->text, "Opened the site");
  EXPECT_EQ(result->worklog[1]->time, second_entry_time);
  EXPECT_EQ(result->worklog[1]->text, "Filled in the form");
  EXPECT_EQ(result->start_time, start_time);
  ASSERT_TRUE(result->allowed_controls);
  EXPECT_TRUE(result->allowed_controls->stop);
  EXPECT_FALSE(result->allowed_controls->pause);
  EXPECT_TRUE(result->allowed_controls->take_over);
  EXPECT_FALSE(result->allowed_controls->resume);
  EXPECT_EQ(result->surface_type, mojom::SurfaceType::kNone);
}

TEST(TaskMojomConversionTest, LeavesUnsetOptionalFieldsUnset) {
  const mojom::TaskPtr result = ToMojom(TaskView());

  EXPECT_FALSE(result->phase);
  EXPECT_FALSE(result->user_request);
  EXPECT_FALSE(result->outcome_code);
}

TEST(TaskMojomConversionTest, MapsEveryLifecycle) {
  static constexpr std::pair<Lifecycle, mojom::Lifecycle> kCases[] = {
      {Lifecycle::kStarting, mojom::Lifecycle::kStarting},
      {Lifecycle::kRunning, mojom::Lifecycle::kRunning},
      {Lifecycle::kPaused, mojom::Lifecycle::kPaused},
      {Lifecycle::kNeedsUser, mojom::Lifecycle::kNeedsUser},
      {Lifecycle::kUserInControl, mojom::Lifecycle::kUserInControl},
      {Lifecycle::kSucceeded, mojom::Lifecycle::kSucceeded},
      {Lifecycle::kFailed, mojom::Lifecycle::kFailed},
      {Lifecycle::kCancelled, mojom::Lifecycle::kCancelled},
  };
  for (const auto& [lifecycle, expected] : kCases) {
    TaskView task;
    task.lifecycle = lifecycle;
    EXPECT_EQ(ToMojom(task)->lifecycle, expected);
  }
}

TEST(TaskMojomConversionTest, MapsEveryControl) {
  struct Case {
    Controls allowed_controls;
    bool stop = false;
    bool pause = false;
    bool take_over = false;
    bool resume = false;
  };
  static constexpr Case kCases[] = {
      {.allowed_controls = Controls()},
      {.allowed_controls = Controls({Control::kStop}), .stop = true},
      {.allowed_controls = Controls({Control::kPause}), .pause = true},
      {.allowed_controls = Controls({Control::kTakeOver}), .take_over = true},
      {.allowed_controls = Controls({Control::kResume}), .resume = true},
  };
  for (const Case& test_case : kCases) {
    TaskView task;
    task.allowed_controls = test_case.allowed_controls;
    const mojom::TaskPtr result = ToMojom(task);
    ASSERT_TRUE(result->allowed_controls);
    EXPECT_EQ(result->allowed_controls->stop, test_case.stop);
    EXPECT_EQ(result->allowed_controls->pause, test_case.pause);
    EXPECT_EQ(result->allowed_controls->take_over, test_case.take_over);
    EXPECT_EQ(result->allowed_controls->resume, test_case.resume);
  }
}

TEST(TaskMojomConversionTest, MapsEveryUserRequestKind) {
  static constexpr std::pair<UserRequest::Kind, mojom::UserRequestKind>
      kCases[] = {
          {UserRequest::Kind::kConfirmation,
           mojom::UserRequestKind::kConfirmation},
          {UserRequest::Kind::kReply, mojom::UserRequestKind::kReply},
          {UserRequest::Kind::kActOnPage, mojom::UserRequestKind::kActOnPage},
          {UserRequest::Kind::kSignIn, mojom::UserRequestKind::kSignIn},
          {UserRequest::Kind::kOther, mojom::UserRequestKind::kOther},
      };
  for (const auto& [kind, expected] : kCases) {
    TaskView task;
    task.user_request = UserRequest{.kind = kind};
    EXPECT_EQ(ToMojom(task)->user_request->kind, expected);
  }
}

TEST(TaskMojomConversionTest, ConvertsUserResponseFromMojom) {
  using Action = actor::ActorTaskUiModel::UserResponse::Action;
  using UserRequestId = actor::ActorTaskUiModel::UserRequestId;

  auto confirm_plain = mojom::UserResponse::New(
      98u,
      mojom::UserResponseData::NewConfirmation(mojom::ConfirmationResponse::New(
          mojom::ApprovalPayload::New(std::nullopt))));
  const actor::ActorTaskUiModel::UserResponse converted_plain =
      FromMojom(*confirm_plain);
  EXPECT_EQ(converted_plain.request_id, UserRequestId::FromUnsafeValue(98));
  EXPECT_EQ(converted_plain.action, Action::kConfirm);
  EXPECT_FALSE(converted_plain.selected_option_index.has_value());
  EXPECT_FALSE(converted_plain.reply_text.has_value());

  auto confirm_option = mojom::UserResponse::New(
      98u,
      mojom::UserResponseData::NewConfirmation(
          mojom::ConfirmationResponse::New(mojom::ApprovalPayload::New(0u))));
  const actor::ActorTaskUiModel::UserResponse converted_confirm_option =
      FromMojom(*confirm_option);
  EXPECT_EQ(converted_confirm_option.request_id,
            UserRequestId::FromUnsafeValue(98));
  EXPECT_EQ(converted_confirm_option.action, Action::kConfirm);
  EXPECT_EQ(converted_confirm_option.selected_option_index, 0u);
  EXPECT_FALSE(converted_confirm_option.reply_text.has_value());

  auto confirm_dismiss = mojom::UserResponse::New(
      99u, mojom::UserResponseData::NewConfirmation(
               mojom::ConfirmationResponse::New(nullptr)));
  const actor::ActorTaskUiModel::UserResponse converted_confirm_dismiss =
      FromMojom(*confirm_dismiss);
  EXPECT_EQ(converted_confirm_dismiss.request_id,
            UserRequestId::FromUnsafeValue(99));
  EXPECT_EQ(converted_confirm_dismiss.action, Action::kDismiss);
  EXPECT_FALSE(converted_confirm_dismiss.selected_option_index.has_value());
  EXPECT_FALSE(converted_confirm_dismiss.reply_text.has_value());

  auto sign_in_option = mojom::UserResponse::New(
      100u, mojom::UserResponseData::NewSignIn(
                mojom::SignInResponse::New(mojom::ApprovalPayload::New(1u))));
  const actor::ActorTaskUiModel::UserResponse converted_sign_in =
      FromMojom(*sign_in_option);
  EXPECT_EQ(converted_sign_in.request_id, UserRequestId::FromUnsafeValue(100));
  EXPECT_EQ(converted_sign_in.action, Action::kConfirm);
  EXPECT_EQ(converted_sign_in.selected_option_index, 1u);
  EXPECT_FALSE(converted_sign_in.reply_text.has_value());

  auto sign_in_dismiss = mojom::UserResponse::New(
      101u,
      mojom::UserResponseData::NewSignIn(mojom::SignInResponse::New(nullptr)));
  const actor::ActorTaskUiModel::UserResponse converted_sign_in_dismiss =
      FromMojom(*sign_in_dismiss);
  EXPECT_EQ(converted_sign_in_dismiss.request_id,
            UserRequestId::FromUnsafeValue(101));
  EXPECT_EQ(converted_sign_in_dismiss.action, Action::kDismiss);
  EXPECT_FALSE(converted_sign_in_dismiss.selected_option_index.has_value());
  EXPECT_FALSE(converted_sign_in_dismiss.reply_text.has_value());

  auto reply_option = mojom::UserResponse::New(
      102u, mojom::UserResponseData::NewReply(mojom::ReplyResponse::New(
                mojom::ReplyPayload::NewSelectedOptionIndex(2u))));
  const actor::ActorTaskUiModel::UserResponse converted_reply_option =
      FromMojom(*reply_option);
  EXPECT_EQ(converted_reply_option.request_id,
            UserRequestId::FromUnsafeValue(102));
  EXPECT_EQ(converted_reply_option.action, Action::kReply);
  EXPECT_EQ(converted_reply_option.selected_option_index, 2u);
  EXPECT_FALSE(converted_reply_option.reply_text.has_value());

  auto reply_text = mojom::UserResponse::New(
      103u, mojom::UserResponseData::NewReply(mojom::ReplyResponse::New(
                mojom::ReplyPayload::NewReplyText("Yes"))));
  const actor::ActorTaskUiModel::UserResponse converted_reply =
      FromMojom(*reply_text);
  EXPECT_EQ(converted_reply.request_id, UserRequestId::FromUnsafeValue(103));
  EXPECT_EQ(converted_reply.action, Action::kReply);
  EXPECT_FALSE(converted_reply.selected_option_index.has_value());
  EXPECT_EQ(converted_reply.reply_text, "Yes");

  auto reply_dismiss = mojom::UserResponse::New(
      104u,
      mojom::UserResponseData::NewReply(mojom::ReplyResponse::New(nullptr)));
  const actor::ActorTaskUiModel::UserResponse converted_reply_dismiss =
      FromMojom(*reply_dismiss);
  EXPECT_EQ(converted_reply_dismiss.request_id,
            UserRequestId::FromUnsafeValue(104));
  EXPECT_EQ(converted_reply_dismiss.action, Action::kDismiss);
  EXPECT_FALSE(converted_reply_dismiss.selected_option_index.has_value());
  EXPECT_FALSE(converted_reply_dismiss.reply_text.has_value());
}

class TaskMojomConversionSurfaceTest : public testing::Test {
 protected:
  void SetUp() override {
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    ON_CALL(tab_, GetContents())
        .WillByDefault(testing::Return(web_contents_.get()));
  }

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  // Declared before headless_manager_ and surface_registry_ so headless
  // WebContents user data and tab-backed surfaces are destroyed before
  // their backing TabInterface.
  tabs::MockTabInterface tab_;
  actor::HeadlessWebContentsManager headless_manager_{&profile_};
  actor::ActorSurfaceRegistry surface_registry_{&headless_manager_};
};

TEST_F(TaskMojomConversionSurfaceTest, MapsTabAndDestroyedTabSurfaceType) {
  TaskView unregistered_task;
  unregistered_task.actor_surface_handle =
      actor::ActorSurfaceHandle::CreateForTesting();
  EXPECT_EQ(ToMojom(unregistered_task)->surface_type,
            mojom::SurfaceType::kNone);

  surface_registry_.OnTabCreated(tab_);
  actor::ActorSurface* surface = surface_registry_.GetForTab(tab_.GetHandle());
  ASSERT_TRUE(surface);

  TaskView tab_task;
  tab_task.actor_surface_handle = surface->GetHandle();
  EXPECT_EQ(ToMojom(tab_task)->surface_type, mojom::SurfaceType::kTab);

  surface_registry_.OnTabWillBeDestroyed(tab_.GetHandle());
  EXPECT_EQ(ToMojom(tab_task)->surface_type, mojom::SurfaceType::kNone);
}

TEST_F(TaskMojomConversionSurfaceTest,
       MapsHeadlessAndDestroyedHeadlessSurfaceType) {
  actor::ActorSurface* surface = surface_registry_.CreateHeadlessActorSurface(
      actor::ActorKeyedService::GetPassKeyForTesting());
  ASSERT_TRUE(surface);
  const actor::ActorSurfaceHandle handle = surface->GetHandle();

  TaskView task;
  task.actor_surface_handle = handle;
  EXPECT_EQ(ToMojom(task)->surface_type, mojom::SurfaceType::kHeadless);

  surface_registry_.DestroyHeadlessActorSurface(
      handle, actor::ActorKeyedService::GetPassKeyForTesting());
  EXPECT_EQ(ToMojom(task)->surface_type, mojom::SurfaceType::kNone);
}

TEST_F(TaskMojomConversionSurfaceTest,
       MapsInPlacePromotionAndDemotionSurfaceType) {
  actor::ActorSurface* surface = surface_registry_.CreateHeadlessActorSurface(
      actor::ActorKeyedService::GetPassKeyForTesting());
  ASSERT_TRUE(surface);
  content::WebContents* contents = surface->GetWebContents();
  const actor::ActorSurfaceHandle handle = surface->GetHandle();

  TaskView task;
  task.actor_surface_handle = handle;
  EXPECT_EQ(ToMojom(task)->surface_type, mojom::SurfaceType::kHeadless);

  ON_CALL(tab_, GetContents()).WillByDefault(testing::Return(contents));
  tabs::TabLookupFromWebContents::CreateForWebContents(contents, &tab_);
  surface_registry_.OnSurfacePromoted(handle);
  EXPECT_EQ(ToMojom(task)->surface_type, mojom::SurfaceType::kTab);

  surface_registry_.OnSurfaceWillBeDemoted(handle);
  EXPECT_EQ(ToMojom(task)->surface_type, mojom::SurfaceType::kHeadless);
}

}  // namespace
}  // namespace actor_task
