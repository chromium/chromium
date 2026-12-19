// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/user_confirmation_yield_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

void ExpectPermissionGranted(
    const webui::mojom::UserConfirmationDialogResponsePtr& response,
    bool expected) {
  ASSERT_TRUE(response);
  ASSERT_TRUE(response->result);
  ASSERT_TRUE(response->result->is_permission_granted());
  EXPECT_EQ(response->result->get_permission_granted(), expected);
}

void ExpectNoSubscriberError(
    const webui::mojom::UserConfirmationDialogResponsePtr& response) {
  ASSERT_TRUE(response);
  ASSERT_TRUE(response->result);
  ASSERT_TRUE(response->result->is_error_reason());
  EXPECT_EQ(response->result->get_error_reason(),
            webui::mojom::ConfirmationRequestErrorReason::
                kRequestPromiseNoSubscriber);
}

proto::ResolveYieldRequest MakeConfirmationRequest(bool permission_granted) {
  proto::ResolveYieldRequest request;
  request.mutable_user_confirmation()->set_permission_granted(
      permission_granted);
  return request;
}

class UserConfirmationYieldHandlerTest : public testing::Test {
 public:
  explicit UserConfirmationYieldHandlerTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : task_environment_(time_source),
        profile_(TestingProfile::Builder().Build()),
        actor_service_(ActorKeyedService::Get(profile_.get())),
        enterprise_policy_checker_(profile_.get()) {}
  ~UserConfirmationYieldHandlerTest() override = default;

  void TearDown() override { ShutdownActorService(); }

  void ShutdownActorService() {
    if (actor_service_) {
      actor_service_->Shutdown();
      actor_service_ = nullptr;
    }
  }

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
  ExpectPermissionGranted(captured_response, /*expected=*/true);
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
  ExpectPermissionGranted(captured_response, /*expected=*/false);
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
  ExpectPermissionGranted(future.Get(), /*expected=*/true);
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
  ExpectPermissionGranted(future.Get(), /*expected=*/true);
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
  ExpectPermissionGranted(captured_response, /*expected=*/false);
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
  ExpectPermissionGranted(captured_response, /*expected=*/true);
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
    ExpectPermissionGranted(future.Get(), /*expected=*/true);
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

  ShutdownActorService();

  std::move(continuation).Run();
  ASSERT_TRUE(future.IsReady());
  ExpectPermissionGranted(future.Get(), /*expected=*/true);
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
  ExpectPermissionGranted(captured_response, /*expected=*/false);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

// Verifies that destroying the handler after `Resolve()` transfers
// `PendingConfirmation` into the continuation, and dropping that continuation
// unrun cancels the callback (drop guard) before uninterrupting the task.
TEST_F(UserConfirmationYieldHandlerTest,
       DroppingResolveContinuationDropsCallbackBeforeUninterrupt) {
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

  base::OnceClosure continuation =
      handler->Resolve(MakeConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(continuation);

  // `Resolve()` moved ownership to `continuation`, so destroying `handler`
  // must leave both the drop guard and the task interruption intact.
  handler.reset();

  EXPECT_FALSE(drop_guard_ran);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(task->GetInterruptReason(),
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);

  // Dropping `continuation` without running it must trigger `drop_guard` while
  // the task is still interrupted, then release the interruption.
  continuation.Reset();

  EXPECT_TRUE(drop_guard_ran);
  EXPECT_FALSE(callback_invoked);
  EXPECT_EQ(state_during_drop_guard, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(reason_during_drop_guard,
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

TEST_F(UserConfirmationYieldHandlerTest,
       CancelAfterResolveBeforeContinuationDoesNotAffectPendingResolution) {
  ActorTask* task = CreateInterruptedTask();
  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      future;
  UserConfirmationYieldHandler handler(task->GetWeakPtr(),
                                       future.GetCallback());

  base::OnceClosure continuation =
      handler.Resolve(MakeConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(continuation);

  handler.Cancel();
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(task->GetInterruptReason(),
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);

  std::move(continuation).Run();
  ASSERT_TRUE(future.IsReady());
  ExpectPermissionGranted(future.Get(), /*expected=*/true);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

TEST_F(UserConfirmationYieldHandlerTest, ResolveAfterCancelReturnsNullClosure) {
  ActorTask* task = CreateInterruptedTask();
  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      future;
  UserConfirmationYieldHandler handler(task->GetWeakPtr(),
                                       future.GetCallback());

  handler.Cancel();
  ASSERT_TRUE(future.IsReady());
  ExpectPermissionGranted(future.Get(), /*expected=*/false);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);

  EXPECT_FALSE(
      handler.Resolve(MakeConfirmationRequest(/*permission_granted=*/true)));
}

// End-to-end coordinator check: mismatched resolution keeps the yield open and
// the task interrupted, while a valid retry delivers permission before
// uninterrupting and completes the in-flight act.
TEST_F(UserConfirmationYieldHandlerTest,
       IntegratesWithActuationYieldCoordinatorInvalidRetryThenResolve) {
  ActorTask* task = CreateInterruptedTask();
  const TaskId task_id = task->id();
  ActuationYieldCoordinator coordinator;

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  base::expected<ActuationYieldCoordinator::StartedAct,
                 ActuationYieldCoordinator::ActCallback>
      started = coordinator.TryStartAct(task_id, /*observation_config=*/nullptr,
                                        act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  webui::mojom::UserConfirmationDialogResponsePtr delivered_response;
  std::optional<ActorTask::State> state_in_callback;
  auto handler = std::make_unique<UserConfirmationYieldHandler>(
      task->GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr response) {
            state_in_callback = task->GetState();
            delivered_response = std::move(response);
            coordinator.CompleteAct(
                std::move(*started), [](const proto::ObservationConfig*) {
                  proto::PerformActionsResponse resp;
                  resp.set_status(proto::PerformActionsResponse::STATUS_OK);
                  return resp;
                });
          }));

  proto::UserYield yield;
  yield.mutable_user_confirmation()
      ->mutable_sensitive_site()
      ->set_navigation_origin("https://bank.example.com");
  ASSERT_TRUE(coordinator.BeginYield(
      task_id, *coordinator.GetActiveActGeneration(task_id), std::move(yield),
      base::Time::Now() + base::Minutes(30), std::move(handler)));
  ASSERT_TRUE(act_future.IsReady());
  ASSERT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
  const std::string yield_id = act_future.Get().user_yield().yield_id();

  // Mismatched `credential_selection` payload must fail with
  // `STATUS_INVALID_ANSWER` and leave the task waiting on user confirmation.
  base::test::TestFuture<proto::ResolveYieldResponse> invalid_future;
  proto::ResolveYieldRequest invalid_request;
  invalid_request.set_yield_id(yield_id);
  invalid_request.mutable_credential_selection()->set_denied(true);
  coordinator.ResolveYield(task_id, invalid_request,
                           invalid_future.GetCallback());
  ASSERT_TRUE(invalid_future.IsReady());
  EXPECT_EQ(invalid_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
  EXPECT_FALSE(delivered_response);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);

  // Valid retry must deliver `permission_granted = true` while still
  // interrupted, uninterrupt the task, and complete the act.
  base::test::TestFuture<proto::ResolveYieldResponse> valid_future;
  proto::ResolveYieldRequest valid_request =
      MakeConfirmationRequest(/*permission_granted=*/true);
  valid_request.set_yield_id(yield_id);
  coordinator.ResolveYield(task_id, valid_request, valid_future.GetCallback());
  ASSERT_TRUE(valid_future.IsReady());
  EXPECT_EQ(valid_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(valid_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_EQ(state_in_callback, ActorTask::State::kWaitingOnUser);
  ExpectPermissionGranted(delivered_response, /*expected=*/true);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

TEST_F(UserConfirmationYieldHandlerTest,
       FailWithNoSubscriberDeliversErrorBeforeUninterrupt) {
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

  handler.FailWithNoSubscriber();

  EXPECT_EQ(state_in_callback, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(reason_in_callback,
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  ExpectNoSubscriberError(captured_response);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

TEST(UserConfirmationYieldHandlerResponseTest,
     MakeNoSubscriberResponseReturnsExpectedError) {
  ExpectNoSubscriberError(
      UserConfirmationYieldHandler::MakeNoSubscriberResponse());
}

class UserConfirmationYieldHandlerMockTimeTest
    : public UserConfirmationYieldHandlerTest {
 protected:
  UserConfirmationYieldHandlerMockTimeTest()
      : UserConfirmationYieldHandlerTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

// Verifies that yield expiration in `ActuationYieldCoordinator` declines the
// confirmation before uninterrupting the task and frees the in-flight act slot.
TEST_F(UserConfirmationYieldHandlerMockTimeTest,
       IntegratesWithActuationYieldCoordinatorExpiryCancelsAndUninterrupts) {
  ActorTask* task = CreateInterruptedTask();
  const TaskId task_id = task->id();
  ActuationYieldCoordinator coordinator;

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  base::expected<ActuationYieldCoordinator::StartedAct,
                 ActuationYieldCoordinator::ActCallback>
      started = coordinator.TryStartAct(task_id, /*observation_config=*/nullptr,
                                        act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  webui::mojom::UserConfirmationDialogResponsePtr expired_response;
  std::optional<ActorTask::State> state_in_callback;
  auto handler = std::make_unique<UserConfirmationYieldHandler>(
      task->GetWeakPtr(),
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr response) {
            state_in_callback = task->GetState();
            expired_response = std::move(response);
            coordinator.CompleteAct(
                std::move(*started), [](const proto::ObservationConfig*) {
                  proto::PerformActionsResponse resp;
                  resp.set_status(
                      proto::PerformActionsResponse::STATUS_ACTION_FAILED);
                  return resp;
                });
          }));

  proto::UserYield yield;
  yield.mutable_user_confirmation()
      ->mutable_sensitive_site()
      ->set_navigation_origin("https://bank.example.com");
  ASSERT_TRUE(coordinator.BeginYield(
      task_id, *coordinator.GetActiveActGeneration(task_id), std::move(yield),
      base::Time::Now() + base::Minutes(30), std::move(handler)));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);

  // Advance past the 30-minute TTL to trigger coordinator expiry cancellation.
  task_environment_.FastForwardBy(base::Minutes(31));

  EXPECT_EQ(state_in_callback, ActorTask::State::kWaitingOnUser);
  ExpectPermissionGranted(expired_response, /*expected=*/false);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
  EXPECT_FALSE(coordinator.GetActiveActGeneration(task_id).has_value());

  // Verify the in-flight entry was released and a new act can start.
  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  base::expected<ActuationYieldCoordinator::StartedAct,
                 ActuationYieldCoordinator::ActCallback>
      next_started =
          coordinator.TryStartAct(task_id, /*observation_config=*/nullptr,
                                  next_act_future.GetCallback());
  EXPECT_TRUE(next_started.has_value());
}

}  // namespace
}  // namespace actor
