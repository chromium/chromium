// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_task/shared/task_mojom_conversion.h"

#include <utility>
#include <vector>

#include "base/time/time.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom.h"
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
  task.user_request =
      UserRequest{.kind = UserRequest::Kind::kSignIn, .message = "Sign in"};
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
  EXPECT_EQ(result->user_request->kind, mojom::UserRequestKind::kSignIn);
  EXPECT_EQ(result->user_request->message, "Sign in");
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
  {
    const mojom::TaskPtr result = ToMojom(TaskView());
    ASSERT_TRUE(result->allowed_controls);
    EXPECT_FALSE(result->allowed_controls->stop);
    EXPECT_FALSE(result->allowed_controls->pause);
    EXPECT_FALSE(result->allowed_controls->take_over);
    EXPECT_FALSE(result->allowed_controls->resume);
  }
  {
    TaskView task;
    task.allowed_controls = Controls({Control::kStop});
    const mojom::TaskPtr result = ToMojom(task);
    EXPECT_TRUE(result->allowed_controls->stop);
    EXPECT_FALSE(result->allowed_controls->pause);
    EXPECT_FALSE(result->allowed_controls->take_over);
    EXPECT_FALSE(result->allowed_controls->resume);
  }
  {
    TaskView task;
    task.allowed_controls = Controls({Control::kPause});
    const mojom::TaskPtr result = ToMojom(task);
    EXPECT_FALSE(result->allowed_controls->stop);
    EXPECT_TRUE(result->allowed_controls->pause);
    EXPECT_FALSE(result->allowed_controls->take_over);
    EXPECT_FALSE(result->allowed_controls->resume);
  }
  {
    TaskView task;
    task.allowed_controls = Controls({Control::kTakeOver});
    const mojom::TaskPtr result = ToMojom(task);
    EXPECT_FALSE(result->allowed_controls->stop);
    EXPECT_FALSE(result->allowed_controls->pause);
    EXPECT_TRUE(result->allowed_controls->take_over);
    EXPECT_FALSE(result->allowed_controls->resume);
  }
  {
    TaskView task;
    task.allowed_controls = Controls({Control::kResume});
    const mojom::TaskPtr result = ToMojom(task);
    EXPECT_FALSE(result->allowed_controls->stop);
    EXPECT_FALSE(result->allowed_controls->pause);
    EXPECT_FALSE(result->allowed_controls->take_over);
    EXPECT_TRUE(result->allowed_controls->resume);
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

}  // namespace
}  // namespace actor_task
