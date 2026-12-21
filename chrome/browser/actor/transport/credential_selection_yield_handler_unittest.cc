// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/credential_selection_yield_handler.h"

#include <memory>
#include <string>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/browser/actor/transport/credential_selection_payload.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/core/task_id.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

constexpr TaskId kTaskId(42);
constexpr char kAllowOnceChoiceId[] = "choice-once-1";
constexpr char kAllowAlwaysChoiceId[] = "choice-always-2";

base::flat_map<std::string, CredentialSelectionChoice> MakeSampleChoiceMap() {
  return {
      {kAllowOnceChoiceId,
       CredentialSelectionChoice{
           .credential_id = actor_login::Credential::Id(101),
           .permission_duration =
               webui::mojom::UserGrantedPermissionDuration::kOneTime}},
      {kAllowAlwaysChoiceId,
       CredentialSelectionChoice{
           .credential_id = actor_login::Credential::Id(202),
           .permission_duration =
               webui::mojom::UserGrantedPermissionDuration::kAlwaysAllow}},
  };
}

proto::ResolveYieldRequest MakeChoiceRequest(const std::string& choice_id) {
  proto::ResolveYieldRequest request;
  request.mutable_credential_selection()->set_denied(false);
  request.mutable_credential_selection()->set_opaque_choice_id(choice_id);
  return request;
}

proto::ResolveYieldRequest MakeDeniedRequest(
    const std::string& opaque_choice_id = "") {
  proto::ResolveYieldRequest request;
  request.mutable_credential_selection()->set_denied(true);
  if (!opaque_choice_id.empty()) {
    request.mutable_credential_selection()->set_opaque_choice_id(
        opaque_choice_id);
  }
  return request;
}

bool ResolveAndRun(CredentialSelectionYieldHandler& handler,
                   const proto::ResolveYieldRequest& request) {
  base::OnceClosure resume = handler.Resolve(request);
  if (!resume) {
    return false;
  }
  std::move(resume).Run();
  return true;
}

TEST(CredentialSelectionYieldHandlerTest, ResolvesAllowOnceChoice) {
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      future;
  CredentialSelectionYieldHandler handler(kTaskId, MakeSampleChoiceMap(),
                                          future.GetCallback());

  EXPECT_TRUE(ResolveAndRun(handler, MakeChoiceRequest(kAllowOnceChoiceId)));
  ASSERT_TRUE(future.IsReady());
  const webui::mojom::SelectCredentialDialogResponsePtr& response =
      future.Get();
  ASSERT_TRUE(response);
  EXPECT_EQ(response->task_id, kTaskId.value());
  EXPECT_FALSE(response->error_reason.has_value());
  EXPECT_EQ(response->selected_credential_id, 101);
  EXPECT_EQ(response->permission_duration,
            webui::mojom::UserGrantedPermissionDuration::kOneTime);
}

TEST(CredentialSelectionYieldHandlerTest, ResolvesAllowAlwaysChoice) {
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      future;
  CredentialSelectionYieldHandler handler(kTaskId, MakeSampleChoiceMap(),
                                          future.GetCallback());

  EXPECT_TRUE(ResolveAndRun(handler, MakeChoiceRequest(kAllowAlwaysChoiceId)));
  ASSERT_TRUE(future.IsReady());
  const webui::mojom::SelectCredentialDialogResponsePtr& response =
      future.Get();
  ASSERT_TRUE(response);
  EXPECT_EQ(response->task_id, kTaskId.value());
  EXPECT_FALSE(response->error_reason.has_value());
  EXPECT_EQ(response->selected_credential_id, 202);
  EXPECT_EQ(response->permission_duration,
            webui::mojom::UserGrantedPermissionDuration::kAlwaysAllow);
}

TEST(CredentialSelectionYieldHandlerTest, ResolvesDeniedWithEmptyChoiceId) {
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      future;
  CredentialSelectionYieldHandler handler(kTaskId, MakeSampleChoiceMap(),
                                          future.GetCallback());

  EXPECT_TRUE(ResolveAndRun(handler, MakeDeniedRequest()));
  ASSERT_TRUE(future.IsReady());
  const webui::mojom::SelectCredentialDialogResponsePtr& response =
      future.Get();
  ASSERT_TRUE(response);
  EXPECT_EQ(response->task_id, kTaskId.value());
  EXPECT_FALSE(response->error_reason.has_value());
  EXPECT_FALSE(response->selected_credential_id.has_value());
  EXPECT_FALSE(response->permission_duration.has_value());
}

TEST(CredentialSelectionYieldHandlerTest,
     ResolvesDeniedIgnoresNonEmptyChoiceId) {
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      future;
  CredentialSelectionYieldHandler handler(kTaskId, MakeSampleChoiceMap(),
                                          future.GetCallback());

  EXPECT_TRUE(ResolveAndRun(handler, MakeDeniedRequest(kAllowOnceChoiceId)));
  ASSERT_TRUE(future.IsReady());
  const webui::mojom::SelectCredentialDialogResponsePtr& response =
      future.Get();
  ASSERT_TRUE(response);
  EXPECT_EQ(response->task_id, kTaskId.value());
  EXPECT_FALSE(response->error_reason.has_value());
  EXPECT_FALSE(response->selected_credential_id.has_value());
  EXPECT_FALSE(response->permission_duration.has_value());
}

TEST(CredentialSelectionYieldHandlerTest,
     RejectsMissingCredentialSelectionResolutionAndAllowsRetry) {
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      future;
  CredentialSelectionYieldHandler handler(kTaskId, MakeSampleChoiceMap(),
                                          future.GetCallback());

  proto::ResolveYieldRequest empty_request;
  EXPECT_FALSE(ResolveAndRun(handler, empty_request));
  EXPECT_FALSE(future.IsReady());

  EXPECT_TRUE(ResolveAndRun(handler, MakeChoiceRequest(kAllowOnceChoiceId)));
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get()->selected_credential_id, 101);
}

TEST(CredentialSelectionYieldHandlerTest,
     RejectsEmptyChoiceIdEvenIfPresentInChoiceMap) {
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      future;
  base::flat_map<std::string, CredentialSelectionChoice> choice_map = {
      {"",
       CredentialSelectionChoice{
           .credential_id = actor_login::Credential::Id(999),
           .permission_duration =
               webui::mojom::UserGrantedPermissionDuration::kOneTime}},
  };
  CredentialSelectionYieldHandler handler(kTaskId, std::move(choice_map),
                                          future.GetCallback());

  EXPECT_FALSE(ResolveAndRun(handler, MakeChoiceRequest("")));
  EXPECT_FALSE(future.IsReady());
}

TEST(CredentialSelectionYieldHandlerTest,
     RejectsUnknownChoiceIdAndAllowsRetry) {
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      future;
  CredentialSelectionYieldHandler handler(kTaskId, MakeSampleChoiceMap(),
                                          future.GetCallback());

  EXPECT_FALSE(ResolveAndRun(handler, MakeChoiceRequest("unknown-choice")));
  EXPECT_FALSE(future.IsReady());

  EXPECT_TRUE(ResolveAndRun(handler, MakeChoiceRequest(kAllowAlwaysChoiceId)));
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get()->selected_credential_id, 202);
  EXPECT_EQ(future.Get()->permission_duration,
            webui::mojom::UserGrantedPermissionDuration::kAlwaysAllow);
}

TEST(CredentialSelectionYieldHandlerTest, CancelDeclinesOnce) {
  int call_count = 0;
  webui::mojom::SelectCredentialDialogResponsePtr received;
  CredentialSelectionYieldHandler handler(
      kTaskId, MakeSampleChoiceMap(),
      base::BindOnce(
          [](int* count, webui::mojom::SelectCredentialDialogResponsePtr* out,
             webui::mojom::SelectCredentialDialogResponsePtr response) {
            ++(*count);
            *out = std::move(response);
          },
          &call_count, &received));

  handler.Cancel();
  EXPECT_EQ(call_count, 1);
  ASSERT_TRUE(received);
  EXPECT_EQ(received->task_id, kTaskId.value());
  EXPECT_FALSE(received->error_reason.has_value());
  EXPECT_FALSE(received->selected_credential_id.has_value());
  EXPECT_FALSE(received->permission_duration.has_value());

  // Subsequent Cancel/Resolve calls are ignored once the callback has run.
  handler.Cancel();
  EXPECT_FALSE(ResolveAndRun(handler, MakeChoiceRequest(kAllowOnceChoiceId)));
  EXPECT_EQ(call_count, 1);
}

TEST(CredentialSelectionYieldHandlerTest,
     SecondResolveAndCancelAfterSuccessAreIgnored) {
  int call_count = 0;
  CredentialSelectionYieldHandler handler(
      kTaskId, MakeSampleChoiceMap(),
      base::BindOnce(
          [](int* count,
             webui::mojom::SelectCredentialDialogResponsePtr response) {
            ++(*count);
          },
          &call_count));

  EXPECT_TRUE(ResolveAndRun(handler, MakeChoiceRequest(kAllowOnceChoiceId)));
  EXPECT_EQ(call_count, 1);
  EXPECT_FALSE(ResolveAndRun(handler, MakeChoiceRequest(kAllowAlwaysChoiceId)));
  EXPECT_FALSE(ResolveAndRun(handler, MakeDeniedRequest()));
  handler.Cancel();
  EXPECT_EQ(call_count, 1);
}

TEST(CredentialSelectionYieldHandlerTest,
     DestructorDropsCallbackWithoutInvoking) {
  bool invoked = false;
  {
    CredentialSelectionYieldHandler handler(
        kTaskId, MakeSampleChoiceMap(),
        base::BindOnce(
            [](bool* flag,
               webui::mojom::SelectCredentialDialogResponsePtr response) {
              *flag = true;
            },
            &invoked));
  }
  EXPECT_FALSE(invoked);
}

TEST(CredentialSelectionYieldHandlerTest,
     ResolveDefersCallbackUntilContinuationRunsAfterHandlerDestroyed) {
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      future;
  auto handler = std::make_unique<CredentialSelectionYieldHandler>(
      kTaskId, MakeSampleChoiceMap(), future.GetCallback());

  base::OnceClosure resume =
      handler->Resolve(MakeChoiceRequest(kAllowOnceChoiceId));
  ASSERT_TRUE(resume);
  EXPECT_FALSE(future.IsReady());

  handler.reset();
  EXPECT_FALSE(future.IsReady());

  std::move(resume).Run();
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get()->selected_credential_id, 101);
}

TEST(CredentialSelectionYieldHandlerTest,
     IntegratesWithActuationYieldCoordinatorInvalidRetryThenResolve) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  ActuationYieldCoordinator coordinator;

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started = coordinator.TryStartAct(
      kTaskId, /*observation_config=*/nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  webui::mojom::SelectCredentialDialogResponsePtr delivered_response;
  auto handler = std::make_unique<CredentialSelectionYieldHandler>(
      kTaskId, MakeSampleChoiceMap(),
      base::BindOnce(
          [](ActuationYieldCoordinator* coord,
             ActuationYieldCoordinator::StartedAct token,
             webui::mojom::SelectCredentialDialogResponsePtr* out,
             webui::mojom::SelectCredentialDialogResponsePtr response) {
            *out = std::move(response);
            coord->CompleteAct(
                std::move(token), [](const proto::ObservationConfig*) {
                  proto::PerformActionsResponse resp;
                  resp.set_status(proto::PerformActionsResponse::STATUS_OK);
                  return resp;
                });
          },
          &coordinator, std::move(*started), &delivered_response));

  proto::UserYield yield;
  yield.mutable_credential_selection();
  ASSERT_TRUE(coordinator.BeginYield(
      kTaskId, *coordinator.GetActiveActGeneration(kTaskId), std::move(yield),
      base::Time::Now() + base::Minutes(30), std::move(handler)));
  ASSERT_TRUE(act_future.IsReady());
  ASSERT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
  const std::string yield_id = act_future.Get().user_yield().yield_id();

  // First attempt with unknown UUID -> STATUS_INVALID_ANSWER.
  base::test::TestFuture<proto::ResolveYieldResponse> invalid_future;
  proto::ResolveYieldRequest invalid_request =
      MakeChoiceRequest("not-a-valid-choice");
  invalid_request.set_yield_id(yield_id);
  coordinator.ResolveYield(kTaskId, invalid_request,
                           invalid_future.GetCallback());
  ASSERT_TRUE(invalid_future.IsReady());
  EXPECT_EQ(invalid_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
  EXPECT_FALSE(delivered_response);

  // Second attempt with valid UUID -> STATUS_OK and credential delivered.
  base::test::TestFuture<proto::ResolveYieldResponse> valid_future;
  proto::ResolveYieldRequest valid_request =
      MakeChoiceRequest(kAllowOnceChoiceId);
  valid_request.set_yield_id(yield_id);
  coordinator.ResolveYield(kTaskId, valid_request, valid_future.GetCallback());
  ASSERT_TRUE(valid_future.IsReady());
  EXPECT_EQ(valid_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  ASSERT_TRUE(delivered_response);
  EXPECT_EQ(delivered_response->selected_credential_id, 101);
  EXPECT_EQ(delivered_response->permission_duration,
            webui::mojom::UserGrantedPermissionDuration::kOneTime);
}

TEST(CredentialSelectionYieldHandlerTest,
     IntegratesWithActuationYieldCoordinatorExpiryReleasesInFlightAct) {
  base::test::SingleThreadTaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  ActuationYieldCoordinator coordinator;

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started = coordinator.TryStartAct(
      kTaskId, /*observation_config=*/nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  webui::mojom::SelectCredentialDialogResponsePtr expired_response;
  auto handler = std::make_unique<CredentialSelectionYieldHandler>(
      kTaskId, MakeSampleChoiceMap(),
      base::BindOnce(
          [](ActuationYieldCoordinator* coord,
             ActuationYieldCoordinator::StartedAct token,
             webui::mojom::SelectCredentialDialogResponsePtr* out,
             webui::mojom::SelectCredentialDialogResponsePtr response) {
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

  proto::UserYield yield;
  yield.mutable_credential_selection();
  ASSERT_TRUE(coordinator.BeginYield(
      kTaskId, *coordinator.GetActiveActGeneration(kTaskId), std::move(yield),
      base::Time::Now() + base::Minutes(30), std::move(handler)));
  ASSERT_TRUE(act_future.IsReady());

  task_environment.FastForwardBy(base::Minutes(31));
  ASSERT_TRUE(expired_response);
  EXPECT_EQ(expired_response->task_id, kTaskId.value());
  EXPECT_FALSE(expired_response->selected_credential_id.has_value());
  EXPECT_FALSE(expired_response->permission_duration.has_value());
  EXPECT_FALSE(coordinator.GetActiveActGeneration(kTaskId).has_value());

  // Verify the in-flight entry was released and a new act can start.
  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  auto next_started = coordinator.TryStartAct(
      kTaskId, /*observation_config=*/nullptr, next_act_future.GetCallback());
  EXPECT_TRUE(next_started.has_value());
}

}  // namespace
}  // namespace actor
