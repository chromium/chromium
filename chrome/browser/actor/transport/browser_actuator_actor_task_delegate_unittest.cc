// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/browser_actuator_actor_task_delegate.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/autofill_selection_dialog_event_handler.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {
namespace {

class BrowserActuatorActorTaskDelegateTest : public testing::Test {
 public:
  BrowserActuatorActorTaskDelegateTest()
      : profile_(TestingProfile::Builder().Build()),
        actor_service_(ActorKeyedService::Get(profile_.get())),
        enterprise_policy_checker_(profile_.get()),
        delegate_(std::make_unique<BrowserActuatorActorTaskDelegate>(
            actor_service_)) {}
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
        TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator,
                       /*id=*/std::nullopt),
        &enterprise_policy_checker_, std::move(options));
  }

  void ExpectTaskStoppedWithChromeFailure() {
    EXPECT_EQ(recorded_stopped_reason_,
              ActorTask::StoppedReason::kChromeFailure);
    EXPECT_EQ(recorded_state_, ActorTask::State::kFailed);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<ActorKeyedService> actor_service_;
  ActorEnterprisePolicyChecker enterprise_policy_checker_;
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

// The dialog requests below cannot be served over transport yet. Each one must
// run its callback with a decline response, so the requesting tool unwinds, and
// stop the task with kChromeFailure, so the task fails instead of hanging. The
// response is posted, so the requesting tool is never re-entered.

TEST_F(BrowserActuatorActorTaskDelegateTest,
       CredentialSelectionDialogDeclinesAndStopsTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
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
  ExpectTaskStoppedWithChromeFailure();
}

TEST_F(BrowserActuatorActorTaskDelegateTest,
       UserConfirmationDialogDeclinesAndStopsTask) {
  for (bool for_blocklisted_origin : {false, true}) {
    SCOPED_TRACE(for_blocklisted_origin);
    TaskId task_id = CreateTaskAndRecordStateChanges();
    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        future;

    delegate_->RequestToShowUserConfirmationDialog(
        task_id, url::Origin::Create(GURL("https://example.com")),
        for_blocklisted_origin, future.GetCallback());
    EXPECT_FALSE(future.IsReady());

    ASSERT_TRUE(future.Wait());
    webui::mojom::UserConfirmationDialogResponsePtr response = future.Take();
    ASSERT_TRUE(response);
    ASSERT_TRUE(response->result->is_permission_granted());
    EXPECT_FALSE(response->result->get_permission_granted());
    ExpectTaskStoppedWithChromeFailure();
  }
}

// Navigation confirmation is temporarily auto-approved so navigations can
// complete: the callback gets permission granted and the task keeps running.
TEST_F(BrowserActuatorActorTaskDelegateTest,
       ConfirmNavigationAutoApprovesWithoutStoppingTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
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
  EXPECT_TRUE(actor_service_->GetTask(task_id));
}

TEST_F(BrowserActuatorActorTaskDelegateTest,
       AutofillSuggestionsDialogDeclinesAndStopsTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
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
                kNoActorTaskDelegate);
  ExpectTaskStoppedWithChromeFailure();
}

TEST_F(BrowserActuatorActorTaskDelegateTest,
       GmailOtpOptInDialogDeclinesAndStopsTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
  base::test::TestFuture<webui::mojom::GmailOtpOptInResultPtr> future;

  delegate_->RequestToShowGmailOtpOptInDialog(task_id, future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  ASSERT_TRUE(future.Wait());
  webui::mojom::GmailOtpOptInResultPtr result = future.Take();
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->is_error_reason());
  EXPECT_EQ(result->get_error_reason(),
            webui::mojom::GmailOtpErrorReason::kRequestPromiseNoSubscriber);
  ExpectTaskStoppedWithChromeFailure();
}

TEST_F(BrowserActuatorActorTaskDelegateTest,
       GmailOtpConfirmationDialogDeclinesAndStopsTask) {
  TaskId task_id = CreateTaskAndRecordStateChanges();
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
// delegate cancels posted `RespondAndStopTask()` closures via weak pointer so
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

TEST_F(BrowserActuatorActorTaskDelegateTest,
       RespondDestroyingDelegateDoesNotCrashOrStopTask) {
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
  EXPECT_TRUE(actor_service_->GetTask(task_id));
}

}  // namespace
}  // namespace actor
