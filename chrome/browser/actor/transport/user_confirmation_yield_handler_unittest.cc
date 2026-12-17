// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/user_confirmation_yield_handler.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

proto::ResolveYieldRequest MakeConfirmationRequest(bool permission_granted) {
  proto::ResolveYieldRequest request;
  request.mutable_user_confirmation()->set_permission_granted(
      permission_granted);
  return request;
}

class UserConfirmationYieldHandlerTest : public testing::Test {
 public:
  UserConfirmationYieldHandlerTest()
      : profile_(TestingProfile::Builder().Build()),
        actor_service_(ActorKeyedService::Get(profile_.get())),
        enterprise_policy_checker_(profile_.get()) {}
  ~UserConfirmationYieldHandlerTest() override = default;

  void TearDown() override { actor_service_->Shutdown(); }

  ActorTask* CreateInterruptedTask(
      ActorTask::InterruptReason reason =
          ActorTask::InterruptReason::kWaitingUserNavigationConfirmation) {
    TaskId task_id = actor_service_->CreateTaskWithOptionsForTesting(
        TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator,
                       /*conversation=*/std::nullopt),
        &enterprise_policy_checker_, ActorTaskOptions{});
    ActorTask* task = actor_service_->GetTask(task_id);
    task->SetState(ActorTask::State::kReflecting);
    task->Interrupt(/*retain_user_control=*/false, reason);
    return task;
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<ActorKeyedService> actor_service_;
  ActorEnterprisePolicyChecker enterprise_policy_checker_;
};

TEST_F(UserConfirmationYieldHandlerTest,
       ResolvesPermissionGrantedCallbackBeforeUninterrupt) {
  ActorTask* task = CreateInterruptedTask();
  std::optional<ActorTask::State> state_in_callback;
  std::optional<ActorTask::InterruptReason> reason_in_callback;
  webui::mojom::UserConfirmationDialogResponsePtr captured_response;

  UserConfirmationYieldHandler handler(
      task->GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr response) {
            state_in_callback = task->GetState();
            reason_in_callback = task->GetInterruptReason();
            captured_response = std::move(response);
          }));

  base::OnceClosure continuation =
      handler.Resolve(MakeConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(continuation);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);

  std::move(continuation).Run();

  EXPECT_EQ(state_in_callback, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(reason_in_callback,
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  ASSERT_TRUE(captured_response);
  ASSERT_TRUE(captured_response->result->is_permission_granted());
  EXPECT_TRUE(captured_response->result->get_permission_granted());
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

TEST_F(UserConfirmationYieldHandlerTest,
       ResolvesPermissionDeniedCallbackBeforeUninterrupt) {
  ActorTask* task = CreateInterruptedTask();
  std::optional<ActorTask::State> state_in_callback;
  std::optional<ActorTask::InterruptReason> reason_in_callback;
  webui::mojom::UserConfirmationDialogResponsePtr captured_response;

  UserConfirmationYieldHandler handler(
      task->GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr response) {
            state_in_callback = task->GetState();
            reason_in_callback = task->GetInterruptReason();
            captured_response = std::move(response);
          }));

  base::OnceClosure continuation =
      handler.Resolve(MakeConfirmationRequest(/*permission_granted=*/false));
  ASSERT_TRUE(continuation);
  std::move(continuation).Run();

  EXPECT_EQ(state_in_callback, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(reason_in_callback,
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  ASSERT_TRUE(captured_response);
  ASSERT_TRUE(captured_response->result->is_permission_granted());
  EXPECT_FALSE(captured_response->result->get_permission_granted());
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

TEST_F(UserConfirmationYieldHandlerTest,
       RejectsUnsetOrMismatchedResolutionAndLeavesYieldActive) {
  ActorTask* task = CreateInterruptedTask();
  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      future;
  UserConfirmationYieldHandler handler(task->GetWeakPtr(),
                                       future.GetCallback());

  proto::ResolveYieldRequest unset_request;
  EXPECT_FALSE(handler.Resolve(unset_request));
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);

  proto::ResolveYieldRequest mismatched_request;
  mismatched_request.mutable_credential_selection()->set_denied(true);
  EXPECT_FALSE(handler.Resolve(mismatched_request));
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);

  base::OnceClosure continuation =
      handler.Resolve(MakeConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(continuation);
  std::move(continuation).Run();

  ASSERT_TRUE(future.IsReady());
  const webui::mojom::UserConfirmationDialogResponsePtr& response =
      future.Get();
  ASSERT_TRUE(response);
  ASSERT_TRUE(response->result->is_permission_granted());
  EXPECT_TRUE(response->result->get_permission_granted());
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
}

TEST_F(UserConfirmationYieldHandlerTest,
       SecondResolveAfterAcceptedReturnsNull) {
  ActorTask* task = CreateInterruptedTask();
  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      future;
  UserConfirmationYieldHandler handler(task->GetWeakPtr(),
                                       future.GetCallback());

  base::OnceClosure first =
      handler.Resolve(MakeConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(first);
  EXPECT_FALSE(
      handler.Resolve(MakeConfirmationRequest(/*permission_granted=*/false)));

  std::move(first).Run();
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get()->result->get_permission_granted());
}

TEST_F(UserConfirmationYieldHandlerTest,
       CancelDeclinesCallbackBeforeUninterruptAndIsIdempotent) {
  ActorTask* task = CreateInterruptedTask();
  int callback_count = 0;
  std::optional<ActorTask::State> state_in_callback;
  std::optional<ActorTask::InterruptReason> reason_in_callback;
  webui::mojom::UserConfirmationDialogResponsePtr captured_response;

  UserConfirmationYieldHandler handler(
      task->GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr response) {
            ++callback_count;
            state_in_callback = task->GetState();
            reason_in_callback = task->GetInterruptReason();
            captured_response = std::move(response);
          }));

  handler.Cancel();
  handler.Cancel();

  EXPECT_EQ(callback_count, 1);
  EXPECT_EQ(state_in_callback, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(reason_in_callback,
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  ASSERT_TRUE(captured_response);
  ASSERT_TRUE(captured_response->result->is_permission_granted());
  EXPECT_FALSE(captured_response->result->get_permission_granted());
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

TEST_F(UserConfirmationYieldHandlerTest,
       DestructionWithoutResolveOrCancelDropsCallbackBeforeUninterrupt) {
  ActorTask* task = CreateInterruptedTask();
  bool callback_invoked = false;
  bool drop_guard_ran = false;
  std::optional<ActorTask::State> state_during_drop_guard;
  std::optional<ActorTask::InterruptReason> reason_during_drop_guard;

  base::ScopedClosureRunner drop_guard(base::BindLambdaForTesting([&]() {
    drop_guard_ran = true;
    state_during_drop_guard = task->GetState();
    reason_during_drop_guard = task->GetInterruptReason();
  }));

  auto handler = std::make_unique<UserConfirmationYieldHandler>(
      task->GetWeakPtr(),
      base::BindOnce(
          [](bool* invoked, base::ScopedClosureRunner /*guard*/,
             webui::mojom::UserConfirmationDialogResponsePtr) {
            *invoked = true;
          },
          &callback_invoked, std::move(drop_guard)));

  handler.reset();

  EXPECT_TRUE(drop_guard_ran);
  EXPECT_FALSE(callback_invoked);
  EXPECT_EQ(state_during_drop_guard, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(reason_during_drop_guard,
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

TEST_F(UserConfirmationYieldHandlerTest,
       DestructionAfterResolveDoesNotUninterruptBeforeContinuationRuns) {
  ActorTask* task = CreateInterruptedTask();
  std::optional<ActorTask::State> state_in_callback;
  std::optional<ActorTask::InterruptReason> reason_in_callback;
  webui::mojom::UserConfirmationDialogResponsePtr captured_response;

  auto handler = std::make_unique<UserConfirmationYieldHandler>(
      task->GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr response) {
            state_in_callback = task->GetState();
            reason_in_callback = task->GetInterruptReason();
            captured_response = std::move(response);
          }));

  base::OnceClosure continuation =
      handler->Resolve(MakeConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(continuation);

  handler.reset();

  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(task->GetInterruptReason(),
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  EXPECT_FALSE(captured_response);

  std::move(continuation).Run();

  EXPECT_EQ(state_in_callback, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(reason_in_callback,
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  ASSERT_TRUE(captured_response);
  EXPECT_TRUE(captured_response->result->get_permission_granted());
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

TEST_F(UserConfirmationYieldHandlerTest,
       DoesNotUninterruptOtherInterruptReasonsOrMissingTask) {
  // Different interrupt reason (`kWaitingUserConfirmation`).
  {
    ActorTask* task = CreateInterruptedTask(
        ActorTask::InterruptReason::kWaitingUserConfirmation);
    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        future;
    UserConfirmationYieldHandler handler(task->GetWeakPtr(),
                                         future.GetCallback());
    handler.Cancel();
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
    EXPECT_EQ(task->GetInterruptReason(),
              ActorTask::InterruptReason::kWaitingUserConfirmation);
  }

  // Task paused by user (`kPausedByUser`).
  {
    TaskId task_id = actor_service_->CreateTaskWithOptionsForTesting(
        TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator,
                       /*conversation=*/std::nullopt),
        &enterprise_policy_checker_, ActorTaskOptions{});
    ActorTask* task = actor_service_->GetTask(task_id);
    task->SetState(ActorTask::State::kReflecting);
    task->Pause(/*from_actor=*/false);
    ASSERT_EQ(task->GetState(), ActorTask::State::kPausedByUser);

    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        future;
    auto handler = std::make_unique<UserConfirmationYieldHandler>(
        task->GetWeakPtr(), future.GetCallback());
    handler.reset();
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(task->GetState(), ActorTask::State::kPausedByUser);
  }

  // Stopped/deleted task (`GetWeakPtr()` invalidated).
  {
    ActorTask* task = CreateInterruptedTask();
    TaskId stopped_task_id = task->id();
    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        future;
    UserConfirmationYieldHandler handler(task->GetWeakPtr(),
                                         future.GetCallback());
    actor_service_->StopTask(stopped_task_id,
                             ActorTask::StoppedReason::kStoppedByUser);
    ASSERT_EQ(actor_service_->GetTask(stopped_task_id), nullptr);

    base::OnceClosure continuation =
        handler.Resolve(MakeConfirmationRequest(/*permission_granted=*/true));
    ASSERT_TRUE(continuation);
    std::move(continuation).Run();

    ASSERT_TRUE(future.IsReady());
    EXPECT_TRUE(future.Get()->result->get_permission_granted());
  }
}

TEST_F(UserConfirmationYieldHandlerTest,
       ResolveContinuationRunsSafelyAfterServiceShutdown) {
  ActorTask* task = CreateInterruptedTask();
  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      future;
  UserConfirmationYieldHandler handler(task->GetWeakPtr(),
                                       future.GetCallback());

  base::OnceClosure continuation =
      handler.Resolve(MakeConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(continuation);

  actor_service_->Shutdown();

  std::move(continuation).Run();
  ASSERT_TRUE(future.IsReady());
  const webui::mojom::UserConfirmationDialogResponsePtr& response =
      future.Get();
  ASSERT_TRUE(response);
  ASSERT_TRUE(response->result->is_permission_granted());
  EXPECT_TRUE(response->result->get_permission_granted());
}

TEST_F(UserConfirmationYieldHandlerTest, CancelWhenCallbackDestroysHandler) {
  ActorTask* task = CreateInterruptedTask();
  std::optional<ActorTask::State> state_in_callback;
  std::optional<ActorTask::InterruptReason> reason_in_callback;
  webui::mojom::UserConfirmationDialogResponsePtr captured_response;

  std::unique_ptr<UserConfirmationYieldHandler> handler;
  handler = std::make_unique<UserConfirmationYieldHandler>(
      task->GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr response) {
            state_in_callback = task->GetState();
            reason_in_callback = task->GetInterruptReason();
            captured_response = std::move(response);
            handler.reset();
          }));

  handler->Cancel();

  EXPECT_EQ(handler, nullptr);
  EXPECT_EQ(state_in_callback, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(reason_in_callback,
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  ASSERT_TRUE(captured_response);
  ASSERT_TRUE(captured_response->result->is_permission_granted());
  EXPECT_FALSE(captured_response->result->get_permission_granted());
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

}  // namespace
}  // namespace actor
