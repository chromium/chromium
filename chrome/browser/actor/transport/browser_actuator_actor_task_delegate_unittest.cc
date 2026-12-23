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

  ActuationYieldCoordinator::StartedAct StartInFlightAct(
      TaskId task_id,
      base::test::TestFuture<proto::PerformActionsResponse>& act_future) {
    base::expected<ActuationYieldCoordinator::StartedAct,
                   ActuationYieldCoordinator::ActCallback>
        started = yield_coordinator_.TryStartAct(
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

class BrowserActuatorActorTaskDelegateUserConfirmationTest
    : public BrowserActuatorActorTaskDelegateTest {
 public:
  explicit BrowserActuatorActorTaskDelegateUserConfirmationTest(
      base::test::ScopedFeatureList feature_list = MakeEnabledFeatures())
      : BrowserActuatorActorTaskDelegateTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            std::move(feature_list)) {}

 protected:
  struct LocalDelegateHarness {
    std::unique_ptr<ActuationYieldCoordinator> coordinator;
    std::unique_ptr<BrowserActuatorActorTaskDelegate> delegate;
    TaskId task_id;
    raw_ptr<ActorTask> task = nullptr;
  };

  static base::test::ScopedFeatureList MakeEnabledFeatures() {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(kActorTransportUserConfirmationYield);
    return features;
  }

  ActuationYieldCoordinator::StartedAct StartActingInFlightAct(
      TaskId task_id,
      base::test::TestFuture<proto::PerformActionsResponse>& act_future) {
    ActorTask* task = actor_service_->GetTask(task_id);
    CHECK(task);
    task->SetState(ActorTask::State::kActing);
    return StartInFlightAct(task_id, act_future);
  }

  LocalDelegateHarness CreateLocalDelegateHarness() {
    LocalDelegateHarness harness;
    harness.coordinator = std::make_unique<ActuationYieldCoordinator>();
    harness.delegate = std::make_unique<BrowserActuatorActorTaskDelegate>(
        actor_service_, harness.coordinator.get());
    ActorTaskOptions options;
    options.delegate = harness.delegate->GetWeakPtr();
    harness.task_id = actor_service_->CreateTaskWithOptionsForTesting(
        TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator,
                       /*conversation=*/std::nullopt),
        &enterprise_policy_checker_, std::move(options));
    harness.task = actor_service_->GetTask(harness.task_id);
    CHECK(harness.task);
    harness.task->SetState(ActorTask::State::kActing);
    return harness;
  }

  void ResolveUserConfirmation(
      TaskId task_id,
      const std::string& yield_id,
      bool permission_granted,
      base::test::TestFuture<proto::ResolveYieldResponse>& resolve_future) {
    proto::ResolveYieldRequest resolve_request;
    resolve_request.set_yield_id(yield_id);
    resolve_request.mutable_user_confirmation()->set_permission_granted(
        permission_granted);
    yield_coordinator_.ResolveYield(task_id, resolve_request,
                                    resolve_future.GetCallback());
  }

  void ExpectNoSubscriberError(
      const webui::mojom::UserConfirmationDialogResponsePtr& response) {
    ASSERT_TRUE(response);
    ASSERT_TRUE(response->result->is_error_reason());
    EXPECT_EQ(response->result->get_error_reason(),
              webui::mojom::ConfirmationRequestErrorReason::
                  kRequestPromiseNoSubscriber);
  }
};

class BrowserActuatorActorTaskDelegateUserConfirmationKillswitchOffTest
    : public BrowserActuatorActorTaskDelegateUserConfirmationTest {
 public:
  BrowserActuatorActorTaskDelegateUserConfirmationKillswitchOffTest()
      : BrowserActuatorActorTaskDelegateUserConfirmationTest(MakeFeatures()) {}

 private:
  static base::test::ScopedFeatureList MakeFeatures() {
    base::test::ScopedFeatureList features;
    features.InitAndDisableFeature(kActorTransportUserConfirmationYield);
    return features;
  }
};

TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationKillswitchOffTest,
       KillswitchDisabledDeclinesAndStopsTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  ActuationYieldCoordinator::StartedAct started_act =
      StartActingInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://bank.example.com:8443")),
      /*for_blocklisted_origin=*/true, dialog_future.GetCallback());
  EXPECT_FALSE(dialog_future.IsReady());

  ASSERT_TRUE(dialog_future.Wait());
  ExpectNoSubscriberError(dialog_future.Get());
  ExpectTaskStoppedWithChromeFailure();
  EXPECT_EQ(actor_service_->GetTask(task_id), nullptr);
}

// End-to-end delegate yield test: verifies sensitive-site origin formatting
// (including port), omitted screenshot, ~24h TTL, and callback-before-
// uninterrupt ordering on `permission_granted = true`.
TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       SensitiveOriginAllowYieldsAndResolvesCallbackBeforeUninterrupt) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  ActuationYieldCoordinator::StartedAct started_act =
      StartActingInFlightAct(task_id, act_future);

  const url::Origin origin =
      url::Origin::Create(GURL("https://bank.example.com:8443"));
  const base::Time request_time = base::Time::Now();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);

  std::optional<ActorTask::State> state_in_callback;
  std::optional<ActorTask::InterruptReason> reason_in_callback;
  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, origin, /*for_blocklisted_origin=*/true,
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr response) {
            state_in_callback = task->GetState();
            reason_in_callback = task->GetInterruptReason();
            dialog_future.SetValue(std::move(response));
          }));

  // Verify the emitted `UserYield` carries origin, 24h TTL, and no screenshot.
  ASSERT_TRUE(act_future.Wait());
  const proto::PerformActionsResponse& act_response = act_future.Get();
  EXPECT_EQ(act_response.status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
  ASSERT_TRUE(act_response.has_user_yield());
  EXPECT_FALSE(act_response.user_yield().has_yield_screenshot());
  ASSERT_TRUE(act_response.user_yield().has_user_confirmation());
  ASSERT_TRUE(
      act_response.user_yield().user_confirmation().has_sensitive_site());
  EXPECT_EQ(act_response.user_yield()
                .user_confirmation()
                .sensitive_site()
                .navigation_origin(),
            "https://bank.example.com:8443");

  const base::TimeDelta ttl =
      base::Time::FromSecondsSinceUnixEpoch(
          act_response.user_yield().expiration_timestamp_sec()) -
      request_time;
  EXPECT_GT(ttl, base::Hours(23));
  EXPECT_LE(ttl, base::Hours(24));

  // Task must remain actor-controlled-waiting until the user resolves it.
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(task->GetInterruptReason(),
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  EXPECT_FALSE(task->IsUnderUserControl());
  EXPECT_FALSE(dialog_future.IsReady());

  // Resolve the yield and confirm the dialog callback observes `kWaitingOnUser`
  // before the task uninterrupts to `kReflecting`.
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  ResolveUserConfirmation(task_id, act_response.user_yield().yield_id(),
                          /*permission_granted=*/true, resolve_future);

  ASSERT_TRUE(dialog_future.IsReady());
  EXPECT_EQ(state_in_callback, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(reason_in_callback,
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  ASSERT_TRUE(dialog_future.Get()->result->is_permission_granted());
  EXPECT_TRUE(dialog_future.Get()->result->get_permission_granted());

  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());

  // Completing the in-flight act unblocks `ResolveYield`'s outer response.
  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       SensitiveOriginDenyResolvesFalseAndKeepsTaskAlive) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  ActuationYieldCoordinator::StartedAct started_act =
      StartActingInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://bank.example.com")),
      /*for_blocklisted_origin=*/true, dialog_future.GetCallback());
  ASSERT_TRUE(act_future.Wait());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);

  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  ResolveUserConfirmation(task_id, act_future.Get().user_yield().yield_id(),
                          /*permission_granted=*/false, resolve_future);

  ASSERT_TRUE(dialog_future.IsReady());
  ASSERT_TRUE(dialog_future.Get()->result->is_permission_granted());
  EXPECT_FALSE(dialog_future.Get()->result->get_permission_granted());

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       MismatchedOrUnsetResolutionReturnsInvalidAnswerAndAllowsRetry) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  ActuationYieldCoordinator::StartedAct started_act =
      StartActingInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://bank.example.com")),
      /*for_blocklisted_origin=*/true, dialog_future.GetCallback());
  ASSERT_TRUE(act_future.Wait());
  const std::string yield_id = act_future.Get().user_yield().yield_id();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);

  // Unset oneof.
  {
    proto::ResolveYieldRequest unset_request;
    unset_request.set_yield_id(yield_id);
    base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
    yield_coordinator_.ResolveYield(task_id, unset_request,
                                    resolve_future.GetCallback());
    ASSERT_TRUE(resolve_future.IsReady());
    EXPECT_EQ(resolve_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
    EXPECT_FALSE(dialog_future.IsReady());
    EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
    EXPECT_EQ(task->GetInterruptReason(),
              ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  }

  // Mismatched oneof (`credential_selection`).
  {
    proto::ResolveYieldRequest mismatched_request;
    mismatched_request.set_yield_id(yield_id);
    mismatched_request.mutable_credential_selection()->set_denied(true);
    base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
    yield_coordinator_.ResolveYield(task_id, mismatched_request,
                                    resolve_future.GetCallback());
    ASSERT_TRUE(resolve_future.IsReady());
    EXPECT_EQ(resolve_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
    EXPECT_FALSE(dialog_future.IsReady());
    EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
    EXPECT_EQ(task->GetInterruptReason(),
              ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  }

  // Retry with valid `user_confirmation`.
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  ResolveUserConfirmation(task_id, yield_id, /*permission_granted=*/true,
                          resolve_future);
  ASSERT_TRUE(dialog_future.IsReady());
  EXPECT_TRUE(dialog_future.Get()->result->get_permission_granted());
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       NonSensitiveOriginDeclinesAsynchronouslyWithoutStoppingOrYielding) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  ActuationYieldCoordinator::StartedAct started_act =
      StartActingInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://example.com")),
      /*for_blocklisted_origin=*/false, dialog_future.GetCallback());
  EXPECT_FALSE(dialog_future.IsReady());

  ASSERT_TRUE(dialog_future.Wait());
  ExpectNoSubscriberError(dialog_future.Get());
  EXPECT_FALSE(act_future.IsReady());
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_NE(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_NE(task->GetState(), ActorTask::State::kFailed);

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       OpaqueOriginDeclinesAsynchronouslyWithoutStoppingOrYielding) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  ActuationYieldCoordinator::StartedAct started_act =
      StartActingInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin(), /*for_blocklisted_origin=*/true,
      dialog_future.GetCallback());
  EXPECT_FALSE(dialog_future.IsReady());

  ASSERT_TRUE(dialog_future.Wait());
  ExpectNoSubscriberError(dialog_future.Get());
  EXPECT_FALSE(act_future.IsReady());
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_NE(task->GetState(), ActorTask::State::kWaitingOnUser);

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       OutOfTurnRedirectWithNoActiveActDeclinesAsynchronously) {
  TaskId task_id = CreateTaskAndRecordStateChanges();

  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://bank.example.com")),
      /*for_blocklisted_origin=*/true, dialog_future.GetCallback());
  EXPECT_FALSE(dialog_future.IsReady());

  ASSERT_TRUE(dialog_future.Wait());
  ExpectNoSubscriberError(dialog_future.Get());
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_NE(task->GetState(), ActorTask::State::kFailed);
  EXPECT_NE(task->GetState(), ActorTask::State::kWaitingOnUser);
}

TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       ConcurrentYieldWhilePendingDeclinesWithoutDisturbingActiveYield) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  ActuationYieldCoordinator::StartedAct started_act =
      StartActingInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      first_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://first.bank.example")),
      /*for_blocklisted_origin=*/true, first_future.GetCallback());
  ASSERT_TRUE(act_future.Wait());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);

  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      second_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://second.bank.example")),
      /*for_blocklisted_origin=*/true, second_future.GetCallback());
  EXPECT_FALSE(second_future.IsReady());

  ASSERT_TRUE(second_future.Wait());
  ExpectNoSubscriberError(second_future.Get());
  EXPECT_FALSE(first_future.IsReady());

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(task->GetInterruptReason(),
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);

  // Resolving the first yield still works cleanly.
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  ResolveUserConfirmation(task_id, act_future.Get().user_yield().yield_id(),
                          /*permission_granted=*/true, resolve_future);
  ASSERT_TRUE(first_future.IsReady());
  EXPECT_TRUE(first_future.Get()->result->get_permission_granted());
  CompleteOkAct(std::move(started_act));
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       AlreadyPausedOrWaitingTaskDeclinesWithoutOverwritingReason) {
  // 1. Already paused by user (`kPausedByUser`).
  {
    TaskId task_id = CreateTaskAndRecordStateChanges();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    ActuationYieldCoordinator::StartedAct started_act =
        StartActingInFlightAct(task_id, act_future);
    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    task->Pause(/*from_actor=*/false);
    ASSERT_EQ(task->GetState(), ActorTask::State::kPausedByUser);

    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        dialog_future;
    delegate_->RequestToShowUserConfirmationDialog(
        task_id, url::Origin::Create(GURL("https://bank.example.com")),
        /*for_blocklisted_origin=*/true, dialog_future.GetCallback());
    EXPECT_FALSE(dialog_future.IsReady());

    ASSERT_TRUE(dialog_future.Wait());
    ExpectNoSubscriberError(dialog_future.Get());
    EXPECT_EQ(task->GetState(), ActorTask::State::kPausedByUser);
    EXPECT_FALSE(task->GetInterruptReason().has_value());
    EXPECT_FALSE(act_future.IsReady());
  }

  // 2. Already `kWaitingOnUser` with a different `InterruptReason`.
  {
    TaskId task_id = CreateTaskAndRecordStateChanges();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    ActuationYieldCoordinator::StartedAct started_act =
        StartActingInFlightAct(task_id, act_future);
    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    task->Interrupt(/*retain_user_control=*/false,
                    ActorTask::InterruptReason::kWaitingUserConfirmation);

    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        dialog_future;
    delegate_->RequestToShowUserConfirmationDialog(
        task_id, url::Origin::Create(GURL("https://bank.example.com")),
        /*for_blocklisted_origin=*/true, dialog_future.GetCallback());
    EXPECT_FALSE(dialog_future.IsReady());

    ASSERT_TRUE(dialog_future.Wait());
    ExpectNoSubscriberError(dialog_future.Get());
    EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
    EXPECT_EQ(task->GetInterruptReason(),
              ActorTask::InterruptReason::kWaitingUserConfirmation);
    EXPECT_FALSE(act_future.IsReady());
  }
}

TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       TtlExpirationDeclinesCallbackBeforeUninterruptAndDrainsSilently) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  ActuationYieldCoordinator::StartedAct started_act =
      StartActingInFlightAct(task_id, act_future);
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);

  std::optional<ActorTask::State> state_in_callback;
  std::optional<ActorTask::InterruptReason> reason_in_callback;
  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://bank.example.com")),
      /*for_blocklisted_origin=*/true,
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr response) {
            state_in_callback = task->GetState();
            reason_in_callback = task->GetInterruptReason();
            dialog_future.SetValue(std::move(response));
          }));
  ASSERT_TRUE(act_future.Wait());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);

  task_environment_.FastForwardBy(base::Hours(24));

  ASSERT_TRUE(dialog_future.IsReady());
  EXPECT_EQ(state_in_callback, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(reason_in_callback,
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  EXPECT_FALSE(dialog_future.Get()->result->get_permission_granted());
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());

  // Completing the draining act finishes silently without failing.
  CompleteOkAct(std::move(started_act));
  EXPECT_NE(actor_service_->GetTask(task_id), nullptr);
}

TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       InvalidateAndTeardownDropCallbackAndReleaseInterruption) {
  // 1. InvalidatePendingYield drops callback and uninterrupts task.
  {
    TaskId task_id = CreateTaskAndRecordStateChanges();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    ActuationYieldCoordinator::StartedAct started_act =
        StartActingInFlightAct(task_id, act_future);
    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);

    bool callback_invoked = false;
    delegate_->RequestToShowUserConfirmationDialog(
        task_id, url::Origin::Create(GURL("https://bank.example.com")),
        /*for_blocklisted_origin=*/true,
        base::BindLambdaForTesting(
            [&](webui::mojom::UserConfirmationDialogResponsePtr) {
              callback_invoked = true;
            }));
    ASSERT_TRUE(act_future.Wait());
    ASSERT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);

    yield_coordinator_.InvalidatePendingYield(task_id);

    EXPECT_FALSE(callback_invoked);
    EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
    EXPECT_FALSE(task->GetInterruptReason().has_value());
  }

  // 2. Coordinator/delegate teardown drops callback and uninterrupts task.
  {
    LocalDelegateHarness harness = CreateLocalDelegateHarness();

    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    base::expected<ActuationYieldCoordinator::StartedAct,
                   ActuationYieldCoordinator::ActCallback>
        started = harness.coordinator->TryStartAct(
            harness.task_id, /*observation_config=*/nullptr,
            act_future.GetCallback());
    ASSERT_TRUE(started.has_value());

    bool callback_invoked = false;
    harness.delegate->RequestToShowUserConfirmationDialog(
        harness.task_id, url::Origin::Create(GURL("https://bank.example.com")),
        /*for_blocklisted_origin=*/true,
        base::BindLambdaForTesting(
            [&](webui::mojom::UserConfirmationDialogResponsePtr) {
              callback_invoked = true;
            }));
    ASSERT_TRUE(act_future.Wait());
    ASSERT_EQ(harness.task->GetState(), ActorTask::State::kWaitingOnUser);

    harness.delegate.reset();
    harness.coordinator.reset();

    EXPECT_FALSE(callback_invoked);
    EXPECT_EQ(harness.task->GetState(), ActorTask::State::kReflecting);
    EXPECT_FALSE(harness.task->GetInterruptReason().has_value());
  }
}

// Verifies that if a task-state observer destroys the delegate synchronously
// inside `task->Interrupt()`, the already-created
// `UserConfirmationYieldHandler` drops the callback (while still interrupted)
// before uninterrupting `task`.
TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       DelegateDestroyedDuringInterruptDropsCallbackAndUninterruptsTask) {
  LocalDelegateHarness harness = CreateLocalDelegateHarness();

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  base::expected<ActuationYieldCoordinator::StartedAct,
                 ActuationYieldCoordinator::ActCallback>
      started = harness.coordinator->TryStartAct(harness.task_id,
                                                 /*observation_config=*/nullptr,
                                                 act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  // Re-entrantly tear down `harness.delegate` on transition to
  // `kWaitingOnUser`.
  base::CallbackListSubscription sub =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](ActorTask& changed_task) {
            if (changed_task.id() == harness.task_id &&
                changed_task.GetState() == ActorTask::State::kWaitingOnUser) {
              harness.delegate.reset();
            }
          }));

  bool callback_invoked = false;
  std::optional<ActorTask::State> state_on_callback_destroy;
  harness.delegate->RequestToShowUserConfirmationDialog(
      harness.task_id, url::Origin::Create(GURL("https://bank.example.com")),
      /*for_blocklisted_origin=*/true,
      base::BindOnce(
          [](bool* invoked, base::ScopedClosureRunner,
             webui::mojom::UserConfirmationDialogResponsePtr) {
            *invoked = true;
          },
          base::Unretained(&callback_invoked),
          base::ScopedClosureRunner(base::BindLambdaForTesting([&]() {
            state_on_callback_destroy = harness.task->GetState();
          }))));

  EXPECT_EQ(harness.delegate, nullptr);
  EXPECT_FALSE(callback_invoked);
  EXPECT_EQ(state_on_callback_destroy, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(harness.task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(harness.task->GetInterruptReason().has_value());
  EXPECT_FALSE(act_future.IsReady());
}

// Verifies that if a task-state observer completes the in-flight act during
// `task->Interrupt()`, the generation check declines asynchronously with
// `kRequestPromiseNoSubscriber` before releasing `kWaitingOnUser`.
TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       ActCompletedDuringInterruptDeclinesBeforeUninterruptingWithoutYield) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  std::optional<ActuationYieldCoordinator::StartedAct> started_act =
      StartActingInFlightAct(task_id, act_future);
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);

  // Re-entrantly finish the active act as `task->Interrupt()` enters
  // `kWaitingOnUser`.
  base::CallbackListSubscription sub =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](ActorTask& changed_task) {
            if (changed_task.id() == task_id &&
                changed_task.GetState() == ActorTask::State::kWaitingOnUser &&
                started_act.has_value()) {
              CompleteOkAct(std::move(*started_act));
              started_act.reset();
            }
          }));

  std::optional<ActorTask::State> state_in_callback;
  std::optional<ActorTask::InterruptReason> reason_in_callback;
  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://bank.example.com")),
      /*for_blocklisted_origin=*/true,
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr response) {
            state_in_callback = task->GetState();
            reason_in_callback = task->GetInterruptReason();
            dialog_future.SetValue(std::move(response));
          }));

  // The act completed during `Interrupt()`, so no yield was emitted and the
  // error decline is posted asynchronously.
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_FALSE(dialog_future.IsReady());

  ASSERT_TRUE(dialog_future.Wait());
  ExpectNoSubscriberError(dialog_future.Get());
  EXPECT_EQ(state_in_callback, ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(reason_in_callback,
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

// Verifies that destroying the delegate after a post-`Interrupt()` failure
// scheduled `DeliverNoSubscriberUserConfirmation()` still drops the callback
// and uninterrupts the task without stranding `kWaitingOnUser`.
TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       DelegateDestroyedBeforePostInterruptDeclineUninterruptsTask) {
  LocalDelegateHarness harness = CreateLocalDelegateHarness();

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  base::expected<ActuationYieldCoordinator::StartedAct,
                 ActuationYieldCoordinator::ActCallback>
      started = harness.coordinator->TryStartAct(harness.task_id,
                                                 /*observation_config=*/nullptr,
                                                 act_future.GetCallback());
  ASSERT_TRUE(started.has_value());
  std::optional<ActuationYieldCoordinator::StartedAct> started_act =
      std::move(*started);

  // Drop `started_act` during `Interrupt()` so the generation check fails and
  // posts `DeliverNoSubscriberUserConfirmation()`.
  base::CallbackListSubscription sub =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](ActorTask& changed_task) {
            if (changed_task.id() == harness.task_id &&
                changed_task.GetState() == ActorTask::State::kWaitingOnUser &&
                started_act.has_value()) {
              started_act.reset();
            }
          }));

  bool callback_invoked = false;
  base::test::TestFuture<void> callback_destroyed;
  harness.delegate->RequestToShowUserConfirmationDialog(
      harness.task_id, url::Origin::Create(GURL("https://bank.example.com")),
      /*for_blocklisted_origin=*/true,
      base::BindOnce(
          [](bool* invoked, base::ScopedClosureRunner,
             webui::mojom::UserConfirmationDialogResponsePtr) {
            *invoked = true;
          },
          base::Unretained(&callback_invoked),
          base::ScopedClosureRunner(callback_destroyed.GetCallback())));

  // Cancel the posted weak-bound delivery by destroying `harness.delegate`
  // before the task runner drains it.
  ASSERT_EQ(harness.task->GetState(), ActorTask::State::kWaitingOnUser);
  harness.delegate.reset();

  ASSERT_TRUE(callback_destroyed.Wait());
  EXPECT_FALSE(callback_invoked);
  EXPECT_EQ(harness.task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(harness.task->GetInterruptReason().has_value());
}

// Verifies that if an observer pauses the task during `task->Interrupt()`, the
// delegate falls back to an async no-subscriber error without emitting a yield.
TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       TaskPausedDuringInterruptDeclinesWithoutYielding) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  ActuationYieldCoordinator::StartedAct started_act =
      StartActingInFlightAct(task_id, act_future);
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);

  base::CallbackListSubscription sub =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](ActorTask& changed_task) {
            if (changed_task.id() == task_id &&
                changed_task.GetState() == ActorTask::State::kWaitingOnUser) {
              changed_task.Pause(/*from_actor=*/false);
            }
          }));

  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      dialog_future;
  delegate_->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://bank.example.com")),
      /*for_blocklisted_origin=*/true, dialog_future.GetCallback());
  EXPECT_FALSE(dialog_future.IsReady());

  ASSERT_TRUE(dialog_future.Wait());
  ExpectNoSubscriberError(dialog_future.Get());
  EXPECT_FALSE(act_future.IsReady());
  EXPECT_EQ(task->GetState(), ActorTask::State::kPausedByUser);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

TEST_F(BrowserActuatorActorTaskDelegateUserConfirmationTest,
       MissingCompletedOrNonActingTaskDeclinesWithoutYielding) {
  // 1. Unknown/missing task (`!task`).
  {
    const TaskId missing_task_id(99999);
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    ActuationYieldCoordinator::StartedAct started_act =
        StartInFlightAct(missing_task_id, act_future);

    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        dialog_future;
    delegate_->RequestToShowUserConfirmationDialog(
        missing_task_id, url::Origin::Create(GURL("https://bank.example.com")),
        /*for_blocklisted_origin=*/true, dialog_future.GetCallback());
    EXPECT_FALSE(dialog_future.IsReady());

    ASSERT_TRUE(dialog_future.Wait());
    ExpectNoSubscriberError(dialog_future.Get());
    EXPECT_FALSE(act_future.IsReady());
  }

  // 2. Completed task (`task->IsCompleted()`).
  {
    TaskId task_id = CreateTaskAndRecordStateChanges();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    ActuationYieldCoordinator::StartedAct started_act =
        StartActingInFlightAct(task_id, act_future);
    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    task->Stop(ActorTask::StoppedReason::kTaskComplete);
    ASSERT_TRUE(task->IsCompleted());
    // `Stop()` moves the task to `pending_delete_tasks_` and schedules its
    // deletion on the next turn; clear `task` before spinning the run loop.
    task = nullptr;

    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        dialog_future;
    delegate_->RequestToShowUserConfirmationDialog(
        task_id, url::Origin::Create(GURL("https://bank.example.com")),
        /*for_blocklisted_origin=*/true, dialog_future.GetCallback());
    EXPECT_FALSE(dialog_future.IsReady());

    ASSERT_TRUE(dialog_future.Wait());
    ExpectNoSubscriberError(dialog_future.Get());
    EXPECT_FALSE(act_future.IsReady());
    EXPECT_EQ(actor_service_->GetTask(task_id), nullptr);
  }

  // 3. `kCreated` state (e.g. redirect before `DidEarlyAddTabs()`).
  {
    TaskId task_id = CreateTaskAndRecordStateChanges();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    ActuationYieldCoordinator::StartedAct started_act =
        StartInFlightAct(task_id, act_future);
    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    ASSERT_EQ(task->GetState(), ActorTask::State::kCreated);

    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        dialog_future;
    delegate_->RequestToShowUserConfirmationDialog(
        task_id, url::Origin::Create(GURL("https://bank.example.com")),
        /*for_blocklisted_origin=*/true, dialog_future.GetCallback());
    EXPECT_FALSE(dialog_future.IsReady());

    ASSERT_TRUE(dialog_future.Wait());
    ExpectNoSubscriberError(dialog_future.Get());
    EXPECT_FALSE(act_future.IsReady());
    EXPECT_EQ(task->GetState(), ActorTask::State::kCreated);
  }

  // 4. `kReflecting` state (e.g. redirect during post-action observation).
  {
    TaskId task_id = CreateTaskAndRecordStateChanges();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    ActuationYieldCoordinator::StartedAct started_act =
        StartInFlightAct(task_id, act_future);
    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    task->SetState(ActorTask::State::kReflecting);

    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        dialog_future;
    delegate_->RequestToShowUserConfirmationDialog(
        task_id, url::Origin::Create(GURL("https://bank.example.com")),
        /*for_blocklisted_origin=*/true, dialog_future.GetCallback());
    EXPECT_FALSE(dialog_future.IsReady());

    ASSERT_TRUE(dialog_future.Wait());
    ExpectNoSubscriberError(dialog_future.Get());
    EXPECT_FALSE(act_future.IsReady());
    EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  }
}

class BrowserActuatorActorTaskDelegateNavigationConfirmationTest
    : public BrowserActuatorActorTaskDelegateTest {
 public:
  BrowserActuatorActorTaskDelegateNavigationConfirmationTest()
      : BrowserActuatorActorTaskDelegateTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            MakeEnabledFeatures()) {}

 protected:
  static base::test::ScopedFeatureList MakeEnabledFeatures() {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(kActorTransportNavigationConfirmationYield);
    return features;
  }
};

class BrowserActuatorActorTaskDelegateNavigationConfirmationKillswitchOffTest
    : public BrowserActuatorActorTaskDelegateTest {
 public:
  BrowserActuatorActorTaskDelegateNavigationConfirmationKillswitchOffTest()
      : BrowserActuatorActorTaskDelegateTest(
            base::test::TaskEnvironment::TimeSource::DEFAULT,
            MakeDisabledFeatures()) {}

 private:
  static base::test::ScopedFeatureList MakeDisabledFeatures() {
    base::test::ScopedFeatureList features;
    features.InitAndDisableFeature(kActorTransportNavigationConfirmationYield);
    return features;
  }
};

TEST_F(BrowserActuatorActorTaskDelegateNavigationConfirmationKillswitchOffTest,
       KillswitchDisabledAutoApprovesWithoutYieldingOrStoppingTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->SetState(ActorTask::State::kActing);

  base::HistogramTester histograms;
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      confirm_future;
  delegate_->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://example.com")),
      confirm_future.GetCallback());
  EXPECT_FALSE(confirm_future.IsReady());
  EXPECT_FALSE(act_future.IsReady());

  ASSERT_TRUE(confirm_future.Wait());
  webui::mojom::NavigationConfirmationResponsePtr response =
      confirm_future.Take();
  ASSERT_TRUE(response);
  ASSERT_TRUE(response->result->is_permission_granted());
  EXPECT_TRUE(response->result->get_permission_granted());
  histograms.ExpectTotalCount("Actor.Transport.UnsupportedDialogRequest", 0);
  EXPECT_FALSE(act_future.IsReady());
  EXPECT_EQ(task->GetState(), ActorTask::State::kActing);
  EXPECT_TRUE(actor_service_->GetTask(task_id));

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateNavigationConfirmationTest,
       AllowsNavigationAndSerializesOriginWithPort) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->SetState(ActorTask::State::kActing);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  const base::Time request_time = base::Time::Now();
  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      confirm_future;
  delegate_->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://sub.example.com:8443/path")),
      confirm_future.GetCallback());

  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_AGENT);
  EXPECT_FALSE(act_future.Get().has_user_yield());
  ASSERT_TRUE(act_future.Get().has_agent_yield());
  EXPECT_EQ(act_future.Get()
                .agent_yield()
                .navigation_confirmation()
                .navigation_origin(),
            "https://sub.example.com:8443");
  EXPECT_EQ(
      act_future.Get().agent_yield().expiration_timestamp_sec(),
      (request_time + base::Seconds(60) - base::Time::UnixEpoch()).InSeconds());
  EXPECT_EQ(task->GetState(), ActorTask::State::kActing);
  EXPECT_FALSE(confirm_future.IsReady());

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(act_future.Get().agent_yield().yield_id());
  resolve_request.mutable_navigation_confirmation()->set_permission_granted(
      true);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  yield_coordinator_.ResolveYield(task_id, resolve_request,
                                  resolve_future.GetCallback());

  ASSERT_TRUE(confirm_future.IsReady());
  ASSERT_TRUE(confirm_future.Get()->result->is_permission_granted());
  EXPECT_TRUE(confirm_future.Get()->result->get_permission_granted());
  EXPECT_EQ(task->GetState(), ActorTask::State::kActing);

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateNavigationConfirmationTest,
       DeniesNavigationWithoutStoppingTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->SetState(ActorTask::State::kActing);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      confirm_future;
  delegate_->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://example.com")),
      confirm_future.GetCallback());
  ASSERT_TRUE(act_future.IsReady());

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(act_future.Get().agent_yield().yield_id());
  resolve_request.mutable_navigation_confirmation()->set_permission_granted(
      false);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  yield_coordinator_.ResolveYield(task_id, resolve_request,
                                  resolve_future.GetCallback());

  ASSERT_TRUE(confirm_future.IsReady());
  ASSERT_TRUE(confirm_future.Get()->result->is_permission_granted());
  EXPECT_FALSE(confirm_future.Get()->result->get_permission_granted());
  EXPECT_TRUE(actor_service_->GetTask(task_id));

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_TRUE(actor_service_->GetTask(task_id));
}

TEST_F(BrowserActuatorActorTaskDelegateNavigationConfirmationTest,
       InvalidResolutionLeavesYieldActiveForRetry) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->SetState(ActorTask::State::kActing);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      confirm_future;
  delegate_->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://example.com")),
      confirm_future.GetCallback());
  ASSERT_TRUE(act_future.IsReady());
  const std::string yield_id = act_future.Get().agent_yield().yield_id();

  proto::ResolveYieldRequest mismatched_request;
  mismatched_request.set_yield_id(yield_id);
  mismatched_request.mutable_user_confirmation()->set_permission_granted(true);
  base::test::TestFuture<proto::ResolveYieldResponse> invalid_future;
  yield_coordinator_.ResolveYield(task_id, mismatched_request,
                                  invalid_future.GetCallback());
  ASSERT_TRUE(invalid_future.IsReady());
  EXPECT_EQ(invalid_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
  EXPECT_FALSE(confirm_future.IsReady());

  proto::ResolveYieldRequest valid_request;
  valid_request.set_yield_id(yield_id);
  valid_request.mutable_navigation_confirmation()->set_permission_granted(true);
  base::test::TestFuture<proto::ResolveYieldResponse> valid_future;
  yield_coordinator_.ResolveYield(task_id, valid_request,
                                  valid_future.GetCallback());

  ASSERT_TRUE(confirm_future.IsReady());
  ASSERT_TRUE(confirm_future.Get()->result->is_permission_granted());
  EXPECT_TRUE(confirm_future.Get()->result->get_permission_granted());

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(valid_future.IsReady());
  EXPECT_EQ(valid_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateNavigationConfirmationTest,
       OpaqueOriginFailsClosedWithoutStoppingTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->SetState(ActorTask::State::kActing);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      confirm_future;
  delegate_->RequestToConfirmNavigation(task_id, url::Origin(),
                                        confirm_future.GetCallback());
  EXPECT_FALSE(confirm_future.IsReady());
  EXPECT_FALSE(act_future.IsReady());

  ASSERT_TRUE(confirm_future.Wait());
  ASSERT_TRUE(confirm_future.Get()->result->is_error_reason());
  EXPECT_EQ(confirm_future.Get()->result->get_error_reason(),
            webui::mojom::ConfirmationRequestErrorReason::
                kRequestPromiseNoSubscriber);
  EXPECT_TRUE(actor_service_->GetTask(task_id));

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateNavigationConfirmationTest,
       NoActiveActOrConcurrentYieldFailsClosedWithoutStoppingTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->SetState(ActorTask::State::kActing);

  // No active act.
  {
    base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
        confirm_future;
    delegate_->RequestToConfirmNavigation(
        task_id, url::Origin::Create(GURL("https://example.com")),
        confirm_future.GetCallback());
    EXPECT_FALSE(confirm_future.IsReady());
    ASSERT_TRUE(confirm_future.Wait());
    ASSERT_TRUE(confirm_future.Get()->result->is_error_reason());
    EXPECT_EQ(confirm_future.Get()->result->get_error_reason(),
              webui::mojom::ConfirmationRequestErrorReason::
                  kRequestPromiseNoSubscriber);
    EXPECT_TRUE(actor_service_->GetTask(task_id));
  }

  // Concurrent yield while a yield is already pending.
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      first_future;
  delegate_->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://first.example.com")),
      first_future.GetCallback());
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_AGENT);

  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      second_future;
  delegate_->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://second.example.com")),
      second_future.GetCallback());
  EXPECT_FALSE(second_future.IsReady());
  ASSERT_TRUE(second_future.Wait());
  ASSERT_TRUE(second_future.Get()->result->is_error_reason());
  EXPECT_EQ(second_future.Get()->result->get_error_reason(),
            webui::mojom::ConfirmationRequestErrorReason::
                kRequestPromiseNoSubscriber);
  EXPECT_FALSE(first_future.IsReady());
  EXPECT_TRUE(actor_service_->GetTask(task_id));

  // First yield still resolves cleanly.
  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(act_future.Get().agent_yield().yield_id());
  resolve_request.mutable_navigation_confirmation()->set_permission_granted(
      true);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  yield_coordinator_.ResolveYield(task_id, resolve_request,
                                  resolve_future.GetCallback());
  ASSERT_TRUE(first_future.IsReady());
  EXPECT_TRUE(first_future.Get()->result->get_permission_granted());
  CompleteOkAct(std::move(started_act));
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
}

struct NonActingNavigationConfirmationTestCase {
  const char* name;
  void (*transition)(ActorTask&);
  ActorTask::State expected_state;
};

class BrowserActuatorActorTaskDelegateNavigationConfirmationNonActingStateTest
    : public BrowserActuatorActorTaskDelegateNavigationConfirmationTest,
      public testing::WithParamInterface<
          NonActingNavigationConfirmationTestCase> {};

TEST_P(BrowserActuatorActorTaskDelegateNavigationConfirmationNonActingStateTest,
       FailsClosedWithoutYieldingOrStoppingTask) {
  const NonActingNavigationConfirmationTestCase& test_case = GetParam();
  TaskId task_id = CreateTaskAndRecordStateChanges();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);
  test_case.transition(*task);
  ASSERT_EQ(task->GetState(), test_case.expected_state);

  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      confirm_future;
  delegate_->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://example.com")),
      confirm_future.GetCallback());
  EXPECT_FALSE(confirm_future.IsReady());
  EXPECT_FALSE(act_future.IsReady());

  ASSERT_TRUE(confirm_future.Wait());
  ASSERT_TRUE(confirm_future.Get()->result->is_error_reason());
  EXPECT_EQ(confirm_future.Get()->result->get_error_reason(),
            webui::mojom::ConfirmationRequestErrorReason::
                kRequestPromiseNoSubscriber);
  EXPECT_EQ(task->GetState(), test_case.expected_state);
  EXPECT_FALSE(act_future.IsReady());

  CompleteOkAct(std::move(started_act));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    BrowserActuatorActorTaskDelegateNavigationConfirmationNonActingStateTest,
    testing::Values(
        NonActingNavigationConfirmationTestCase{
            .name = "Created",
            .transition = [](ActorTask&) {},
            .expected_state = ActorTask::State::kCreated,
        },
        NonActingNavigationConfirmationTestCase{
            .name = "Reflecting",
            .transition =
                [](ActorTask& task) {
                  task.SetState(ActorTask::State::kActing);
                  task.SetState(ActorTask::State::kReflecting);
                },
            .expected_state = ActorTask::State::kReflecting,
        },
        NonActingNavigationConfirmationTestCase{
            .name = "PausedByUser",
            .transition =
                [](ActorTask& task) {
                  task.SetState(ActorTask::State::kActing);
                  task.Pause(/*from_actor=*/false);
                },
            .expected_state = ActorTask::State::kPausedByUser,
        },
        NonActingNavigationConfirmationTestCase{
            .name = "PausedByActor",
            .transition =
                [](ActorTask& task) {
                  task.SetState(ActorTask::State::kActing);
                  task.Pause(/*from_actor=*/true);
                },
            .expected_state = ActorTask::State::kPausedByActor,
        },
        NonActingNavigationConfirmationTestCase{
            .name = "WaitingOnUserActorControl",
            .transition =
                [](ActorTask& task) {
                  task.SetState(ActorTask::State::kActing);
                  task.Interrupt(
                      /*retain_user_control=*/false,
                      ActorTask::InterruptReason::kWaitingUserConfirmation);
                },
            .expected_state = ActorTask::State::kWaitingOnUser,
        },
        NonActingNavigationConfirmationTestCase{
            .name = "WaitingOnUserUserControl",
            .transition =
                [](ActorTask& task) {
                  task.SetState(ActorTask::State::kActing);
                  task.Interrupt(
                      /*retain_user_control=*/true,
                      ActorTask::InterruptReason::kWaitingUserTakeOver);
                },
            .expected_state = ActorTask::State::kWaitingOnUser,
        }),
    [](const testing::TestParamInfo<NonActingNavigationConfirmationTestCase>&
           info) { return info.param.name; });

TEST_F(BrowserActuatorActorTaskDelegateNavigationConfirmationTest,
       StoppedTaskFailsClosedWithoutYielding) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->SetState(ActorTask::State::kActing);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
  ASSERT_EQ(actor_service_->GetTask(task_id), nullptr);

  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      confirm_future;
  delegate_->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://example.com")),
      confirm_future.GetCallback());
  EXPECT_FALSE(confirm_future.IsReady());
  EXPECT_FALSE(act_future.IsReady());
  ASSERT_TRUE(confirm_future.Wait());
  ASSERT_TRUE(confirm_future.Get()->result->is_error_reason());
  EXPECT_EQ(confirm_future.Get()->result->get_error_reason(),
            webui::mojom::ConfirmationRequestErrorReason::
                kRequestPromiseNoSubscriber);
  EXPECT_FALSE(act_future.IsReady());
}

TEST_F(BrowserActuatorActorTaskDelegateNavigationConfirmationTest,
       YieldExpirationDeliversNoSubscriberAndDrainsSilently) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->SetState(ActorTask::State::kActing);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      confirm_future;
  delegate_->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://example.com")),
      confirm_future.GetCallback());
  ASSERT_TRUE(act_future.IsReady());

  task_environment_.FastForwardBy(base::Seconds(60));
  ASSERT_TRUE(confirm_future.IsReady());
  ASSERT_TRUE(confirm_future.Get()->result->is_error_reason());
  EXPECT_EQ(confirm_future.Get()->result->get_error_reason(),
            webui::mojom::ConfirmationRequestErrorReason::
                kRequestPromiseNoSubscriber);

  // Draining completes silently without building a second response.
  int build_count = 0;
  yield_coordinator_.CompleteAct(
      std::move(started_act), [&build_count](const proto::ObservationConfig*) {
        ++build_count;
        proto::PerformActionsResponse response;
        response.set_status(proto::PerformActionsResponse::STATUS_OK);
        return response;
      });
  EXPECT_EQ(build_count, 0);

  // In-flight entry is released for subsequent acts.
  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  auto next_started = StartInFlightAct(task_id, next_act_future);
  CompleteOkAct(std::move(next_started));
  ASSERT_TRUE(next_act_future.IsReady());
  EXPECT_EQ(next_act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(BrowserActuatorActorTaskDelegateNavigationConfirmationTest,
       InvalidatePendingYieldDropsCallbackWithoutRunningIt) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->SetState(ActorTask::State::kActing);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  auto started_act = StartInFlightAct(task_id, act_future);

  bool callback_invoked = false;
  bool drop_guard_ran = false;
  base::ScopedClosureRunner drop_guard(
      base::BindLambdaForTesting([&]() { drop_guard_ran = true; }));

  delegate_->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://example.com")),
      base::BindOnce(
          [](bool* invoked, base::ScopedClosureRunner /*guard*/,
             webui::mojom::NavigationConfirmationResponsePtr) {
            *invoked = true;
          },
          &callback_invoked, std::move(drop_guard)));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_FALSE(drop_guard_ran);

  yield_coordinator_.InvalidatePendingYield(task_id);
  EXPECT_TRUE(drop_guard_ran);
  EXPECT_FALSE(callback_invoked);
  EXPECT_TRUE(actor_service_->GetTask(task_id));

  CompleteOkAct(std::move(started_act));
}

}  // namespace
}  // namespace actor
