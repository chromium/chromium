// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/navigation_confirmation_yield_handler.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_task_delegate.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/core/task_id.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

constexpr TaskId kTaskId(42);

void ExpectPermissionGranted(
    const webui::mojom::NavigationConfirmationResponsePtr& response,
    bool expected) {
  ASSERT_TRUE(response);
  ASSERT_TRUE(response->result);
  ASSERT_TRUE(response->result->is_permission_granted());
  EXPECT_EQ(response->result->get_permission_granted(), expected);
}

void ExpectNoSubscriberError(
    const webui::mojom::NavigationConfirmationResponsePtr& response) {
  ASSERT_TRUE(response);
  ASSERT_TRUE(response->result);
  ASSERT_TRUE(response->result->is_error_reason());
  EXPECT_EQ(response->result->get_error_reason(),
            webui::mojom::ConfirmationRequestErrorReason::
                kRequestPromiseNoSubscriber);
}

proto::ResolveYieldRequest MakeNavigationConfirmationRequest(
    bool permission_granted) {
  proto::ResolveYieldRequest request;
  request.mutable_navigation_confirmation()->set_permission_granted(
      permission_granted);
  return request;
}

ActorTaskDelegate::NavigationConfirmationCallback MakeDropGuardCallback(
    bool* callback_invoked,
    bool* drop_guard_ran) {
  base::ScopedClosureRunner drop_guard(
      base::BindOnce([](bool* ran) { *ran = true; }, drop_guard_ran));
  return base::BindOnce(
      [](bool* invoked, base::ScopedClosureRunner /*guard*/,
         webui::mojom::NavigationConfirmationResponsePtr) { *invoked = true; },
      callback_invoked, std::move(drop_guard));
}

class NavigationConfirmationYieldHandlerPermissionTest
    : public testing::TestWithParam<bool> {};

TEST_P(NavigationConfirmationYieldHandlerPermissionTest, ResolvesPermission) {
  const bool permission_granted = GetParam();
  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      future;
  NavigationConfirmationYieldHandler handler(future.GetCallback());

  base::OnceClosure continuation =
      handler.Resolve(MakeNavigationConfirmationRequest(permission_granted));
  ASSERT_TRUE(continuation);
  EXPECT_FALSE(future.IsReady());

  std::move(continuation).Run();
  ASSERT_TRUE(future.IsReady());
  ExpectPermissionGranted(future.Get(), /*expected=*/permission_granted);
}

INSTANTIATE_TEST_SUITE_P(All,
                         NavigationConfirmationYieldHandlerPermissionTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "PermissionGranted"
                                             : "PermissionDenied";
                         });

TEST(NavigationConfirmationYieldHandlerTest,
     RejectsUnsetOrMismatchedResolutionAndLeavesYieldActive) {
  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      future;
  NavigationConfirmationYieldHandler handler(future.GetCallback());

  proto::ResolveYieldRequest unset_request;
  EXPECT_FALSE(handler.Resolve(unset_request));
  EXPECT_FALSE(future.IsReady());

  proto::ResolveYieldRequest credential_request;
  credential_request.mutable_credential_selection()->set_denied(true);
  EXPECT_FALSE(handler.Resolve(credential_request));
  EXPECT_FALSE(future.IsReady());

  proto::ResolveYieldRequest user_confirmation_request;
  user_confirmation_request.mutable_user_confirmation()->set_permission_granted(
      true);
  EXPECT_FALSE(handler.Resolve(user_confirmation_request));
  EXPECT_FALSE(future.IsReady());

  base::OnceClosure continuation = handler.Resolve(
      MakeNavigationConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(continuation);
  std::move(continuation).Run();

  ASSERT_TRUE(future.IsReady());
  ExpectPermissionGranted(future.Get(), /*expected=*/true);
}

TEST(NavigationConfirmationYieldHandlerTest,
     SecondResolveAfterAcceptedReturnsNull) {
  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      future;
  NavigationConfirmationYieldHandler handler(future.GetCallback());

  base::OnceClosure first = handler.Resolve(
      MakeNavigationConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(first);
  EXPECT_FALSE(handler.Resolve(
      MakeNavigationConfirmationRequest(/*permission_granted=*/false)));

  std::move(first).Run();
  ASSERT_TRUE(future.IsReady());
  ExpectPermissionGranted(future.Get(), /*expected=*/true);
}

TEST(NavigationConfirmationYieldHandlerTest,
     ResolveDefersCallbackUntilContinuationRunsAfterHandlerDestroyed) {
  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      future;
  auto handler = std::make_unique<NavigationConfirmationYieldHandler>(
      future.GetCallback());

  base::OnceClosure continuation = handler->Resolve(
      MakeNavigationConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(continuation);
  EXPECT_FALSE(future.IsReady());

  handler.reset();
  EXPECT_FALSE(future.IsReady());

  std::move(continuation).Run();
  ASSERT_TRUE(future.IsReady());
  ExpectPermissionGranted(future.Get(), /*expected=*/true);
}

TEST(NavigationConfirmationYieldHandlerTest,
     DroppingResolveContinuationDropsCallbackWithoutRunningIt) {
  bool callback_invoked = false;
  bool drop_guard_ran = false;
  auto handler = std::make_unique<NavigationConfirmationYieldHandler>(
      MakeDropGuardCallback(&callback_invoked, &drop_guard_ran));

  base::OnceClosure continuation = handler->Resolve(
      MakeNavigationConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(continuation);

  handler.reset();
  EXPECT_FALSE(drop_guard_ran);
  EXPECT_FALSE(callback_invoked);

  continuation.Reset();
  EXPECT_TRUE(drop_guard_ran);
  EXPECT_FALSE(callback_invoked);
}

TEST(NavigationConfirmationYieldHandlerTest,
     CancelAfterResolveBeforeContinuationDoesNotAffectPendingResolution) {
  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      future;
  NavigationConfirmationYieldHandler handler(future.GetCallback());

  base::OnceClosure continuation = handler.Resolve(
      MakeNavigationConfirmationRequest(/*permission_granted=*/true));
  ASSERT_TRUE(continuation);

  handler.Cancel();
  EXPECT_FALSE(future.IsReady());

  std::move(continuation).Run();
  ASSERT_TRUE(future.IsReady());
  ExpectPermissionGranted(future.Get(), /*expected=*/true);
}

TEST(NavigationConfirmationYieldHandlerTest,
     CancelDeliversNoSubscriberErrorAndIsIdempotent) {
  int call_count = 0;
  webui::mojom::NavigationConfirmationResponsePtr captured_response;
  NavigationConfirmationYieldHandler handler(base::BindLambdaForTesting(
      [&](webui::mojom::NavigationConfirmationResponsePtr response) {
        ++call_count;
        captured_response = std::move(response);
      }));

  handler.Cancel();
  handler.Cancel();

  EXPECT_EQ(call_count, 1);
  ExpectNoSubscriberError(captured_response);
  EXPECT_FALSE(handler.Resolve(
      MakeNavigationConfirmationRequest(/*permission_granted=*/true)));
}

TEST(NavigationConfirmationYieldHandlerTest,
     CancelWhenCallbackDestroysHandler) {
  webui::mojom::NavigationConfirmationResponsePtr captured_response;
  std::unique_ptr<NavigationConfirmationYieldHandler> handler;
  handler = std::make_unique<NavigationConfirmationYieldHandler>(
      base::BindLambdaForTesting(
          [&](webui::mojom::NavigationConfirmationResponsePtr response) {
            captured_response = std::move(response);
            handler.reset();
          }));

  handler->Cancel();

  EXPECT_EQ(handler, nullptr);
  ExpectNoSubscriberError(captured_response);
}

TEST(NavigationConfirmationYieldHandlerTest,
     DestructionWithoutResolveOrCancelDropsCallbackWithoutRunningIt) {
  bool callback_invoked = false;
  bool drop_guard_ran = false;
  auto handler = std::make_unique<NavigationConfirmationYieldHandler>(
      MakeDropGuardCallback(&callback_invoked, &drop_guard_ran));

  EXPECT_FALSE(drop_guard_ran);
  handler.reset();

  EXPECT_TRUE(drop_guard_ran);
  EXPECT_FALSE(callback_invoked);
}

TEST(NavigationConfirmationYieldHandlerTest,
     CoordinatorInvalidAnswerRetriesUntilAccepted) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  ActuationYieldCoordinator coordinator;

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started = coordinator.TryStartAct(
      kTaskId, /*observation_config=*/nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  webui::mojom::NavigationConfirmationResponsePtr delivered_response;
  auto handler =
      std::make_unique<NavigationConfirmationYieldHandler>(base::BindOnce(
          [](ActuationYieldCoordinator* coord,
             ActuationYieldCoordinator::StartedAct token,
             webui::mojom::NavigationConfirmationResponsePtr* out,
             webui::mojom::NavigationConfirmationResponsePtr response) {
            *out = std::move(response);
            coord->CompleteAct(
                std::move(token), [](const proto::ObservationConfig*) {
                  proto::PerformActionsResponse resp;
                  resp.set_status(proto::PerformActionsResponse::STATUS_OK);
                  return resp;
                });
          },
          &coordinator, std::move(*started), &delivered_response));

  proto::AgentYield yield;
  yield.mutable_navigation_confirmation()->set_navigation_origin(
      "https://example.com");
  ASSERT_TRUE(coordinator.BeginYield(
      kTaskId, *coordinator.GetActiveActGeneration(kTaskId), std::move(yield),
      base::Time::Now() + base::Minutes(5), std::move(handler)));
  ASSERT_TRUE(act_future.IsReady());
  ASSERT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_AGENT);
  const std::string yield_id = act_future.Get().agent_yield().yield_id();

  // Mismatched resolution kind -> STATUS_INVALID_ANSWER, yield remains active.
  base::test::TestFuture<proto::ResolveYieldResponse> invalid_future;
  proto::ResolveYieldRequest invalid_request;
  invalid_request.set_yield_id(yield_id);
  invalid_request.mutable_user_confirmation()->set_permission_granted(true);
  coordinator.ResolveYield(kTaskId, invalid_request,
                           invalid_future.GetCallback());
  ASSERT_TRUE(invalid_future.IsReady());
  EXPECT_EQ(invalid_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
  EXPECT_FALSE(delivered_response);

  // Valid NavigationConfirmationResolution -> STATUS_OK and response delivered.
  base::test::TestFuture<proto::ResolveYieldResponse> valid_future;
  proto::ResolveYieldRequest valid_request =
      MakeNavigationConfirmationRequest(/*permission_granted=*/true);
  valid_request.set_yield_id(yield_id);
  coordinator.ResolveYield(kTaskId, valid_request, valid_future.GetCallback());
  ASSERT_TRUE(valid_future.IsReady());
  EXPECT_EQ(valid_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(valid_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  ExpectPermissionGranted(delivered_response, /*expected=*/true);
}

TEST(NavigationConfirmationYieldHandlerTest,
     CoordinatorExpiryDeliversNoSubscriberAndReleasesInFlightAct) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  ActuationYieldCoordinator coordinator;

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started = coordinator.TryStartAct(
      kTaskId, /*observation_config=*/nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  webui::mojom::NavigationConfirmationResponsePtr expired_response;
  auto handler =
      std::make_unique<NavigationConfirmationYieldHandler>(base::BindOnce(
          [](ActuationYieldCoordinator* coord,
             ActuationYieldCoordinator::StartedAct token,
             webui::mojom::NavigationConfirmationResponsePtr* out,
             webui::mojom::NavigationConfirmationResponsePtr response) {
            *out = std::move(response);
            coord->CompleteAct(
                std::move(token), [](const proto::ObservationConfig*) {
                  proto::PerformActionsResponse resp;
                  resp.set_status(
                      proto::PerformActionsResponse::STATUS_ACTION_FAILED);
                  return resp;
                });
          },
          &coordinator, std::move(*started), &expired_response));

  proto::AgentYield yield;
  yield.mutable_navigation_confirmation()->set_navigation_origin(
      "https://example.com");
  ASSERT_TRUE(coordinator.BeginYield(
      kTaskId, *coordinator.GetActiveActGeneration(kTaskId), std::move(yield),
      base::Time::Now() + base::Minutes(5), std::move(handler)));
  ASSERT_TRUE(act_future.IsReady());

  task_environment.FastForwardBy(base::Minutes(6));
  ExpectNoSubscriberError(expired_response);
  EXPECT_FALSE(coordinator.GetActiveActGeneration(kTaskId).has_value());

  // Verify the in-flight entry was released and a new act can start.
  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  auto next_started = coordinator.TryStartAct(
      kTaskId, /*observation_config=*/nullptr, next_act_future.GetCallback());
  EXPECT_TRUE(next_started.has_value());
}

TEST(NavigationConfirmationYieldHandlerTest,
     CoordinatorInvalidateDropsCallbackWithoutRunningIt) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  ActuationYieldCoordinator coordinator;

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started = coordinator.TryStartAct(
      kTaskId, /*observation_config=*/nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  bool callback_invoked = false;
  bool drop_guard_ran = false;
  auto handler = std::make_unique<NavigationConfirmationYieldHandler>(
      MakeDropGuardCallback(&callback_invoked, &drop_guard_ran));

  proto::AgentYield yield;
  yield.mutable_navigation_confirmation()->set_navigation_origin(
      "https://example.com");
  ASSERT_TRUE(coordinator.BeginYield(
      kTaskId, *coordinator.GetActiveActGeneration(kTaskId), std::move(yield),
      base::Time::Now() + base::Minutes(5), std::move(handler)));
  ASSERT_TRUE(act_future.IsReady());
  const std::string yield_id = act_future.Get().agent_yield().yield_id();

  coordinator.InvalidatePendingYield(kTaskId);
  EXPECT_TRUE(drop_guard_ran);
  EXPECT_FALSE(callback_invoked);

  proto::ResolveYieldRequest resolve_request =
      MakeNavigationConfirmationRequest(/*permission_granted=*/true);
  resolve_request.set_yield_id(yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator.ResolveYield(kTaskId, resolve_request,
                           resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);

  coordinator.CompleteAct(
      std::move(*started), [](const proto::ObservationConfig*) {
        proto::PerformActionsResponse resp;
        resp.set_status(proto::PerformActionsResponse::STATUS_OK);
        return resp;
      });
}

}  // namespace
}  // namespace actor
