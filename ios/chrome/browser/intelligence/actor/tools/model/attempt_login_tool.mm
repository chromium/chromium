// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/tools/model/attempt_login_tool.h"

#import <algorithm>
#import <utility>

#import "base/check.h"
#import "base/check_op.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/scoped_refptr.h"
#import "base/not_fatal_until.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/proto/features/actions_data.pb.h"
#import "components/password_manager/core/browser/actor_login/actor_login_quality_logger.h"
#import "components/password_manager/core/browser/actor_login/actor_login_service.h"
#import "components/password_manager/core/browser/password_form_cache.h"
#import "components/password_manager/core/browser/password_form_manager.h"
#import "components/password_manager/ios/actor_login/actor_login_tool_delegate.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/action_target.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_task_form_filling_handler.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_tool_request.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/tool_delegate.h"
#import "ios/chrome/browser/intelligence/actor/tools/public/actor_tool_types.h"
#import "ios/chrome/browser/passwords/model/actor_login/ios_chrome_actor_login_delegate_client.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_id.h"

namespace {

using actor_login::LoginStatusResult;

// Timeout duration to wait for web state rescan to complete and find forms.
constexpr base::TimeDelta kRescanTimeout = base::Seconds(1);

// Creates a single left-click follow-up `ActorToolRequest` on `target` in
// `tab_id`.
std::unique_ptr<actor::ActorToolRequest> CreateClickActionForLoginTarget(
    const actor::ActionTarget& target,
    web::WebStateID tab_id) {
  optimization_guide::proto::Action action;
  optimization_guide::proto::ClickAction* click_action = action.mutable_click();
  click_action->set_tab_id(tab_id.identifier());
  click_action->set_click_type(optimization_guide::proto::ClickAction::LEFT);
  click_action->set_click_count(optimization_guide::proto::ClickAction::SINGLE);
  *click_action->mutable_target() = target.ToProto();
  return std::make_unique<actor::ActorToolRequest>(std::move(action));
}

}  // namespace

namespace actor {

#pragma mark - AttemptLoginTool::LoginTarget

// Represents a target element on the page used to submit or trigger login.
struct AttemptLoginTool::LoginTarget {
  // Converts an `AttemptLoginAction::LoginTarget` proto to `LoginTarget`.
  static std::optional<LoginTarget> FromProto(
      const optimization_guide::proto::AttemptLoginAction_LoginTarget&
          login_target_proto) {
    LoginTarget login_target;
    if (!login_target_proto.has_login_type() ||
        !login_target_proto.has_target()) {
      return login_target;
    }

    ActionTarget target = ActionTarget::FromProto(login_target_proto.target());
    if (!target.is_valid()) {
      return login_target;
    }

    login_target.target = std::move(target);
    switch (login_target_proto.login_type()) {
      case optimization_guide::proto::
          AttemptLoginAction_LoginTarget_LoginType_PASSWORD_FORM_SUBMIT:
        login_target.credential_type = actor_login::CredentialType::kPassword;
        break;
      case optimization_guide::proto::
          AttemptLoginAction_LoginTarget_LoginType_FEDERATED_GOOGLE_SIGNIN:
        login_target.credential_type = actor_login::CredentialType::kFederated;
        break;
      default:
        // We ignore unknown types and proceed to attempt login with the
        // options we do understand. For example, maybe a future version of
        // chrome supports another federated signin provider.
        return std::nullopt;
    }
    return login_target;
  }

  ActionTarget target;
  std::optional<actor_login::CredentialType> credential_type;
};

#pragma mark - AttemptLoginTool

// static
std::unique_ptr<AttemptLoginTool> AttemptLoginTool::Create(
    base::WeakPtr<web::WebState> web_state,
    const optimization_guide::proto::AttemptLoginAction& action,
    ToolDelegate* tool_delegate) {
  std::vector<LoginTarget> login_targets;
  login_targets.reserve(action.login_targets_size());
  for (const auto& login_target_proto : action.login_targets()) {
    if (std::optional<LoginTarget> login_target =
            LoginTarget::FromProto(login_target_proto)) {
      login_targets.push_back(std::move(*login_target));
    }
  }

  return std::unique_ptr<AttemptLoginTool>(
      new AttemptLoginTool(web_state, std::move(login_targets), tool_delegate));
}

AttemptLoginTool::AttemptLoginTool(base::WeakPtr<web::WebState> web_state,
                                   std::vector<LoginTarget> login_targets,
                                   ToolDelegate* tool_delegate)
    : web_state_(web_state),
      login_targets_(std::move(login_targets)),
      tool_delegate_(tool_delegate),
      attempt_login_tool_start_time_(base::TimeTicks::Now()),
      // Quality logs are not uploaded on iOS yet, so the logger is
      // created without an uploader and its log is dropped.
      quality_logger_(base::MakeRefCounted<ActorLoginQualityLogger>(
          GetApplicationContext()->GetVariationsService(),
          /*mqls_uploader=*/nullptr)) {}

AttemptLoginTool::~AttemptLoginTool() {
  // Unregister here too so that correctness does not depend on the owner
  // calling `Cancel()` first.
  StopObservingFormCache();
  DCHECK(!static_cast<password_manager::PasswordFormManagerObserver*>(this)
              ->IsInObserverList());
}

void AttemptLoginTool::Cancel() {
  StopObservingFormCache();
  // Null when already cancelled by `WebStateDestroyed()`.
  if (tool_delegate_) {
    tool_delegate_->GetActorTaskFormFillingHandler()->CancelPendingPrompt();
  }
  tool_delegate_ = nullptr;
  web_state_observation_.Reset();
  // TODO(crbug.com/472291829): If `selected_credential_` exists, consider
  // uninterrupt from tool depending on Desktop handling.
  selected_credential_.reset();
  rescan_timer_.Stop();
  rescan_in_progress_ = false;
  ActorTool::Cancel();
  weak_ptr_factory_.InvalidateWeakPtrs();
}

void AttemptLoginTool::Validate(ToolExecutionCallback callback) {
  for (const LoginTarget& login_target : login_targets_) {
    if (!login_target.credential_type.has_value() ||
        !login_target.target.is_valid()) {
      login_targets_.clear();
      std::move(callback).Run(
          ToolExecutionResult(mojom::ActionResultCode::kArgumentsInvalid));
      return;
    }
  }

  std::move(callback).Run(ToolExecutionResult::Ok());
}

void AttemptLoginTool::Execute(ToolExecutionCallback callback) {
  if (!web_state_) {
    std::move(callback).Run(
        ToolExecutionResult(mojom::ActionResultCode::kTabWentAway));
    return;
  }
  execute_callback_ = std::move(callback);
  web_state_observation_.Observe(web_state_.get());

  web::NavigationItem* navigation_item =
      web_state_->GetNavigationManager()->GetVisibleItem();
  CHECK(navigation_item);
  navigation_item_id_ = navigation_item->GetUniqueID();

  IOSChromeActorLoginDelegateClient* client =
      IOSChromeActorLoginDelegateClient::FromWebState(web_state_.get());
  CHECK(client);

  ActorTaskFormFillingHandler* form_filling_handler =
      tool_delegate_->GetActorTaskFormFillingHandler();

  const url::Origin& current_origin =
      client->GetLastCommittedOriginForMainFrame();
  std::optional<CredentialWithPermission>
      user_selected_credential_and_permission =
          form_filling_handler->GetUserSelectedCredential(current_origin);

  actor_login::ActorLoginService* login_service =
      form_filling_handler->GetActorLoginService();
  CHECK(login_service);

  if (user_selected_credential_and_permission.has_value()) {
    // The task has gained permission to log into the current or an affiliated
    // origin previously. Re-use.
    const actor_login::Credential& credential =
        user_selected_credential_and_permission->credential;
    const bool should_store_permission =
        user_selected_credential_and_permission->always_allow;
    login_service->AttemptLogin(
        client, credential, should_store_permission, quality_logger_,
        attempt_login_tool_start_time_,
        /*frame_filling_started_cb=*/{},
        base::BindOnce(&AttemptLoginTool::OnAttemptLogin,
                       weak_ptr_factory_.GetWeakPtr(), credential,
                       should_store_permission),
        /*action_sequence_delegate=*/{});
    return;
  }

  login_service->GetCredentials(
      client,
      /*has_sign_in_with_google_button=*/false, quality_logger_,
      base::BindOnce(&AttemptLoginTool::OnGetCredentials,
                     weak_ptr_factory_.GetWeakPtr()));
}

base::WeakPtr<web::WebState> AttemptLoginTool::GetTargetWebState() const {
  return web_state_;
}

ToolType AttemptLoginTool::GetToolType() const {
  return ToolType::kAttemptLogin;
}

std::string AttemptLoginTool::DebugString() const {
  // TODO(crbug.com/553024962): Include non-sensitive action parameters (do NOT
  // log credentials or PII) in the debug string.
  return "AttemptLoginTool";
}

void AttemptLoginTool::OnGetCredentials(
    actor_login::CredentialsOrError credentials) {
  if (!credentials.has_value()) {
    std::move(execute_callback_)
        .Run(ToolExecutionResult(
            actor_login::LoginErrorToActorResult(credentials.error())));
    return;
  }
  std::vector<actor_login::Credential> creds = std::move(credentials.value());
  if (creds.empty()) {
    std::move(execute_callback_)
        .Run(ToolExecutionResult(
            mojom::ActionResultCode::kLoginNoCredentialsAvailable));
    return;
  }
  // If the user has granted persistent permission for any credential to be used
  // on the requested origin, directly select it.
  for (const actor_login::Credential& cred : creds) {
    if (cred.has_persistent_permission) {
      OnCredentialSelected(CredentialWithPermission{
          .credential = cred,
          .always_allow = true,
      });
      return;
    }
  }
  tool_delegate_->GetActorTaskFormFillingHandler()->PromptToSelectCredential(
      creds, base::BindOnce(&AttemptLoginTool::OnCredentialSelected,
                            weak_ptr_factory_.GetWeakPtr()));
}

void AttemptLoginTool::OnCredentialSelected(
    base::expected<std::optional<CredentialWithPermission>, ToolExecutionResult>
        result) {
  if (!result.has_value()) {
    std::move(execute_callback_).Run(result.error());
    return;
  }

  const std::optional<CredentialWithPermission>& selection = result.value();
  if (!selection.has_value()) {
    // User chose manual sign-in: hand control directly to the user, falling
    // back to `kLoginNoCredentialsAvailable` if takeover cannot be started.
    std::move(execute_callback_)
        .Run(ToolExecutionResult::Takeover(
            mojom::ActionResultCode::kLoginNoCredentialsAvailable));
    return;
  }
  if (web::NavigationItem* visible_item =
          web_state_->GetNavigationManager()->GetVisibleItem();
      !visible_item ||
      navigation_item_id_.value() != visible_item->GetUniqueID()) {
    std::move(execute_callback_)
        .Run(ToolExecutionResult(
            mojom::ActionResultCode::kLoginPageChangedDuringSelection));
    return;
  }

  IOSChromeActorLoginDelegateClient* client =
      IOSChromeActorLoginDelegateClient::FromWebState(web_state_.get());
  CHECK(client);

  const actor_login::Credential credential = selection->credential;
  actor_login::ActorLoginService* login_service =
      tool_delegate_->GetActorTaskFormFillingHandler()->GetActorLoginService();
  CHECK(login_service);
  login_service->AttemptLogin(
      client, credential, selection->always_allow, quality_logger_,
      attempt_login_tool_start_time_,
      /*frame_filling_started_cb=*/{},
      base::BindOnce(&AttemptLoginTool::OnAttemptLogin,
                     weak_ptr_factory_.GetWeakPtr(), credential,
                     selection->always_allow),
      /*action_sequence_delegate=*/{});
}

void AttemptLoginTool::OnAttemptLogin(
    actor_login::Credential selected_credential,
    bool should_store_permission,
    actor_login::LoginStatusResultOrError login_status) {
  if (!login_status.has_value()) {
    std::move(execute_callback_)
        .Run(ToolExecutionResult(
            actor_login::LoginErrorToActorResult(login_status.error())));
    return;
  }

  LoginStatusResult value = login_status.value();

  // Handle device reauthentication. This only happens when the task is NOT in
  // focus, otherwise the ActorLoginService would have handled re-auth. Wait for
  // the task to get back into focus.
  if (value == LoginStatusResult::kErrorDeviceReauthRequired) {
    waiting_for_reauth_ = true;
    SaveCredentialsAndPermission(selected_credential, should_store_permission);
    tool_delegate_->InterruptFromTool();
    return;
  }

  // Handles cases where no sign-in form is found. This can occur if any dynamic
  // DOM changes have not been captured, in which case rescanning the page may
  // discover the missing form.
  if (value == LoginStatusResult::kErrorNoSigninForm &&
      !web_state_rescan_attempted_) {
    IOSChromeActorLoginDelegateClient* client =
        IOSChromeActorLoginDelegateClient::FromWebState(web_state_.get());
    CHECK(client);
    if (id<ActorLoginToolDelegate> delegate =
            client->GetActorLoginToolDelegate()) {
      SaveCredentialsAndPermission(selected_credential,
                                   should_store_permission);
      web_state_rescan_attempted_ = true;
      if (password_manager::PasswordFormCache* form_cache =
              client->GetPasswordFormCache()) {
        form_cache->AddObserver(this);
        observing_form_cache_ = true;
      }
      rescan_in_progress_ = true;
      rescan_timer_.Start(
          FROM_HERE, kRescanTimeout,
          base::BindOnce(&AttemptLoginTool::OnWebStateRescanComplete,
                         weak_ptr_factory_.GetWeakPtr(),
                         /*forms_found=*/false));
      // Mirrors the `rescan_timer_` binding: both the timeout and a
      // definitively-empty rescan conclude that no forms were found.
      auto no_forms_found_block = base::CallbackToBlock(
          base::BindOnce(&AttemptLoginTool::OnWebStateRescanComplete,
                         weak_ptr_factory_.GetWeakPtr(),
                         /*forms_found=*/false));
      [delegate actorLoginToolRescansFormsInWebState:web_state_.get()
                                 noFormsFoundHandler:no_forms_found_block];
      return;
    }
  }

  if (actor_login::IsSuccessfulPasswordCredentialFilling(value)) {
    CHECK_EQ(selected_credential.type, actor_login::CredentialType::kPassword,
             base::NotFatalUntil::M165);
    // Use the last `kPassword` target, aligning with Desktop's behavior in
    // `CreateAttemptLoginRequest`.
    auto it = std::find_if(login_targets_.rbegin(), login_targets_.rend(),
                           [](const LoginTarget& login_target) {
                             return login_target.credential_type ==
                                    actor_login::CredentialType::kPassword;
                           });
    if (it != login_targets_.rend()) {
      tool_delegate_->EnqueueFollowupAction(CreateClickActionForLoginTarget(
          it->target, web_state_->GetUniqueIdentifier()));
      std::move(execute_callback_)
          .Run(ToolExecutionResult(mojom::ActionResultCode::kOk,
                                   /*requires_page_stabilization=*/false));
      return;
    }
  }

  // Handles all other cases.
  std::move(execute_callback_)
      .Run(ToolExecutionResult(
          actor_login::LoginResultToActorResult(login_status.value())));
}

void AttemptLoginTool::OnWebStateRescanComplete(bool forms_found) {
  CHECK(web_state_rescan_attempted_);
  StopObservingFormCache();

  // Early return if this method has already been called once.
  if (!rescan_in_progress_) {
    return;
  }
  rescan_in_progress_ = false;
  rescan_timer_.Stop();

  if (forms_found) {
    RetryLoginWithSavedCredentials();
  } else {
    std::move(execute_callback_)
        .Run(ToolExecutionResult(actor_login::LoginResultToActorResult(
            LoginStatusResult::kErrorNoSigninForm)));
  }
}

void AttemptLoginTool::StopObservingFormCache() {
  if (!observing_form_cache_) {
    return;
  }
  observing_form_cache_ = false;
  if (!web_state_) {
    return;
  }
  // Look up the cache rather than storing a pointer to it, since it can be
  // destroyed before `WebStateDestroyed()` reaches this tool.
  if (IOSChromeActorLoginDelegateClient* client =
          IOSChromeActorLoginDelegateClient::FromWebState(web_state_.get())) {
    if (password_manager::PasswordFormCache* form_cache =
            client->GetPasswordFormCache()) {
      form_cache->RemoveObserver(this);
    }
  }
}

void AttemptLoginTool::SaveCredentialsAndPermission(
    actor_login::Credential selected_credential,
    bool should_store_permission) {
  selected_credential_ = selected_credential;
  should_store_permission_ = should_store_permission;
}

void AttemptLoginTool::RetryLoginWithSavedCredentials() {
  if (!selected_credential_.has_value()) {
    return;
  }
  const actor_login::Credential credential = selected_credential_.value();
  selected_credential_.reset();
  OnCredentialSelected(CredentialWithPermission{
      .credential = credential,
      .always_allow = should_store_permission_,
  });
}

void AttemptLoginTool::OnPasswordFormParsed(
    password_manager::PasswordFormManager* form_manager) {
  OnWebStateRescanComplete(/*forms_found=*/true);
}

void AttemptLoginTool::WasShown(web::WebState* web_state) {
  if (!waiting_for_reauth_) {
    return;
  }
  CHECK_EQ(web_state_.get(), web_state);
  waiting_for_reauth_ = false;
  tool_delegate_->UninterruptFromTool();
  RetryLoginWithSavedCredentials();
}

void AttemptLoginTool::WebStateDestroyed(web::WebState* web_state) {
  CHECK_EQ(web_state_.get(), web_state);
  // Earlier observers (`IOSChromeActorLoginDelegateClient`,
  // `PasswordTabHelper`) have already released the `WebState` and the
  // `PasswordFormCache`, so the cache can no longer be looked up.
  observing_form_cache_ = false;
  if (execute_callback_) {
    std::move(execute_callback_)
        .Run(ToolExecutionResult(mojom::ActionResultCode::kTabWentAway));
  }
  Cancel();
}

}  // namespace actor
