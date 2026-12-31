// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/tools/model/attempt_login_tool.h"

#import <memory>
#import <optional>
#import <utility>
#import <vector>

#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/block_types.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/run_loop.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/types/expected.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/autofill/core/browser/actor/actor_form_filling_service.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/password_manager/core/browser/actor_login/actor_login_service.h"
#import "components/password_manager/core/browser/actor_login/actor_login_types.h"
#import "components/password_manager/ios/actor_login/actor_login_tool_delegate.h"
#import "components/password_manager/ios/shared_password_controller.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/test/fake_actor_task_intervention_delegate.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_form_suggestion.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_task_form_filling_handler.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/fake_tool_delegate.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/tool_delegate.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/passwords/model/actor_login/ios_chrome_actor_login_delegate_client.h"
#import "ios/chrome/browser/passwords/model/password_tab_helper.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace actor {

namespace {

// A fake implementation of actor_login::ActorLoginService used to mock
// credentials retrieval and login attempts in unit tests.
class FakeActorLoginService : public actor_login::ActorLoginService {
 public:
  FakeActorLoginService() = default;
  ~FakeActorLoginService() override = default;

  void GetCredentials(
      actor_login::ActorLoginDelegateClient* client,
      bool has_sign_in_with_google_button,
      scoped_refptr<actor_login::ActorLoginQualityLoggerInterface> mqls_logger,
      actor_login::CredentialsOrErrorReply callback) override {
    if (get_credentials_error_.has_value()) {
      std::move(callback).Run(base::unexpected(*get_credentials_error_));
    } else {
      std::move(callback).Run(credentials_);
    }
  }

  void AttemptLogin(
      actor_login::ActorLoginDelegateClient* client,
      const actor_login::Credential& credential,
      bool should_store_permission,
      scoped_refptr<actor_login::ActorLoginQualityLoggerInterface> mqls_logger,
      base::TimeTicks attempt_login_tool_start_time,
      actor_login::FrameFillingStartedCallback frame_filling_started_cb,
      actor_login::LoginStatusResultOrErrorReply done_callback,
      base::WeakPtr<actor_login::ActionSequenceDelegate>
          action_sequence_delegate) override {
    attempt_login_called_ = true;
    attempted_credentials_.push_back(credential);
    attempted_should_store_permission_ = should_store_permission;

    if (expected_attempt_login_results_.empty()) {
      ADD_FAILURE() << "AttemptLogin called more times than configured in "
                       "expected_attempt_login_results_.";
      std::move(done_callback)
          .Run(actor_login::LoginStatusResult::kErrorNoFillableFields);
      return;
    }

    actor_login::LoginStatusResult result =
        expected_attempt_login_results_.front();
    expected_attempt_login_results_.erase(
        expected_attempt_login_results_.begin());
    std::move(done_callback).Run(result);
  }

  void AuthorizeFilling(
      actor_login::ActorLoginDelegateClient* client,
      const actor_login::Credential& credential,
      base::WeakPtr<password_manager::PasswordManagerDriver> target_frame,
      actor_login::PasswordOrErrorReply callback) override {
    // Not used by the tool under test.
    std::move(callback).Run(
        base::unexpected(actor_login::AuthorizeFillingError::kFeatureDisabled));
  }

  // Configures the sequential results returned by `AttemptLogin`.
  void SetSequentialResults(
      std::vector<actor_login::LoginStatusResult> results) {
    expected_attempt_login_results_ = std::move(results);
  }

  // The mock list of credentials returned by GetCredentials.
  std::vector<actor_login::Credential> credentials_;

  // The mock error returned by GetCredentials, if set.
  std::optional<actor_login::ActorLoginError> get_credentials_error_;

  // Tracks whether `AttemptLogin` has been called during execution.
  bool attempt_login_called_ = false;

  // Stores credentials passed to AttemptLogin in chronological order.
  std::vector<actor_login::Credential> attempted_credentials_;

  // Stores whether the last AttemptLogin call requested storing the permission.
  bool attempted_should_store_permission_;

  // Sequential results for `AttemptLogin`. Each `AttemptLogin` call pops the
  // front element. Calling `AttemptLogin` when empty triggers a test failure.
  std::vector<actor_login::LoginStatusResult> expected_attempt_login_results_;
};

}  // namespace

class AttemptLoginToolTest : public PlatformTest {
 public:
  AttemptLoginToolTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    BrowserList* browser_list =
        BrowserListFactory::GetForProfile(profile_.get());
    browser_list->AddBrowser(browser_.get());
    // Create a navigation manager.
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager->SetBrowserState(profile_.get());

    auto fake_service = std::make_unique<FakeActorLoginService>();
    fake_actor_login_service_ptr_ = fake_service.get();

    auto form_filling_handler = ActorTaskFormFillingHandler::CreateForTesting(
        ActorTaskId(1), std::move(fake_service), nullptr,
        /*favicon_loader=*/nullptr);
    intervention_delegate_ = [[FakeActorTaskInterventionDelegate alloc] init];
    form_filling_handler->SetInterventionDelegateForTesting(
        intervention_delegate_);
    form_filling_handler_ptr_ = form_filling_handler.get();

    delegate_.set_form_filling_handler(std::move(form_filling_handler));
  }

  base::expected<std::unique_ptr<AttemptLoginTool>, ToolExecutionResult>
  CreateToolAndValidate(
      const optimization_guide::proto::AttemptLoginAction& action,
      web::WebState* web_state) {
    std::unique_ptr<AttemptLoginTool> tool =
        AttemptLoginTool::Create(web_state->GetWeakPtr(), action, &delegate_);
    CHECK(tool);
    base::test::TestFuture<ToolExecutionResult> validate_future;
    tool->Validate(validate_future.GetCallback());
    if (!validate_future.Get().IsOk()) {
      return base::unexpected(validate_future.Get());
    }
    return tool;
  }

  // Retrieves the web state list for the current test browser.
  WebStateList* GetWebStateList() { return browser_->GetWebStateList(); }

  // Helper method to add a new tab the tool will actuate upon.
  web::FakeWebState* CreateAndInsertWebState() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager->SetBrowserState(profile_.get());

    // Create navigation item and hold it to avoid dangling pointer.
    navigation_item_ = web::NavigationItem::Create();
    navigation_manager->SetVisibleItem(navigation_item_.get());

    web_state->SetNavigationManager(std::move(navigation_manager));
    web_state->SetWebFramesManager(
        web::ContentWorld::kIsolatedWorld,
        std::make_unique<web::FakeWebFramesManager>());
    PasswordTabHelper::CreateForWebState(web_state.get());
    IOSChromeActorLoginDelegateClient::CreateForWebState(web_state.get());
    web::FakeWebState* web_state_ptr = web_state.get();
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::AtIndex(0).Activate());
    return web_state_ptr;
  }

  FakeActorLoginService* fake_actor_login_service() {
    return fake_actor_login_service_ptr_;
  }

  ActorTaskFormFillingHandler* form_filling_handler() {
    return form_filling_handler_ptr_;
  }

  FakeActorTaskInterventionDelegate* intervention_delegate() {
    return intervention_delegate_;
  }

  FakeToolDelegate& tool_delegate() { return delegate_; }

  void TearDown() override {
    [mock_password_controller_ stopMocking];
    mock_password_controller_ = nil;
    captured_no_forms_found_handler_ = nil;
    PlatformTest::TearDown();
  }

  void CloseAllWebStatesHelper() {
    CloseAllWebStates(*GetWebStateList(),
                      WebStateList::ClosingReason::kDefault);
  }

  void FastForwardBy(base::TimeDelta delta) {
    task_environment_.FastForwardBy(delta);
  }

  void CancelToolAndRefocus(AttemptLoginTool* tool,
                            base::WeakPtr<web::WebState> web_state,
                            base::OnceClosure callback) {
    tool->Cancel();
    if (web_state) {
      web_state->WasShown();
    }
    std::move(callback).Run();
  }

  // Stubs SharedPasswordController on `web_state` to intercept page reparse
  // requests and capture the no-forms-found handler.
  void MockReparseForms(web::WebState* web_state) {
    SharedPasswordController* controller =
        PasswordTabHelper::FromWebState(web_state)
            ->GetSharedPasswordController();
    mock_password_controller_ = OCMPartialMock(controller);

    OCMStub([mock_password_controller_
                actorLoginToolRescansFormsInWebState:(web::WebState*)
                                                         [OCMArg anyPointer]
                                 noFormsFoundHandler:[OCMArg any]])
        .andDo(^(NSInvocation* invocation) {
          reparse_call_count_++;
          __unsafe_unretained ProceduralBlock handler = nil;
          [invocation getArgument:&handler atIndex:3];
          captured_no_forms_found_handler_ = [handler copy];
        });
  }

  // Completes the pending reparse request. When `forms_found` is true the
  // production delegate deliberately stays silent and the result is delivered
  // through the `PasswordFormCache` observer, so only `tool` is notified.
  // Otherwise the captured no-forms-found handler is invoked.
  [[nodiscard]] testing::AssertionResult CompleteReparse(
      BOOL forms_found,
      AttemptLoginTool* tool = nullptr) {
    if (!captured_no_forms_found_handler_) {
      return testing::AssertionFailure()
             << "captured_no_forms_found_handler_ is nil (no pending reparse "
                "request).";
    }
    if (forms_found) {
      captured_no_forms_found_handler_ = nil;
      if (tool) {
        tool->OnPasswordFormParsed(nullptr);
      }
    } else {
      std::exchange(captured_no_forms_found_handler_, nil)();
    }
    return testing::AssertionSuccess();
  }

  int reparse_call_count() const { return reparse_call_count_; }

  // Returns whether `tool` is registered with the `PasswordFormCache` or any of
  // its `PasswordFormManager`s. The cast disambiguates `IsInObserverList()`,
  // which is also inherited through `WebStateObserver`.
  static bool IsObservingFormCache(AttemptLoginTool* tool) {
    return static_cast<password_manager::PasswordFormManagerObserver*>(tool)
        ->IsInObserverList();
  }

 private:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::NavigationItem> navigation_item_;
  std::unique_ptr<TestBrowser> browser_;
  FakeToolDelegate delegate_;
  raw_ptr<FakeActorLoginService> fake_actor_login_service_ptr_ = nullptr;
  raw_ptr<ActorTaskFormFillingHandler> form_filling_handler_ptr_ = nullptr;
  FakeActorTaskInterventionDelegate* intervention_delegate_;
  id mock_password_controller_ = nil;
  ProceduralBlock captured_no_forms_found_handler_ = nil;
  int reparse_call_count_ = 0;
};

// Tests that creating the tool succeeds when given a valid tab ID corresponding
// to an active WebState.
TEST_F(AttemptLoginToolTest, Create_Success) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  base::expected<std::unique_ptr<AttemptLoginTool>, ToolExecutionResult>
      result = CreateToolAndValidate(action, web_state);

  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(result.value()->GetToolType(), ToolType::kAttemptLogin);
  EXPECT_EQ(result.value()->GetTargetWebState().get(),
            GetWebStateList()->GetWebStateAt(0));
}

// Tests that execution fails and returns kTabWentAway if the target WebState is
// destroyed before execution starts.
TEST_F(AttemptLoginToolTest, Execute_NoWebState) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  // Destroy WebState.
  CloseAllWebStatesHelper();

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());
  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kTabWentAway);
}

// Tests that execution propagates appropriate ActionResults when the login
// service fails to fetch matching credentials (e.g. kLoginTooManyRequests).
TEST_F(AttemptLoginToolTest, Execute_GetCredentialsError) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  fake_actor_login_service()->get_credentials_error_ =
      actor_login::ActorLoginError::kServiceBusy;

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());
  EXPECT_EQ(future.Get().code(),
            mojom::ActionResultCode::kLoginTooManyRequests);
}

// Tests that execution returns kLoginNoCredentialsAvailable if there are no
// stored credentials for the page origin in password manager.
TEST_F(AttemptLoginToolTest, Execute_GetCredentialsEmpty) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  fake_actor_login_service()->credentials_ = {};

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());
  ToolExecutionResult execution_result = future.Take();
  EXPECT_EQ(execution_result.code(),
            mojom::ActionResultCode::kLoginNoCredentialsAvailable);
  EXPECT_FALSE(execution_result.requests_takeover());
}

// Tests that execution requests direct user takeover with a
// `kLoginNoCredentialsAvailable` fallback if the user declines to select a
// credential.
TEST_F(AttemptLoginToolTest, Execute_UserDeclinesCredential) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state_ptr = CreateAndInsertWebState();
  action.set_tab_id(web_state_ptr->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state_ptr);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = false;
  fake_actor_login_service()->credentials_ = {cred};

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  // Trigger the user declining the credential (choosing manual sign-in).
  ASSERT_TRUE(intervention_delegate().selectFromSuggestionsCalled);
  [intervention_delegate() runCompletionWithSuggestion:nil
                                 shouldStorePermission:false];

  ToolExecutionResult execution_result = future.Take();
  EXPECT_FALSE(execution_result.IsOk());
  EXPECT_EQ(execution_result.code(), mojom::ActionResultCode::kTaskPaused);
  ASSERT_TRUE(execution_result.requests_takeover());
  EXPECT_EQ(execution_result.TakeoverFallbackResult().code(),
            mojom::ActionResultCode::kLoginNoCredentialsAvailable);
}

// Tests that execution returns `kActorUiError` if the intervention delegate
// fails to show the credential prompt.
TEST_F(AttemptLoginToolTest, Execute_DelegateFailsCredentialPrompt) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state_ptr = CreateAndInsertWebState();
  action.set_tab_id(web_state_ptr->GetUniqueIdentifier().identifier());

  base::expected<std::unique_ptr<AttemptLoginTool>, ToolExecutionResult>
      result = CreateToolAndValidate(action, web_state_ptr);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = false;
  fake_actor_login_service()->credentials_ = {cred};

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  ASSERT_TRUE(intervention_delegate().selectFromSuggestionsCalled);
  [intervention_delegate()
      failSuggestionSelectionWithError:InterventionDelegateError::kUnsupported];

  ToolExecutionResult execution_result = future.Take();
  EXPECT_EQ(execution_result.code(), mojom::ActionResultCode::kActorUiError);
  EXPECT_FALSE(execution_result.requests_takeover());
}

// Tests that cancelling the tool while the credential prompt is shown dismisses
// the prompt, so that the next prompt can be shown.
TEST_F(AttemptLoginToolTest, Cancel_DropsPendingCredentialPrompt) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state_ptr = CreateAndInsertWebState();
  action.set_tab_id(web_state_ptr->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state_ptr);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = false;
  fake_actor_login_service()->credentials_ = {cred};

  tool->Execute(base::DoNothing());
  ASSERT_TRUE(intervention_delegate().hasPendingSuggestionSelection);

  tool->Cancel();
  EXPECT_TRUE(intervention_delegate().cancelSuggestionSelectionCalled);

  base::test::TestFuture<base::expected<std::optional<CredentialWithPermission>,
                                        ToolExecutionResult>>
      next_prompt;
  form_filling_handler()->PromptToSelectCredential({cred},
                                                   next_prompt.GetCallback());
  [intervention_delegate() runCompletionWithSuggestion:nil];
  ASSERT_TRUE(next_prompt.Get().has_value());
  EXPECT_FALSE(next_prompt.Get().value().has_value());
}

// Tests that an answer to a credential prompt arriving after the tool is
// cancelled is ignored.
TEST_F(AttemptLoginToolTest, Cancel_IgnoresLateCredentialAnswer) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state_ptr = CreateAndInsertWebState();
  action.set_tab_id(web_state_ptr->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state_ptr);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = false;
  fake_actor_login_service()->credentials_ = {cred};

  tool->Execute(base::DoNothing());
  ASSERT_TRUE(intervention_delegate().hasPendingSuggestionSelection);

  // Detach the delegate so that it keeps its completion, as a detached delegate
  // would.
  form_filling_handler()->SetInterventionDelegateForTesting(nil);
  tool->Cancel();

  // Answer the dropped prompt; it must not reach the handler's `CHECK`.
  [intervention_delegate()
      runCompletionWithSuggestion:intervention_delegate()
                                      .promptedSuggestions.firstObject];
}

// Tests that execution automatically selects and logs in using a credential
// that has persistent permission without prompting the user, and does not
// enqueue a follow-up click when no `login_targets` are provided.
TEST_F(AttemptLoginToolTest,
       Execute_PersistentCredentialDirectSelect_NoLoginTargets_Success) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;

  fake_actor_login_service()->credentials_ = {cred};
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kSuccessUsernameAndPasswordFilled});

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());
  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kOk);
  EXPECT_TRUE(fake_actor_login_service()->attempt_login_called_);
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.front().id,
            cred.id);
  EXPECT_TRUE(fake_actor_login_service()->attempted_should_store_permission_);
  EXPECT_TRUE(tool_delegate().enqueued_followup_actions().empty());
}

// Tests that execution automatically selects and logs in using a credential
// that has persistent permission, and enqueues a follow-up click when a
// `PASSWORD_FORM_SUBMIT` login target is provided.
TEST_F(AttemptLoginToolTest,
       Execute_PersistentCredentialDirectSelect_WithLoginTarget_Success) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  const int32_t tab_id = web_state->GetUniqueIdentifier().identifier();
  action.set_tab_id(tab_id);

  optimization_guide::proto::AttemptLoginAction_LoginTarget* login_target =
      action.add_login_targets();
  login_target->set_login_type(
      optimization_guide::proto::AttemptLoginAction_LoginTarget::
          PASSWORD_FORM_SUBMIT);
  login_target->mutable_target()->set_content_node_id(42);
  login_target->mutable_target()
      ->mutable_document_identifier()
      ->set_serialized_token("main_frame_doc");

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;

  fake_actor_login_service()->credentials_ = {cred};
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kSuccessUsernameAndPasswordFilled});

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());
  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kOk);
  EXPECT_FALSE(future.Get().requires_page_stabilization());
  EXPECT_TRUE(fake_actor_login_service()->attempt_login_called_);
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.front().id,
            cred.id);
  EXPECT_TRUE(fake_actor_login_service()->attempted_should_store_permission_);

  ASSERT_EQ(tool_delegate().enqueued_followup_actions().size(), 1u);
  const ActorToolRequest& followup =
      *tool_delegate().enqueued_followup_actions()[0];
  EXPECT_EQ(followup.GetToolType(), ToolType::kClick);
  const optimization_guide::proto::ClickAction& click =
      followup.action().click();
  EXPECT_EQ(click.tab_id(), tab_id);
  EXPECT_EQ(click.click_type(), optimization_guide::proto::ClickAction::LEFT);
  EXPECT_EQ(click.click_count(),
            optimization_guide::proto::ClickAction::SINGLE);
  EXPECT_EQ(click.target().content_node_id(), 42);
  EXPECT_EQ(click.target().document_identifier().serialized_token(),
            "main_frame_doc");
}

// Tests that when login requires device re-authentication, the tool waits for
// the WebState to become active (visible) before retrying login, and succeeds
// when the WebState is shown.
TEST_F(AttemptLoginToolTest, Execute_DeviceReauthRequired_Shown_Retry_Success) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state_ptr = CreateAndInsertWebState();
  action.set_tab_id(web_state_ptr->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state_ptr);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = false;

  fake_actor_login_service()->credentials_ = {cred};
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorDeviceReauthRequired,
       actor_login::LoginStatusResult::kSuccessUsernameAndPasswordFilled});

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  // Execute shouldn't have completed yet because we are waiting on focus.
  EXPECT_FALSE(future.IsReady());

  // Trigger the user selecting the credential.
  ASSERT_TRUE(intervention_delegate().selectFromSuggestionsCalled);
  ASSERT_EQ(1u, intervention_delegate().promptedSuggestions.count);
  [intervention_delegate()
      runCompletionWithSuggestion:intervention_delegate().promptedSuggestions[0]
            shouldStorePermission:false];

  // Still not completed because the first attempt returned
  // kErrorDeviceReauthRequired and we are waiting on focus.
  EXPECT_FALSE(future.IsReady());

  // Simulate tab focus/visible again.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&web::WebState::WasShown, web_state_ptr->GetWeakPtr()));

  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kOk);
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.size(), 2u);
}

// Tests that if the WebState is destroyed while waiting for device
// re-authentication, the tool correctly exits with a kTabWentAway code.
TEST_F(AttemptLoginToolTest, Execute_DeviceReauthRequired_WebStateDestroyed) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = false;

  fake_actor_login_service()->credentials_ = {cred};
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorDeviceReauthRequired});

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  // Trigger the user selecting the credential.
  ASSERT_TRUE(intervention_delegate().selectFromSuggestionsCalled);
  ASSERT_EQ(1u, intervention_delegate().promptedSuggestions.count);
  [intervention_delegate()
      runCompletionWithSuggestion:intervention_delegate().promptedSuggestions[0]
            shouldStorePermission:false];

  EXPECT_FALSE(future.IsReady());

  // Simulate web state destroyed.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&AttemptLoginToolTest::CloseAllWebStatesHelper,
                                base::Unretained(this)));
  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kTabWentAway);
}

// Tests that cancelling the tool while it is waiting for device
// re-authentication correctly tears down observations and stops future login
// attempts.
TEST_F(AttemptLoginToolTest, Execute_DeviceReauthRequired_Cancel) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state_ptr = CreateAndInsertWebState();
  action.set_tab_id(web_state_ptr->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state_ptr);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = false;

  fake_actor_login_service()->credentials_ = {cred};
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorDeviceReauthRequired});

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  // Trigger the user selecting the credential.
  ASSERT_TRUE(intervention_delegate().selectFromSuggestionsCalled);
  ASSERT_EQ(1u, intervention_delegate().promptedSuggestions.count);
  [intervention_delegate()
      runCompletionWithSuggestion:intervention_delegate().promptedSuggestions[0]
            shouldStorePermission:false];

  EXPECT_FALSE(future.IsReady());

  // Cancel execution, and simulate re-focusing.
  base::test::TestFuture<void> cancel_future;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&AttemptLoginToolTest::CancelToolAndRefocus,
                     base::Unretained(this), base::Unretained(tool.get()),
                     web_state_ptr->GetWeakPtr(), cancel_future.GetCallback()));
  EXPECT_TRUE(cancel_future.Wait());

  // Since we cancelled, AttemptLogin should not have been called a second time.
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.size(), 1u);
}

// Tests that if the page changes (e.g. user navigates away) while the
// credential selection prompt is showing, the tool completes with
// kLoginPageChangedDuringSelection.
TEST_F(AttemptLoginToolTest, Execute_PageChangedDuringSelection) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state_ptr = CreateAndInsertWebState();
  action.set_tab_id(web_state_ptr->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state_ptr);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = false;

  fake_actor_login_service()->credentials_ = {cred};

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  // Simulate a page change by updating the visible navigation item on the
  // manager.
  auto new_navigation_item = web::NavigationItem::Create();
  new_navigation_item->SetURL(GURL("https://different-page.com"));
  auto* fake_nav_manager = static_cast<web::FakeNavigationManager*>(
      web_state_ptr->GetNavigationManager());
  fake_nav_manager->SetVisibleItem(new_navigation_item.get());

  // Trigger the user selecting the credential.
  ASSERT_TRUE(intervention_delegate().selectFromSuggestionsCalled);
  ASSERT_EQ(1u, intervention_delegate().promptedSuggestions.count);
  [intervention_delegate()
      runCompletionWithSuggestion:intervention_delegate().promptedSuggestions[0]
            shouldStorePermission:false];
  EXPECT_EQ(future.Get().code(),
            mojom::ActionResultCode::kLoginPageChangedDuringSelection);
}

// Tests that when the initial login attempt returns kErrorNoSigninForm, the
// tool requests a page reparse via ActorLoginToolDelegate and retries login
// upon discovering forms.
TEST_F(AttemptLoginToolTest, Execute_NoSigninForm_ReparseSuccess_RetriesLogin) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};

  // Configure first attempt to return kErrorNoSigninForm, and retry to succeed.
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorNoSigninForm,
       actor_login::LoginStatusResult::kSuccessUsernameAndPasswordFilled});

  MockReparseForms(web_state);

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  EXPECT_FALSE(future.IsReady());
  // The tool observes the `PasswordFormCache` for the rescan result.
  EXPECT_TRUE(IsObservingFormCache(tool.get()));

  // Verifies that WasShown called during an active reparse is ignored and does
  // not trigger a premature login attempt.
  tool->WasShown(web_state);
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.size(), 1u);

  // Complete reparse with forms found and parsed.
  ASSERT_TRUE(CompleteReparse(YES, tool.get()));

  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kOk);
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.size(), 2u);
  EXPECT_EQ(reparse_call_count(), 1);
  EXPECT_FALSE(IsObservingFormCache(tool.get()));
}

// Tests that when a reparse returns NO (no forms found), the tool exits with
// `kLoginNotLoginPage` without retrying login.
TEST_F(AttemptLoginToolTest, Execute_NoSigninForm_ReparseNoFormsFound) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};

  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorNoSigninForm});

  MockReparseForms(web_state);

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  EXPECT_FALSE(future.IsReady());

  // Complete reparse with NO forms found.
  ASSERT_TRUE(CompleteReparse(NO));

  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kLoginNotLoginPage);
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.size(), 1u);
  EXPECT_EQ(reparse_call_count(), 1);
  EXPECT_FALSE(IsObservingFormCache(tool.get()));
}

// Tests that when form reparse does not complete within the timeout, the timer
// triggers and finishes execution with kLoginNotLoginPage.
TEST_F(AttemptLoginToolTest, Execute_NoSigninForm_ReparseTimeout) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};

  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorNoSigninForm});

  MockReparseForms(web_state);

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  EXPECT_FALSE(future.IsReady());

  // Fast forward past kReparseTimeout (1 second).
  FastForwardBy(base::Seconds(1));

  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kLoginNotLoginPage);
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.size(), 1u);
  EXPECT_EQ(reparse_call_count(), 1);

  // Verifies that a late reparse completion callback arriving after the timeout
  // has fired is safely dropped and does not trigger another login attempt.
  ASSERT_TRUE(CompleteReparse(YES, tool.get()));
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.size(), 1u);
}

// Tests that the tool only attempts reparse once and does not loop if the retry
// attempt also returns kErrorNoSigninForm.
TEST_F(AttemptLoginToolTest, Execute_NoSigninForm_OnlyReparsesOnce) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};

  // Both attempts return kErrorNoSigninForm.
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorNoSigninForm,
       actor_login::LoginStatusResult::kErrorNoSigninForm});

  MockReparseForms(web_state);

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  ASSERT_TRUE(CompleteReparse(YES, tool.get()));

  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kLoginNotLoginPage);
  EXPECT_EQ(reparse_call_count(), 1);
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.size(), 2u);
}

// Tests that when DOM extraction succeeds (discovers forms) but form parsing
// does not complete within the timeout, the timer triggers and exits with
// kLoginNotLoginPage.
TEST_F(AttemptLoginToolTest,
       Execute_NoSigninForm_ReparseDomFoundForms_ParsingTimesOut) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};

  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorNoSigninForm});

  MockReparseForms(web_state);

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  EXPECT_FALSE(future.IsReady());

  // Complete DOM extraction with forms found, but do not emit
  // OnPasswordFormParsed.
  ASSERT_TRUE(CompleteReparse(YES));

  // Still waiting for OnPasswordFormParsed.
  EXPECT_FALSE(future.IsReady());

  // Fast forward past kReparseTimeout (1 second).
  FastForwardBy(base::Seconds(1));

  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kLoginNotLoginPage);
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.size(), 1u);
  EXPECT_EQ(reparse_call_count(), 1);
}

// Tests that cancelling the tool while waiting for reparse cleans up state and
// prevents subsequent callbacks from retrying.
TEST_F(AttemptLoginToolTest, Execute_NoSigninForm_CancelDuringReparse) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};

  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorNoSigninForm});

  MockReparseForms(web_state);

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  EXPECT_FALSE(future.IsReady());
  EXPECT_TRUE(IsObservingFormCache(tool.get()));

  tool->Cancel();
  EXPECT_FALSE(IsObservingFormCache(tool.get()));

  // Invoke completion after cancellation.
  ASSERT_TRUE(CompleteReparse(YES, tool.get()));

  // Advance timer as well.
  FastForwardBy(base::Seconds(1));

  // Verify only the 1 initial attempt happened and no crash occurred.
  EXPECT_EQ(fake_actor_login_service()->attempted_credentials_.size(), 1u);
  EXPECT_EQ(reparse_call_count(), 1);
}

// Tests that destroying the tool while waiting for reparse, without calling
// `Cancel()`, unregisters it from the `PasswordFormCache`.
TEST_F(AttemptLoginToolTest, Execute_NoSigninForm_DestroyedDuringReparse) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};

  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorNoSigninForm});

  MockReparseForms(web_state);

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  EXPECT_FALSE(future.IsReady());
  ASSERT_TRUE(IsObservingFormCache(tool.get()));

  // `~AttemptLoginTool()` DCHECKs that the tool left every observer list.
  tool.reset();
}

// Tests that if the WebState is destroyed while waiting for reparse, execution
// terminates with kTabWentAway.
TEST_F(AttemptLoginToolTest,
       Execute_NoSigninForm_WebStateDestroyedDuringReparse) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};

  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorNoSigninForm});

  MockReparseForms(web_state);

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());

  EXPECT_FALSE(future.IsReady());

  // Destroy WebState.
  CloseAllWebStatesHelper();

  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kTabWentAway);
  EXPECT_EQ(reparse_call_count(), 1);
}

// Tests that DebugString returns the expected string.
TEST_F(AttemptLoginToolTest, DebugString) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());
  EXPECT_EQ(tool->DebugString(), "AttemptLoginTool");
}

// Tests that `Validate()` fails with `kArgumentsInvalid` when a `login_targets`
// entry is missing `login_type`.
TEST_F(AttemptLoginToolTest,
       Validate_MissingLoginType_ReturnsArgumentsInvalid) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  optimization_guide::proto::AttemptLoginAction_LoginTarget* login_target =
      action.add_login_targets();
  login_target->mutable_target()->mutable_coordinate()->set_x(10);
  login_target->mutable_target()->mutable_coordinate()->set_y(20);

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code(), mojom::ActionResultCode::kArgumentsInvalid);
}

// Tests that `Validate()` fails with `kArgumentsInvalid` when a `login_targets`
// entry is missing `target`.
TEST_F(AttemptLoginToolTest, Validate_MissingTarget_ReturnsArgumentsInvalid) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  optimization_guide::proto::AttemptLoginAction_LoginTarget* login_target =
      action.add_login_targets();
  login_target->set_login_type(
      optimization_guide::proto::AttemptLoginAction_LoginTarget::
          PASSWORD_FORM_SUBMIT);

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code(), mojom::ActionResultCode::kArgumentsInvalid);
}

// Tests that `Validate()` fails with `kArgumentsInvalid` when a `login_targets`
// entry has an incomplete `ActionTarget` (node ID without document identifier).
TEST_F(AttemptLoginToolTest, Validate_InvalidTarget_ReturnsArgumentsInvalid) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  optimization_guide::proto::AttemptLoginAction_LoginTarget* login_target =
      action.add_login_targets();
  login_target->set_login_type(
      optimization_guide::proto::AttemptLoginAction_LoginTarget::
          PASSWORD_FORM_SUBMIT);
  login_target->mutable_target()->set_content_node_id(42);

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().code(), mojom::ActionResultCode::kArgumentsInvalid);
}

// Tests that unsupported or unknown `login_targets` types (including
// `FEDERATED_GOOGLE_SIGNIN`) are ignored during validation and do not enqueue a
// follow-up click when executed without a `PASSWORD_FORM_SUBMIT` target.
TEST_F(AttemptLoginToolTest, Validate_UnsupportedLoginTypesIgnored_Success) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());

  optimization_guide::proto::AttemptLoginAction_LoginTarget* federated_target =
      action.add_login_targets();
  federated_target->set_login_type(
      optimization_guide::proto::AttemptLoginAction_LoginTarget::
          FEDERATED_GOOGLE_SIGNIN);
  federated_target->mutable_target()->mutable_coordinate()->set_x(10);
  federated_target->mutable_target()->mutable_coordinate()->set_y(20);

  optimization_guide::proto::AttemptLoginAction_LoginTarget* unknown_target =
      action.add_login_targets();
  unknown_target->set_login_type(
      optimization_guide::proto::AttemptLoginAction_LoginTarget::
          UNKNOWN_LOGIN_TYPE);
  unknown_target->mutable_target()->mutable_coordinate()->set_x(30);
  unknown_target->mutable_target()->mutable_coordinate()->set_y(40);

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kSuccessUsernameAndPasswordFilled});

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());
  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kOk);
  EXPECT_TRUE(tool_delegate().enqueued_followup_actions().empty());
}

// Tests that when multiple `login_targets` are provided (including multiple
// `PASSWORD_FORM_SUBMIT` targets and a federated target), the follow-up click
// targets the last `PASSWORD_FORM_SUBMIT` entry.
TEST_F(AttemptLoginToolTest,
       Execute_MultipleLoginTargets_EnqueuesLastPasswordButtonClick) {
  optimization_guide::proto::AttemptLoginAction action;
  web::FakeWebState* web_state = CreateAndInsertWebState();
  const int32_t tab_id = web_state->GetUniqueIdentifier().identifier();
  action.set_tab_id(tab_id);

  optimization_guide::proto::AttemptLoginAction_LoginTarget*
      first_password_target = action.add_login_targets();
  first_password_target->set_login_type(
      optimization_guide::proto::AttemptLoginAction_LoginTarget::
          PASSWORD_FORM_SUBMIT);
  first_password_target->mutable_target()->set_content_node_id(7);
  first_password_target->mutable_target()
      ->mutable_document_identifier()
      ->set_serialized_token("earlier_doc");

  optimization_guide::proto::AttemptLoginAction_LoginTarget* password_target =
      action.add_login_targets();
  password_target->set_login_type(
      optimization_guide::proto::AttemptLoginAction_LoginTarget::
          PASSWORD_FORM_SUBMIT);
  password_target->mutable_target()->set_content_node_id(42);
  password_target->mutable_target()
      ->mutable_document_identifier()
      ->set_serialized_token("main_frame_doc");

  // Also include a federated target to verify `PASSWORD_FORM_SUBMIT` is used.
  optimization_guide::proto::AttemptLoginAction_LoginTarget* federated_target =
      action.add_login_targets();
  federated_target->set_login_type(
      optimization_guide::proto::AttemptLoginAction_LoginTarget::
          FEDERATED_GOOGLE_SIGNIN);
  federated_target->mutable_target()->mutable_coordinate()->set_x(10);
  federated_target->mutable_target()->mutable_coordinate()->set_y(20);

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kSuccessUsernameAndPasswordFilled});

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());
  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kOk);
  EXPECT_FALSE(future.Get().requires_page_stabilization());

  ASSERT_EQ(tool_delegate().enqueued_followup_actions().size(), 1u);
  const ActorToolRequest& followup =
      *tool_delegate().enqueued_followup_actions()[0];
  EXPECT_EQ(followup.GetToolType(), ToolType::kClick);
  const optimization_guide::proto::ClickAction& click =
      followup.action().click();
  EXPECT_EQ(click.tab_id(), tab_id);
  EXPECT_EQ(click.click_type(), optimization_guide::proto::ClickAction::LEFT);
  EXPECT_EQ(click.click_count(),
            optimization_guide::proto::ClickAction::SINGLE);
  EXPECT_EQ(click.target().content_node_id(), 42);
  EXPECT_EQ(click.target().document_identifier().serialized_token(),
            "main_frame_doc");
}

// Tests that `kSuccessUsernameFilled` and `kSuccessPasswordFilled` also enqueue
// the `PASSWORD_FORM_SUBMIT` follow-up click (e.g. multi-step login forms).
TEST_F(
    AttemptLoginToolTest,
    Execute_PasswordButtonProvided_PartialFillSuccess_EnqueuesFollowupClick) {
  web::FakeWebState* web_state = CreateAndInsertWebState();
  optimization_guide::proto::AttemptLoginAction action;
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());
  optimization_guide::proto::AttemptLoginAction_LoginTarget* password_target =
      action.add_login_targets();
  password_target->set_login_type(
      optimization_guide::proto::AttemptLoginAction_LoginTarget::
          PASSWORD_FORM_SUBMIT);
  password_target->mutable_target()->mutable_coordinate()->set_x(50);
  password_target->mutable_target()->mutable_coordinate()->set_y(60);

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kSuccessUsernameFilled,
       actor_login::LoginStatusResult::kSuccessPasswordFilled});

  for (size_t expected_count = 1; expected_count <= 2; ++expected_count) {
    auto result = CreateToolAndValidate(action, web_state);
    ASSERT_TRUE(result.has_value());
    base::test::TestFuture<ToolExecutionResult> future;
    result.value()->Execute(future.GetCallback());
    EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kOk);
    EXPECT_EQ(tool_delegate().enqueued_followup_actions().size(),
              expected_count);
  }
}

// Tests that no follow-up click is enqueued when `PASSWORD_FORM_SUBMIT` is
// provided but password filling does not succeed (including
// `kRequiresButtonClick`).
TEST_F(
    AttemptLoginToolTest,
    Execute_PasswordButtonProvided_FillingFails_DoesNotEnqueueFollowupClick) {
  web::FakeWebState* web_state = CreateAndInsertWebState();
  optimization_guide::proto::AttemptLoginAction action;
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());
  optimization_guide::proto::AttemptLoginAction_LoginTarget* password_target =
      action.add_login_targets();
  password_target->set_login_type(
      optimization_guide::proto::AttemptLoginAction_LoginTarget::
          PASSWORD_FORM_SUBMIT);
  password_target->mutable_target()->mutable_coordinate()->set_x(50);
  password_target->mutable_target()->mutable_coordinate()->set_y(60);

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorNoFillableFields,
       actor_login::LoginStatusResult::kRequiresButtonClick});

  const mojom::ActionResultCode expected_codes[] = {
      mojom::ActionResultCode::kLoginNoFillableFields,
      mojom::ActionResultCode::kArgumentsInvalid,
  };
  for (mojom::ActionResultCode expected_code : expected_codes) {
    auto result = CreateToolAndValidate(action, web_state);
    ASSERT_TRUE(result.has_value());
    base::test::TestFuture<ToolExecutionResult> future;
    result.value()->Execute(future.GetCallback());
    EXPECT_EQ(future.Get().code(), expected_code);
    EXPECT_TRUE(tool_delegate().enqueued_followup_actions().empty());
  }
}

// Tests that when `PASSWORD_FORM_SUBMIT` is provided and login initially
// requires device reauthentication, the follow-up click is enqueued only after
// the tab is refocused and the retry fills credentials.
TEST_F(AttemptLoginToolTest,
       Execute_PasswordButtonProvided_DeviceReauthRetry_EnqueuesFollowupClick) {
  web::FakeWebState* web_state = CreateAndInsertWebState();
  optimization_guide::proto::AttemptLoginAction action;
  action.set_tab_id(web_state->GetUniqueIdentifier().identifier());
  optimization_guide::proto::AttemptLoginAction_LoginTarget* password_target =
      action.add_login_targets();
  password_target->set_login_type(
      optimization_guide::proto::AttemptLoginAction_LoginTarget::
          PASSWORD_FORM_SUBMIT);
  password_target->mutable_target()->mutable_coordinate()->set_x(50);
  password_target->mutable_target()->mutable_coordinate()->set_y(60);

  auto result = CreateToolAndValidate(action, web_state);
  ASSERT_TRUE(result.has_value());
  std::unique_ptr<AttemptLoginTool> tool = std::move(result.value());

  actor_login::Credential cred;
  cred.id = actor_login::Credential::Id(123);
  cred.has_persistent_permission = true;
  fake_actor_login_service()->credentials_ = {cred};
  fake_actor_login_service()->SetSequentialResults(
      {actor_login::LoginStatusResult::kErrorDeviceReauthRequired,
       actor_login::LoginStatusResult::kSuccessUsernameAndPasswordFilled});

  base::test::TestFuture<ToolExecutionResult> future;
  tool->Execute(future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_TRUE(tool_delegate().enqueued_followup_actions().empty());

  web_state->WasShown();

  EXPECT_EQ(future.Get().code(), mojom::ActionResultCode::kOk);
  EXPECT_EQ(tool_delegate().enqueued_followup_actions().size(), 1u);
}

}  // namespace actor
