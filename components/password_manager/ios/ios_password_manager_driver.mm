// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/password_manager/ios/ios_password_manager_driver.h"

#import <string>

#import "base/feature_list.h"
#import "base/functional/callback_helpers.h"
#import "base/hash/hash.h"
#import "base/logging.h"
#include "base/notimplemented.h"
#import "components/autofill/core/common/password_form_fill_data.h"
#import "components/autofill/ios/browser/autofill_client_ios.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/common/field_data_manager_factory_ios.h"
#import "components/password_manager/core/browser/password_autofill_manager.h"
#import "components/password_manager/core/browser/password_generation_frame_helper.h"
#import "components/password_manager/core/browser/password_manager.h"
#import "components/password_manager/ios/ios_password_manager_driver_factory.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state.h"
#import "ui/gfx/geometry/rect_f.h"

using password_manager::PasswordAutofillManager;
using password_manager::PasswordManager;

namespace {
// Maximal number of pending forms for proactive generation that can be queued.
constexpr int kMaxPendingFormsForProactiveGeneration = 10;
}  // namespace

IOSPasswordManagerDriver::IOSPasswordManagerDriver(
    web::WebState* web_state,
    id<PasswordManagerDriverBridge> bridge,
    password_manager::PasswordManagerInterface* password_manager,
    web::WebFrame* web_frame,
    password_manager::DriverId driver_id)
    : web_state_(web_state->GetWeakPtr()),
      bridge_(bridge),
      password_manager_(password_manager),
      id_(driver_id),
      cached_frame_id_(base::FastHash(web_frame->GetFrameId())),
      frame_id_(web_frame->GetFrameId()),
      field_data_manager_(
          autofill::FieldDataManagerFactoryIOS::GetRetainable(web_frame)) {
  password_generation_helper_ =
      std::make_unique<password_manager::PasswordGenerationFrameHelper>(
          password_manager_->GetClient(), this);
  // Skip `PasswordAutofillManager` when `UndoPasswordChangeController` is null
  // (e.g., `//ios/web_view`), as it unconditionally dereferences it.
  if (password_manager_->GetClient() &&
      password_manager_->GetClient()->GetUndoPasswordChangeController()) {
    if (auto* autofill_client =
            autofill::AutofillClientIOS::FromWebState(web_state);
        autofill_client && IsPAMPasswordSuggestionFlowEnabled()) {
      password_autofill_manager_ =
          std::make_unique<password_manager::PasswordAutofillManager>(
              this, autofill_client, password_manager_->GetClient());
    }
  }

  // Cache these values early, so that it can be accessed after frame deletion.
  is_in_main_frame_ = web_frame->IsMainFrame();
  security_origin_ = web_frame->GetSecurityOrigin();
  url_ = web_frame->GetUrl();
  if (url_.is_empty() && !security_origin_.opaque()) {
    url_ = security_origin_.GetURL();
  }
}

IOSPasswordManagerDriver::~IOSPasswordManagerDriver() {
  password_autofill_manager_.reset();
}

password_manager::DriverId IOSPasswordManagerDriver::GetId() const {
  return id_;
}

void IOSPasswordManagerDriver::PropagateFillDataOnParsingCompletion(
    const autofill::PasswordFormFillData& form_data) {
  // Disable proactive generation and clear the pending forms if it is known
  // that there are passwords available for the site. This signal won't work for
  // passwords added after the frame is loaded, TODO(crbug.com/316132527): fix
  // that.
  can_use_proactive_generation_ = false;
  pending_forms_for_proactive_generation_.clear();

  if (password_autofill_manager_) {
    password_autofill_manager_->OnAddPasswordFillData(form_data);
  }

  [bridge_ processPasswordFormFillData:form_data
                            forFrameId:frame_id_
                           isMainFrame:is_in_main_frame_
                     forSecurityOrigin:security_origin_];
}

void IOSPasswordManagerDriver::InformNoSavedCredentials(
    bool should_show_popup_without_passwords) {
  // Allow using the proactive password generation bottom sheet from now on
  // since it is now known that there are no credentials saved for this page.
  // This signal won't work if the passwords are removed after the frame is
  // loaded, TODO(crbug.com/316132527): fix that.
  can_use_proactive_generation_ = true;

  // Attach the listeners on forms that couldn't be processed yet.
  for (const auto& form : pending_forms_for_proactive_generation_) {
    [bridge_ attachListenersForPasswordGenerationFields:form
                                             forFrameId:frame_id_];
  }
  pending_forms_for_proactive_generation_.clear();

  [bridge_ onNoSavedCredentialsWithFrameId:frame_id_];
}

void IOSPasswordManagerDriver::FormEligibleForGenerationFound(
    const autofill::PasswordFormGenerationData& form) {
  if (GetPasswordGenerationHelper() &&
      GetPasswordGenerationHelper()->IsGenerationEnabled(
          /*log_debug_data*/ true)) {
    [bridge_ formEligibleForGenerationFound:form forFrameId:frame_id_];
    if (can_use_proactive_generation_) {
      [bridge_ attachListenersForPasswordGenerationFields:form
                                               forFrameId:frame_id_];
    } else if (pending_forms_for_proactive_generation_.size() <
               kMaxPendingFormsForProactiveGeneration) {
      // Push processing the forms eligible for generation for later since it
      // isn't yet known whether the proactive generation can be used. Don't
      // push more than `kMaxPendingFormsForProactiveGeneration` to avoid
      // bloating memory in the case the queue is never cleaned up.
      pending_forms_for_proactive_generation_.push_back(form);
    }
  }
}

void IOSPasswordManagerDriver::GeneratedPasswordAccepted(
    const password_manager::PasswordString& password) {
  NOTIMPLEMENTED();
}

void IOSPasswordManagerDriver::FillField(
    autofill::FieldRendererId triggering_field_id,
    const std::u16string& value,
    autofill::FieldPropertiesFlags field_flags,
    autofill::IsSensitiveValue is_sensitive,
    base::OnceCallback<void(bool)> success_callback) {
  [bridge_ fillField:triggering_field_id
              withValue:value
             forFrameId:frame_id_
      completionHandler:base::CallbackToBlock(std::move(success_callback))];
}

void IOSPasswordManagerDriver::FillSuggestion(
    const std::u16string& username,
    const password_manager::PasswordString& password,
    base::OnceCallback<void(bool)> success_callback) {
  if (!bridge_ || frame_id_.empty()) {
    if (success_callback) {
      std::move(success_callback).Run(false);
    }
    return;
  }

  void (^completion_handler)(bool) = nil;
  if (success_callback) {
    completion_handler = base::CallbackToBlock(std::move(success_callback));
  }
  [bridge_ fillPasswordSuggestion:username
                         password:password.value()
                       forFrameId:frame_id_
                completionHandler:completion_handler];
}

void IOSPasswordManagerDriver::FillSuggestionById(
    autofill::FieldRendererId username_element_id,
    autofill::FieldRendererId password_element_id,
    const std::u16string& username,
    const password_manager::PasswordString& password,
    autofill::AutofillSuggestionTriggerSource suggestion_source) {
  NOTIMPLEMENTED() << "This function is used for non-iOS manual fallback";
}

void IOSPasswordManagerDriver::PreviewSuggestion(
    const std::u16string& username,
    const std::u16string& password) {
  NOTIMPLEMENTED();
}

void IOSPasswordManagerDriver::PreviewSuggestionById(
    autofill::FieldRendererId username_element_id,
    autofill::FieldRendererId password_element_id,
    const std::u16string& username,
    const std::u16string& password) {
  NOTIMPLEMENTED() << "This function is used for non-iOS manual fallback";
}

void IOSPasswordManagerDriver::PreviewGenerationSuggestion(
    const password_manager::PasswordString& password) {
  NOTIMPLEMENTED();
}

void IOSPasswordManagerDriver::ClearPreviewedForm() {
  NOTIMPLEMENTED();
}

void IOSPasswordManagerDriver::SetSuggestionAvailability(
    autofill::FieldRendererId generation_element_id,
    autofill::mojom::AutofillSuggestionAvailability suggestion_availability) {
  NOTIMPLEMENTED();
}

password_manager::PasswordGenerationFrameHelper*
IOSPasswordManagerDriver::GetPasswordGenerationHelper() {
  return password_generation_helper_.get();
}

password_manager::PasswordManagerInterface*
IOSPasswordManagerDriver::GetPasswordManager() {
  return password_manager_;
}

PasswordAutofillManager*
IOSPasswordManagerDriver::GetPasswordAutofillManager() {
  return password_autofill_manager_.get();
}

autofill::PasswordManagerDelegate*
IOSPasswordManagerDriver::GetPasswordManagerDelegate() {
  return password_autofill_manager_.get();
}

bool IOSPasswordManagerDriver::IsDirectChildOfPrimaryMainFrame() const {
  NOTREACHED();
}

bool IOSPasswordManagerDriver::IsInPrimaryMainFrame() const {
  return is_in_main_frame_;
}

bool IOSPasswordManagerDriver::IsNestedWithinFencedFrame() const {
  // Not yet supported by WebKit.
  return false;
}

bool IOSPasswordManagerDriver::CanShowAutofillUi() const {
  return true;
}

int IOSPasswordManagerDriver::GetFrameId() const {
  return cached_frame_id_;
}

const GURL& IOSPasswordManagerDriver::GetLastCommittedURL() const {
  if (is_in_main_frame_ && web_state_) {
    const GURL& url = web_state_->GetLastCommittedURL();
    if (!url.is_empty()) {
      return url;
    }
  }
  return url_;
}

const url::Origin& IOSPasswordManagerDriver::GetLastCommittedOrigin() const {
  return security_origin_;
}

bool IOSPasswordManagerDriver::HasCrossOriginAncestor() const {
  // TODO(crbug.com/539923959): Implement once child frame registration is done,
  // and the ancestors of a web frame could be tracked.
  NOTREACHED();
}

void IOSPasswordManagerDriver::CheckViewAreaVisible(
    autofill::FieldRendererId field_id,
    base::OnceCallback<void(bool)> callback) {
  [bridge_
      scrollAndCheckViewAreaVisible:field_id
                         forFrameId:frame_id_
                  completionHandler:base::CallbackToBlock(std::move(callback))];
}

bool IOSPasswordManagerDriver::HasValidURL(bool may_kill_renderer) {
  NOTREACHED();
}

bool IOSPasswordManagerDriver::IsRenderFrameHostSupported() {
  NOTREACHED();
}

autofill::AutofillDriver* IOSPasswordManagerDriver::GetAutofillDriver() const {
  NOTIMPLEMENTED();
  return nullptr;
}

base::WeakPtr<password_manager::PasswordManagerDriver>
IOSPasswordManagerDriver::AsWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void IOSPasswordManagerDriver::Detach() {
  password_autofill_manager_.reset();
}
