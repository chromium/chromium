// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/browser_actuator_actor_task_delegate.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/uuid.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/autofill_selection_dialog_event_handler.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/actor/transport/proto/credential_selection_picker.pb.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/sync/base/features.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/mock_tab_context_sync_service.h"
#include "components/sync_tab_context/upload_outcome.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {
namespace {

class BrowserActuatorActorTaskDelegateTest : public testing::Test {
 public:
  explicit BrowserActuatorActorTaskDelegateTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT,
      base::test::ScopedFeatureList feature_list = {})
      : feature_list_(std::move(feature_list)),
        task_environment_(time_source),
        profile_(TestingProfile::Builder().Build()),
        actor_service_(ActorKeyedService::Get(profile_.get())),
        enterprise_policy_checker_(profile_.get()),
        delegate_(std::make_unique<BrowserActuatorActorTaskDelegate>(
            actor_service_,
            &yield_coordinator_)) {}
  ~BrowserActuatorActorTaskDelegateTest() override = default;

  void TearDown() override {
    delegate_.reset();
    actor_service_->Shutdown();
  }

  TaskId CreateTaskAndRecordStateChanges() {
    recorded_stopped_reason_.reset();
    recorded_state_.reset();
    task_state_subscription_ =
        actor_service_->AddTaskStateChangedCallback(base::BindRepeating(
            &BrowserActuatorActorTaskDelegateTest::OnTaskStateChanged,
            base::Unretained(this)));
    ActorTaskOptions options;
    options.delegate = delegate_->GetWeakPtr();
    return actor_service_->CreateTaskWithOptionsForTesting(
        TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator),
        &enterprise_policy_checker_, std::move(options));
  }

  void ExpectTaskStoppedWithChromeFailure() {
    EXPECT_EQ(recorded_stopped_reason_,
              ActorTask::StoppedReason::kChromeFailure);
    EXPECT_EQ(recorded_state_, ActorTask::State::kFailed);
  }

 protected:
  // Must be initialized before `task_environment_` starts thread-pool threads.
  // Default-constructed (uninitialized) unless a subclass passes overrides.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<ActorKeyedService> actor_service_;
  ActorEnterprisePolicyChecker enterprise_policy_checker_;
  ActuationYieldCoordinator yield_coordinator_;
  std::unique_ptr<BrowserActuatorActorTaskDelegate> delegate_;

 private:
  void OnTaskStateChanged(ActorTask& task) {
    recorded_stopped_reason_ = task.stopped_reason();
    recorded_state_ = task.GetState();
  }

  base::CallbackListSubscription task_state_subscription_;
  std::optional<ActorTask::StoppedReason> recorded_stopped_reason_;
  std::optional<ActorTask::State> recorded_state_;
};

// The dialog requests below cannot be served over transport yet (or, for
// credential selection, when no `TabContextItemUploader` is provided). Each one
// must stop the task with `kChromeFailure`, so the task fails instead of
// hanging, and still run its callback with a decline response. Both are
// posted, so the requesting tool is never re-entered.

// The task is stopped before the decline response runs, so the cancelled tool
// never acts on the response.
TEST_F(BrowserActuatorActorTaskDelegateTest,
       DialogRequestStopsTaskBeforeResponding) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<bool> task_stopped_when_responding;

  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://example.com")),
      /*for_blocklisted_origin=*/false,
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr) {
            task_stopped_when_responding.SetValue(
                !actor_service_->GetTask(task_id));
          }));

  EXPECT_TRUE(task_stopped_when_responding.Get());
  ExpectTaskStoppedWithChromeFailure();
}

TEST_F(BrowserActuatorActorTaskDelegateTest,
       CredentialSelectionDialogDeclinesAndStopsTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::HistogramTester histograms;
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      future;

  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, std::vector<actor_login::Credential>(1),
      future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  ASSERT_TRUE(future.Wait());
  webui::mojom::SelectCredentialDialogResponsePtr response = future.Take();
  ASSERT_TRUE(response);
  EXPECT_EQ(response->task_id, task_id.value());
  EXPECT_FALSE(response->selected_credential_id.has_value());
  histograms.ExpectUniqueSample(
      "Actor.Transport.UnsupportedDialogRequest",
      UnsupportedTransportDialogRequest::kCredentialSelection, 1);
  ExpectTaskStoppedWithChromeFailure();
}

TEST_F(BrowserActuatorActorTaskDelegateTest,
       UserConfirmationDialogDeclinesAndStopsTask) {
  for (bool for_blocklisted_origin : {false, true}) {
    SCOPED_TRACE(for_blocklisted_origin);
    TaskId task_id = CreateTaskAndRecordStateChanges();
    base::HistogramTester histograms;
    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        future;

    delegate_->RequestToShowUserConfirmationDialog(
        task_id, url::Origin::Create(GURL("https://example.com")),
        for_blocklisted_origin, future.GetCallback());
    EXPECT_FALSE(future.IsReady());

    ASSERT_TRUE(future.Wait());
    webui::mojom::UserConfirmationDialogResponsePtr response = future.Take();
    ASSERT_TRUE(response);
    ASSERT_TRUE(response->result->is_error_reason());
    EXPECT_EQ(response->result->get_error_reason(),
              webui::mojom::ConfirmationRequestErrorReason::
                  kRequestPromiseNoSubscriber);
    histograms.ExpectUniqueSample(
        "Actor.Transport.UnsupportedDialogRequest",
        UnsupportedTransportDialogRequest::kUserConfirmation, 1);
    ExpectTaskStoppedWithChromeFailure();
  }
}

// Navigation confirmation is temporarily auto-approved so navigations can
// complete: the callback gets permission granted and the task keeps running.
TEST_F(BrowserActuatorActorTaskDelegateTest,
       ConfirmNavigationAutoApprovesWithoutStoppingTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::HistogramTester histograms;
  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      future;

  delegate_->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://example.com")),
      future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  ASSERT_TRUE(future.Wait());
  webui::mojom::NavigationConfirmationResponsePtr response = future.Take();
  ASSERT_TRUE(response);
  ASSERT_TRUE(response->result->is_permission_granted());
  EXPECT_TRUE(response->result->get_permission_granted());
  histograms.ExpectTotalCount("Actor.Transport.UnsupportedDialogRequest", 0);
  EXPECT_TRUE(actor_service_->GetTask(task_id));
}

TEST_F(BrowserActuatorActorTaskDelegateTest,
       AutofillSuggestionsDialogDeclinesAndStopsTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::HistogramTester histograms;
  base::test::TestFuture<
      webui::mojom::SelectAutofillSuggestionsDialogResponsePtr>
      future;

  delegate_->RequestToShowAutofillSuggestionsDialog(
      task_id, std::vector<autofill::ActorFormFillingRequest>(1),
      /*event_handler=*/nullptr, future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  ASSERT_TRUE(future.Wait());
  webui::mojom::SelectAutofillSuggestionsDialogResponsePtr response =
      future.Take();
  ASSERT_TRUE(response);
  EXPECT_EQ(response->task_id, task_id.value());
  ASSERT_TRUE(response->result->is_error_reason());
  EXPECT_EQ(response->result->get_error_reason(),
            webui::mojom::SelectAutofillSuggestionsDialogErrorReason::
                kDialogPromiseNoSubscriber);
  histograms.ExpectUniqueSample(
      "Actor.Transport.UnsupportedDialogRequest",
      UnsupportedTransportDialogRequest::kAutofillSuggestions, 1);
  ExpectTaskStoppedWithChromeFailure();
}

TEST_F(BrowserActuatorActorTaskDelegateTest,
       GmailOtpOptInDialogDeclinesAndStopsTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::HistogramTester histograms;
  base::test::TestFuture<webui::mojom::GmailOtpOptInResultPtr> future;

  delegate_->RequestToShowGmailOtpOptInDialog(task_id, future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  ASSERT_TRUE(future.Wait());
  webui::mojom::GmailOtpOptInResultPtr result = future.Take();
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->is_error_reason());
  EXPECT_EQ(result->get_error_reason(),
            webui::mojom::GmailOtpErrorReason::kRequestPromiseNoSubscriber);
  histograms.ExpectUniqueSample(
      "Actor.Transport.UnsupportedDialogRequest",
      UnsupportedTransportDialogRequest::kGmailOtpOptIn, 1);
  ExpectTaskStoppedWithChromeFailure();
}

TEST_F(BrowserActuatorActorTaskDelegateTest,
       GmailOtpConfirmationDialogDeclinesAndStopsTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::HistogramTester histograms;
  base::test::TestFuture<webui::mojom::GmailOtpConfirmationResultPtr> future;

  delegate_->RequestToShowGmailOtpConfirmationDialog(
      task_id, /*verification_code=*/"123456",
      /*sender_address=*/"sender@example.com", future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  ASSERT_TRUE(future.Wait());
  webui::mojom::GmailOtpConfirmationResultPtr result = future.Take();
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->is_error_reason());
  EXPECT_EQ(result->get_error_reason(),
            webui::mojom::GmailOtpErrorReason::kRequestPromiseNoSubscriber);
  histograms.ExpectUniqueSample(
      "Actor.Transport.UnsupportedDialogRequest",
      UnsupportedTransportDialogRequest::kGmailOtpConfirmation, 1);
  ExpectTaskStoppedWithChromeFailure();
}

TEST_F(BrowserActuatorActorTaskDelegateTest,
       DidToolValidationPostsOkResultAsynchronously) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  WaitToolRequest request(base::Milliseconds(0));
  base::test::TestFuture<mojom::ActionResultPtr> future;

  delegate_->DidToolValidation(task_id, request, future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(IsOk(*future.Get()));
}

// Matches prior ActorKeyedServiceAdapter lifetime semantics: destroying the
// delegate cancels posted `StopTaskAndRespond()` closures via weak pointer so
// neither the callback nor `StopTask()` runs after teardown.
TEST_F(BrowserActuatorActorTaskDelegateTest,
       DestructionCancelsPendingUnsupportedRequestStopTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  bool callback_invoked = false;
  base::test::TestFuture<void> callback_destroyed;

  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://example.com")),
      /*for_blocklisted_origin=*/false,
      base::BindOnce(
          [](bool* invoked, base::ScopedClosureRunner,
             webui::mojom::UserConfirmationDialogResponsePtr) {
            *invoked = true;
          },
          base::Unretained(&callback_invoked),
          base::ScopedClosureRunner(callback_destroyed.GetCallback())));
  EXPECT_FALSE(callback_destroyed.IsReady());

  base::WeakPtr<ActorTaskDelegate> weak_delegate = delegate_->GetWeakPtr();
  delegate_.reset();
  EXPECT_FALSE(weak_delegate);

  ASSERT_TRUE(callback_destroyed.Wait());
  EXPECT_FALSE(callback_invoked);
  EXPECT_TRUE(actor_service_->GetTask(task_id));
}

// The task is stopped before `respond` runs, so a callback that destroys the
// delegate doesn't crash and the task still fails.
TEST_F(BrowserActuatorActorTaskDelegateTest,
       RespondDestroyingDelegateDoesNotCrash) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<void> callback_ran;

  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://example.com")),
      /*for_blocklisted_origin=*/false,
      base::BindOnce(
          [](std::unique_ptr<BrowserActuatorActorTaskDelegate>* delegate,
             base::OnceClosure done,
             webui::mojom::UserConfirmationDialogResponsePtr) {
            delegate->reset();
            std::move(done).Run();
          },
          base::Unretained(&delegate_), callback_ran.GetCallback()));

  ASSERT_TRUE(callback_ran.Wait());
  EXPECT_EQ(delegate_, nullptr);
  ExpectTaskStoppedWithChromeFailure();
}

// `StopTaskAndRespond()` stops the task before running `respond`, so the
// delegate can be destroyed while the task stops. `respond` must still run
// without the delegate.
TEST_F(BrowserActuatorActorTaskDelegateTest,
       DelegateDestroyedDuringStopTaskStillResponds) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::CallbackListSubscription destroy_delegate_on_stop =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](ActorTask& task) {
            if (task.id() == task_id && task.IsCompleted()) {
              delegate_.reset();
            }
          }));
  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      future;

  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://example.com")),
      /*for_blocklisted_origin=*/false, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(delegate_, nullptr);
  EXPECT_TRUE(future.Get());
  ExpectTaskStoppedWithChromeFailure();
}

class BrowserActuatorActorTaskDelegateCredentialSelectionTest
    : public BrowserActuatorActorTaskDelegateTest {
 public:
  explicit BrowserActuatorActorTaskDelegateCredentialSelectionTest(
      base::test::ScopedFeatureList feature_list = MakeEnabledFeatures())
      : BrowserActuatorActorTaskDelegateTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            std::move(feature_list)) {
    EXPECT_CALL(mock_sync_service_, GetTrackedGaiaId())
        .WillRepeatedly([this]() { return tracked_gaia_id_; });
    uploader_ = std::make_unique<TabContextItemUploader>(&mock_sync_service_);
    delegate_ = std::make_unique<BrowserActuatorActorTaskDelegate>(
        actor_service_, &yield_coordinator_, uploader_.get());
  }

  void TearDown() override {
    delegate_.reset();
    uploader_.reset();
    BrowserActuatorActorTaskDelegateTest::TearDown();
  }

 protected:
  static base::test::ScopedFeatureList MakeEnabledFeatures() {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(syncer::kSyncEncryptedTabContext);
    return features;
  }

  static std::vector<actor_login::Credential> MakeSampleCredentials() {
    const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
    actor_login::Credential first;
    first.id = actor_login::Credential::Id(101);
    first.username = u"alice@example.com";
    first.source_site_or_app = u"example.com";
    first.request_origin = origin;
    first.type = actor_login::CredentialType::kPassword;

    actor_login::Credential second;
    second.id = actor_login::Credential::Id(202);
    second.username = u"bob@example.com";
    second.source_site_or_app = u"example.com";
    second.request_origin = origin;
    second.type = actor_login::CredentialType::kPassword;
    return {first, second};
  }

  ActuationYieldCoordinator::StartedAct StartInFlightAct(
      TaskId task_id,
      base::test::TestFuture<proto::PerformActionsResponse>& act_future) {
    auto started = yield_coordinator_.TryStartAct(
        task_id, /*observation_config=*/nullptr, act_future.GetCallback());
    CHECK(started.has_value());
    return std::move(*started);
  }

  void CompleteOkAct(ActuationYieldCoordinator::StartedAct started_act) {
    yield_coordinator_.CompleteAct(
        std::move(started_act), [](const proto::ObservationConfig*) {
          proto::PerformActionsResponse response;
          response.set_status(proto::PerformActionsResponse::STATUS_OK);
          return response;
        });
  }

  GaiaId tracked_gaia_id_{"test-gaia-id"};
  testing::StrictMock<sync_tab_context::MockTabContextSyncService>
      mock_sync_service_;
  std::unique_ptr<TabContextItemUploader> uploader_;
};

class BrowserActuatorActorTaskDelegateCredentialSelectionKillswitchOffTest
    : public BrowserActuatorActorTaskDelegateCredentialSelectionTest {
 public:
  BrowserActuatorActorTaskDelegateCredentialSelectionKillswitchOffTest()
      : BrowserActuatorActorTaskDelegateCredentialSelectionTest(
            MakeFeatures()) {}

 private:
  static base::test::ScopedFeatureList MakeFeatures() {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{syncer::kSyncEncryptedTabContext},
        /*disabled_features=*/{kActorTransportCredentialSelectionYield});
    return features;
  }
};

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionKillswitchOffTest,
       KillswitchDisabledDeclinesAndStopsTaskWithoutCreatingContainer) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  // StrictMock verifies `CreateContainer()` is never called.
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      dialog_future.GetCallback());
  EXPECT_FALSE(dialog_future.IsReady());

  ASSERT_TRUE(dialog_future.Wait());
  EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
  ExpectTaskStoppedWithChromeFailure();
  EXPECT_EQ(actor_service_->GetTask(task_id), nullptr);
}

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionTest,
       TrustedVaultAllowOnceYieldsAndResolvesWithRetryOnInvalidChoice) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  const sync_tab_context::ContainerId container_id(
      base::Uuid::GenerateRandomV4());
  std::string uploaded_item_id;
  std::string uploaded_bytes;
  base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_cb;

  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(container_id));
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string& item_id,
              std::string payload,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            uploaded_item_id = item_id;
            uploaded_bytes = std::move(payload);
            upload_cb = std::move(cb);
          });

  const base::Time request_time = base::Time::Now();
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      dialog_future.GetCallback());
  ASSERT_TRUE(upload_cb);
  EXPECT_FALSE(act_future.IsReady());

  // Complete upload -> Act() yields with TabContextItemRef and 24h expiry.
  std::move(upload_cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
  ASSERT_TRUE(act_future.Wait());
  const proto::PerformActionsResponse& act_response = act_future.Get();
  EXPECT_EQ(act_response.status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
  ASSERT_TRUE(act_response.has_user_yield());
  ASSERT_TRUE(act_response.user_yield().has_credential_selection());

  const proto::TabContextItemRef& ref =
      act_response.user_yield().credential_selection().tab_context_item();
  EXPECT_EQ(ref.encryption_scheme(),
            proto::TabContextItemRef::ENCRYPTION_SCHEME_TAB_CONTEXT);
  EXPECT_EQ(ref.container_id(), container_id.value().AsLowercaseString());
  EXPECT_EQ(ref.item_id(), uploaded_item_id);
  EXPECT_EQ(ref.obfuscated_gaia_id(), tracked_gaia_id_.ToString());

  proto::CredentialSelectionPicker picker;
  ASSERT_TRUE(picker.ParseFromString(uploaded_bytes));
  ASSERT_EQ(picker.choices_size(), 2);
  EXPECT_EQ(picker.request_origin(), "https://example.com");
  EXPECT_EQ(picker.expire_time().seconds(),
            act_response.user_yield().expiration_timestamp_sec());
  const base::TimeDelta ttl =
      base::Time::FromSecondsSinceUnixEpoch(
          act_response.user_yield().expiration_timestamp_sec()) -
      request_time;
  EXPECT_GT(ttl, base::Hours(23));
  EXPECT_LE(ttl, base::Hours(24));

  const std::string yield_id = act_response.user_yield().yield_id();

  // Unknown choice ID returns STATUS_INVALID_ANSWER and preserves the yield.
  proto::ResolveYieldRequest invalid_request;
  invalid_request.set_yield_id(yield_id);
  invalid_request.mutable_credential_selection()->set_opaque_choice_id(
      "bogus-choice-id");
  base::test::TestFuture<proto::ResolveYieldResponse> invalid_future;
  yield_coordinator_.ResolveYield(task_id, invalid_request,
                                  invalid_future.GetCallback());
  ASSERT_TRUE(invalid_future.IsReady());
  EXPECT_EQ(invalid_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
  EXPECT_FALSE(dialog_future.IsReady());

  // Valid allow-once choice ID resumes the tool callback and completes Act().
  proto::ResolveYieldRequest valid_request;
  valid_request.set_yield_id(yield_id);
  valid_request.mutable_credential_selection()->set_opaque_choice_id(
      picker.choices(0).allow_once_choice_id());
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  yield_coordinator_.ResolveYield(task_id, valid_request,
                                  resolve_future.GetCallback());
  ASSERT_TRUE(dialog_future.IsReady());
  EXPECT_EQ(dialog_future.Get()->task_id, task_id.value());
  EXPECT_EQ(dialog_future.Get()->selected_credential_id, 101);
  EXPECT_EQ(dialog_future.Get()->permission_duration,
            webui::mojom::UserGrantedPermissionDuration::kOneTime);

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionTest,
       TrustedVaultAllowAlwaysDeliversAlwaysAllowPermission) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  const sync_tab_context::ContainerId container_id(
      base::Uuid::GenerateRandomV4());
  std::string uploaded_bytes;
  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(container_id));
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string&,
              std::string payload,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            uploaded_bytes = std::move(payload);
            std::move(cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
          });

  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      dialog_future.GetCallback());
  ASSERT_TRUE(act_future.Wait());

  proto::CredentialSelectionPicker picker;
  ASSERT_TRUE(picker.ParseFromString(uploaded_bytes));
  ASSERT_EQ(picker.choices_size(), 2);

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(act_future.Get().user_yield().yield_id());
  resolve_request.mutable_credential_selection()->set_opaque_choice_id(
      picker.choices(1).allow_always_choice_id());
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  yield_coordinator_.ResolveYield(task_id, resolve_request,
                                  resolve_future.GetCallback());
  ASSERT_TRUE(dialog_future.IsReady());
  EXPECT_EQ(dialog_future.Get()->selected_credential_id, 202);
  EXPECT_EQ(dialog_future.Get()->permission_duration,
            webui::mojom::UserGrantedPermissionDuration::kAlwaysAllow);

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionTest,
       ExplicitDeniedIgnoresNonEmptyChoiceIdAndResolvesOk) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  const sync_tab_context::ContainerId container_id(
      base::Uuid::GenerateRandomV4());
  std::string uploaded_bytes;
  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(container_id));
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string&,
              std::string payload,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            uploaded_bytes = std::move(payload);
            std::move(cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
          });

  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      dialog_future.GetCallback());
  ASSERT_TRUE(act_future.Wait());

  proto::CredentialSelectionPicker picker;
  ASSERT_TRUE(picker.ParseFromString(uploaded_bytes));

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(act_future.Get().user_yield().yield_id());
  resolve_request.mutable_credential_selection()->set_denied(true);
  resolve_request.mutable_credential_selection()->set_opaque_choice_id(
      picker.choices(0).allow_once_choice_id());
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  yield_coordinator_.ResolveYield(task_id, resolve_request,
                                  resolve_future.GetCallback());
  ASSERT_TRUE(dialog_future.IsReady());
  EXPECT_EQ(dialog_future.Get()->task_id, task_id.value());
  EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
  EXPECT_FALSE(dialog_future.Get()->permission_duration.has_value());

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionTest,
       EphemeralFallbackUsesThirtyMinuteTtlAndExpiryDeclinesKeepingTaskAlive) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  const sync_tab_context::ContainerId container_id(
      base::Uuid::GenerateRandomV4());
  std::string uploaded_bytes;
  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(std::nullopt));
  EXPECT_CALL(mock_sync_service_, CreateContainerPossiblyUnencryptedEphemeral())
      .WillOnce(testing::Return(container_id));
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string&,
              std::string payload,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            uploaded_bytes = std::move(payload);
            std::move(cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
          });

  const base::Time request_time = base::Time::Now();
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      dialog_future.GetCallback());
  ASSERT_TRUE(act_future.Wait());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);

  proto::CredentialSelectionPicker picker;
  ASSERT_TRUE(picker.ParseFromString(uploaded_bytes));
  const int64_t expire_sec =
      act_future.Get().user_yield().expiration_timestamp_sec();
  EXPECT_EQ(picker.expire_time().seconds(), expire_sec);
  const base::TimeDelta ttl =
      base::Time::FromSecondsSinceUnixEpoch(expire_sec) - request_time;
  EXPECT_GT(ttl, base::Minutes(29));
  EXPECT_LE(ttl, base::Minutes(30));

  // Fast-forward past 30m -> expiry calls Cancel(), declining without stopping.
  task_environment_.FastForwardBy(base::Minutes(31));
  ASSERT_TRUE(dialog_future.IsReady());
  EXPECT_EQ(dialog_future.Get()->task_id, task_id.value());
  EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
  EXPECT_NE(actor_service_->GetTask(task_id), nullptr);
}

class BrowserActuatorActorTaskDelegateCredentialSelectionSmallPayloadCapTest
    : public BrowserActuatorActorTaskDelegateCredentialSelectionTest {
 public:
  BrowserActuatorActorTaskDelegateCredentialSelectionSmallPayloadCapTest()
      : BrowserActuatorActorTaskDelegateCredentialSelectionTest(
            MakeFeatures()) {}

 private:
  static base::test::ScopedFeatureList MakeFeatures() {
    base::test::ScopedFeatureList features;
    features.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{syncer::kSyncEncryptedTabContext, {}},
         {kActorTabContextUpload,
          {{kActorTabContextMaxPayloadBytes.name, "10"}}}},
        /*disabled_features=*/{});
    return features;
  }
};

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionSmallPayloadCapTest,
       OversizedPayloadDeclinesWithoutCreatingContainerAndKeepsTaskAlive) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  // StrictMock verifies `CreateContainer()` is never called.
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      dialog_future.GetCallback());
  EXPECT_FALSE(dialog_future.IsReady());

  ASSERT_TRUE(dialog_future.Wait());
  EXPECT_EQ(dialog_future.Get()->task_id, task_id.value());
  EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
  EXPECT_NE(actor_service_->GetTask(task_id), nullptr);
}

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionTest,
       CreateContainerFailureDeclinesAndKeepsTaskAlive) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(std::nullopt));
  EXPECT_CALL(mock_sync_service_, CreateContainerPossiblyUnencryptedEphemeral())
      .WillOnce(testing::Return(std::nullopt));

  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      dialog_future.GetCallback());
  EXPECT_FALSE(dialog_future.IsReady());

  ASSERT_TRUE(dialog_future.Wait());
  EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
  EXPECT_NE(actor_service_->GetTask(task_id), nullptr);

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionTest,
       UploadFailureAndTimeoutDeclineAndKeepTaskAlive) {
  // 1. Explicit upload failure.
  {
    TaskId task_id = CreateTaskAndRecordStateChanges();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    auto started_act = StartInFlightAct(task_id, act_future);

    const sync_tab_context::ContainerId container_id(
        base::Uuid::GenerateRandomV4());
    EXPECT_CALL(mock_sync_service_, CreateContainer())
        .WillOnce(testing::Return(container_id));
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                      testing::_, testing::_))
        .WillOnce(
            [](const sync_tab_context::ContainerId&, const std::string&,
               std::string,
               base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
              std::move(cb).Run(sync_tab_context::UploadOutcome::kFailed);
            });

    base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
        dialog_future;
    delegate_->RequestToShowCredentialSelectionDialog(
        task_id, /*icons=*/{}, MakeSampleCredentials(),
        dialog_future.GetCallback());
    ASSERT_TRUE(dialog_future.Wait());
    EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
    EXPECT_NE(actor_service_->GetTask(task_id), nullptr);

    CompleteOkAct(std::move(started_act));
    ASSERT_TRUE(act_future.IsReady());
    EXPECT_EQ(act_future.Get().status(),
              proto::PerformActionsResponse::STATUS_OK);
  }

  // 2. Upload timeout (10s default).
  {
    TaskId task_id = CreateTaskAndRecordStateChanges();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    auto started_act = StartInFlightAct(task_id, act_future);

    const sync_tab_context::ContainerId container_id(
        base::Uuid::GenerateRandomV4());
    EXPECT_CALL(mock_sync_service_, CreateContainer())
        .WillOnce(testing::Return(container_id));
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                      testing::_, testing::_))
        .WillOnce(testing::Return());

    base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
        dialog_future;
    delegate_->RequestToShowCredentialSelectionDialog(
        task_id, /*icons=*/{}, MakeSampleCredentials(),
        dialog_future.GetCallback());
    EXPECT_FALSE(dialog_future.IsReady());

    task_environment_.FastForwardBy(base::Seconds(11));
    ASSERT_TRUE(dialog_future.IsReady());
    EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
    EXPECT_NE(actor_service_->GetTask(task_id), nullptr);
    EXPECT_FALSE(act_future.IsReady());
  }
}

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionTest,
       AccountChangeDuringUploadDeclinesAndKeepsTaskAlive) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  const sync_tab_context::ContainerId container_id(
      base::Uuid::GenerateRandomV4());
  base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_cb;
  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(container_id));
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string&,
              std::string,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            upload_cb = std::move(cb);
          });

  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      dialog_future.GetCallback());
  ASSERT_TRUE(upload_cb);

  tracked_gaia_id_ = GaiaId();
  std::move(upload_cb).Run(sync_tab_context::UploadOutcome::kSucceeded);

  ASSERT_TRUE(dialog_future.Wait());
  EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
  EXPECT_NE(actor_service_->GetTask(task_id), nullptr);
  EXPECT_FALSE(act_future.IsReady());
}

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionTest,
       NoActiveActDeclinesAsynchronouslyWithoutCreatingContainer) {
  TaskId task_id = CreateTaskAndRecordStateChanges();

  // StrictMock verifies `CreateContainer()` is never called.
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      dialog_future.GetCallback());
  EXPECT_FALSE(dialog_future.IsReady());

  ASSERT_TRUE(dialog_future.Wait());
  EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
  EXPECT_NE(actor_service_->GetTask(task_id), nullptr);
}

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionTest,
       CancelledCallbackMidUploadSkipsYieldWithoutStartingZombieYield) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  const sync_tab_context::ContainerId container_id(
      base::Uuid::GenerateRandomV4());
  base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_cb;
  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(container_id));
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string&,
              std::string,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            upload_cb = std::move(cb);
          });

  struct FakeTool {
    void OnSelected(webui::mojom::SelectCredentialDialogResponsePtr) {
      invoked = true;
    }
    bool invoked = false;
    base::WeakPtrFactory<FakeTool> weak_factory{this};
  };
  auto fake_tool = std::make_unique<FakeTool>();
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      base::BindOnce(&FakeTool::OnSelected,
                     fake_tool->weak_factory.GetWeakPtr()));
  ASSERT_TRUE(upload_cb);

  // Destroy the requesting tool before upload completes.
  fake_tool.reset();
  std::move(upload_cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
  task_environment_.FastForwardBy(base::TimeDelta());

  // No zombie yield should have been started; completing the act returns OK.
  EXPECT_FALSE(act_future.IsReady());
  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionTest,
       StaleGenerationDuringUploadDeclinesOnceViaBeginYieldFallback) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> first_act_future;
  auto first_act = StartInFlightAct(task_id, first_act_future);

  const sync_tab_context::ContainerId container_id(
      base::Uuid::GenerateRandomV4());
  base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_cb;
  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(container_id));
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string&,
              std::string,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            upload_cb = std::move(cb);
          });

  int call_count = 0;
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      base::BindLambdaForTesting(
          [&](webui::mojom::SelectCredentialDialogResponsePtr response) {
            ++call_count;
            dialog_future.SetValue(std::move(response));
          }));
  ASSERT_TRUE(upload_cb);

  // Advance to a new act generation before the upload finishes.
  CompleteOkAct(std::move(first_act));
  ASSERT_TRUE(first_act_future.IsReady());
  base::test::TestFuture<proto::PerformActionsResponse> second_act_future;
  auto second_act = StartInFlightAct(task_id, second_act_future);

  std::move(upload_cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
  ASSERT_TRUE(dialog_future.Wait());
  EXPECT_EQ(call_count, 1);
  EXPECT_EQ(dialog_future.Get()->task_id, task_id.value());
  EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
  EXPECT_FALSE(second_act_future.IsReady());
}

class BrowserActuatorActorTaskDelegateCredentialSelectionLongTimeoutTest
    : public BrowserActuatorActorTaskDelegateCredentialSelectionTest {
 public:
  BrowserActuatorActorTaskDelegateCredentialSelectionLongTimeoutTest()
      : BrowserActuatorActorTaskDelegateCredentialSelectionTest(
            MakeFeatures()) {}

 private:
  static base::test::ScopedFeatureList MakeFeatures() {
    base::test::ScopedFeatureList features;
    features.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{syncer::kSyncEncryptedTabContext, {}},
         {kActorTabContextUpload,
          {{kActorTabContextUploadTimeout.name, "3600s"}}}},
        /*disabled_features=*/{});
    return features;
  }
};

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionLongTimeoutTest,
       ExpiredDeadlineDuringUploadDeclinesOnceViaBeginYieldFallback) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  const sync_tab_context::ContainerId container_id(
      base::Uuid::GenerateRandomV4());
  base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_cb;
  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(std::nullopt));
  EXPECT_CALL(mock_sync_service_, CreateContainerPossiblyUnencryptedEphemeral())
      .WillOnce(testing::Return(container_id));
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string&,
              std::string,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            upload_cb = std::move(cb);
          });

  int call_count = 0;
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      base::BindLambdaForTesting(
          [&](webui::mojom::SelectCredentialDialogResponsePtr response) {
            ++call_count;
            dialog_future.SetValue(std::move(response));
          }));
  ASSERT_TRUE(upload_cb);

  // Advance past the 30-minute ephemeral TTL before the upload finishes.
  task_environment_.FastForwardBy(base::Minutes(31));
  std::move(upload_cb).Run(sync_tab_context::UploadOutcome::kSucceeded);

  ASSERT_TRUE(dialog_future.Wait());
  EXPECT_EQ(call_count, 1);
  EXPECT_EQ(dialog_future.Get()->task_id, task_id.value());
  EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
  EXPECT_FALSE(act_future.IsReady());
}

TEST_F(BrowserActuatorActorTaskDelegateCredentialSelectionTest,
       DelegateDestructionMidUploadDoesNotInvokeCallback) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  const sync_tab_context::ContainerId container_id(
      base::Uuid::GenerateRandomV4());
  base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_cb;
  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(container_id));
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string&,
              std::string,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            upload_cb = std::move(cb);
          });

  bool dialog_invoked = false;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      base::BindLambdaForTesting(
          [&](webui::mojom::SelectCredentialDialogResponsePtr) {
            dialog_invoked = true;
          }));
  ASSERT_TRUE(upload_cb);

  delegate_.reset();
  std::move(upload_cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
  task_environment_.FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(dialog_invoked);
  EXPECT_FALSE(act_future.IsReady());
}

TEST_F(
    BrowserActuatorActorTaskDelegateCredentialSelectionTest,
    ConcurrentPromptWhileUploadInFlightDeclinesSecondWithoutClobberingFirst) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  const sync_tab_context::ContainerId container_1(
      base::Uuid::GenerateRandomV4());
  const sync_tab_context::ContainerId container_2(
      base::Uuid::GenerateRandomV4());
  std::string uploaded_bytes_1;
  base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_cb_1;
  base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_cb_2;

  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(container_1))
      .WillOnce(testing::Return(container_2));
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_1, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string&,
              std::string payload,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            uploaded_bytes_1 = std::move(payload);
            upload_cb_1 = std::move(cb);
          });
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_2, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string&,
              std::string,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            upload_cb_2 = std::move(cb);
          });

  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      first_dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      first_dialog_future.GetCallback());
  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      second_dialog_future;
  delegate_->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      second_dialog_future.GetCallback());
  ASSERT_TRUE(upload_cb_1);
  ASSERT_TRUE(upload_cb_2);

  // First upload completes and claims the yield.
  std::move(upload_cb_1).Run(sync_tab_context::UploadOutcome::kSucceeded);
  ASSERT_TRUE(act_future.Wait());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);

  // Second upload completes after the turn is already yielded -> declines
  // cleanly without disrupting the first yield.
  std::move(upload_cb_2).Run(sync_tab_context::UploadOutcome::kSucceeded);
  ASSERT_TRUE(second_dialog_future.Wait());
  EXPECT_FALSE(second_dialog_future.Get()->selected_credential_id.has_value());
  EXPECT_FALSE(first_dialog_future.IsReady());

  // First yield still resolves cleanly.
  proto::CredentialSelectionPicker picker_1;
  ASSERT_TRUE(picker_1.ParseFromString(uploaded_bytes_1));
  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(act_future.Get().user_yield().yield_id());
  resolve_request.mutable_credential_selection()->set_opaque_choice_id(
      picker_1.choices(0).allow_once_choice_id());
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  yield_coordinator_.ResolveYield(task_id, resolve_request,
                                  resolve_future.GetCallback());
  ASSERT_TRUE(first_dialog_future.IsReady());
  EXPECT_EQ(first_dialog_future.Get()->selected_credential_id, 101);
}

}  // namespace
}  // namespace actor
