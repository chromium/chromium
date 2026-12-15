// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/android_autofill/browser/android_autofill_provider.h"

#include <algorithm>
#include <memory>

#include "base/android/android_info.h"
#include "base/android/jni_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/debug/crash_logging.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "components/android_autofill/browser/android_autofill_bridge_factory.h"
#include "components/android_autofill/browser/android_autofill_features.h"
#include "components/android_autofill/browser/android_autofill_manager.h"
#include "components/android_autofill/browser/android_autofill_provider_bridge.h"
#include "components/android_autofill/browser/autofill_type_util.h"
#include "components/android_autofill/browser/form_data_android.h"
#include "components/autofill/android/touch_to_fill_keyboard_suppressor.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/common/autocomplete_parsing_util.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/signatures.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/security_state/content/content_utils.h"
#include "components/security_state/core/security_state.h"
#include "components/webauthn/android/webauthn_cred_man_delegate_factory.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/android/window_android.h"
#include "ui/gfx/geometry/rect_f.h"

namespace autofill {

namespace {

using ::autofill::mojom::SubmissionSource;
using ::base::android::JavaRef;
using ::content::BrowserThread;
using ::password_manager::PasswordForm;
using ::webauthn::WebAuthnCredManDelegate;
using ::webauthn::WebAuthnCredManDelegateFactory;
using FieldInfo = ::autofill::AndroidAutofillProviderBridge::FieldInfo;
using RequestPasswords = WebAuthnCredManDelegate::RequestPasswords;

constexpr int kMinimumSdkVersionForPrefillRequests =
    base::android::android_info::SDK_VERSION_U;

constexpr base::TimeDelta kKeyboardSuppressionTimeout = base::Seconds(1);

// Returns whether we should attempt to cache provider responses for this form.
// Currently, that is the case iff we diagnose it to be a login form.
bool ShouldCachePasswordForm(const PasswordForm& pw_form) {
  return pw_form.IsLikelyLoginForm();
}

content::RenderFrameHost* GetRenderFrameHost(AutofillManager* manager) {
  return static_cast<ContentAutofillDriver&>(manager->driver())
      .render_frame_host();
}

content::RenderFrameHost* GetRenderFrameHost(
    AutofillManager* manager,
    const LocalFrameToken& frame_token) {
  content::RenderFrameHost* result = nullptr;
  GetRenderFrameHost(manager)->ForEachRenderFrameHost(
      [&result, &frame_token](content::RenderFrameHost* rfh) {
        if (LocalFrameToken(rfh->GetFrameToken().value()) == frame_token) {
          result = rfh;
        }
      });
  return result;
}

WebAuthnCredManDelegate* GetCredManDelegate(content::RenderFrameHost* rfh) {
  if (!rfh) {
    return nullptr;
  }
  return WebAuthnCredManDelegateFactory::GetFactory(
             content::WebContents::FromRenderFrameHost(rfh))
      ->GetRequestDelegate(rfh);
}

bool AllowCredManOnField(const FormFieldData& field) {
  return field.parsed_autocomplete() && field.parsed_autocomplete()->webauthn;
}

// Returns whether the committed main-frame document of `web_contents` was
// loaded with a certificate error, i.e. the user proceeded through an SSL
// interstitial. The Android Autofill framework only learns the web domain of a
// form, so the Autofill service cannot tell such a page from the genuine
// origin. Like Chrome's password manager (see
// `ChromePasswordManagerClient::IsFillingEnabled()`), we therefore do not
// expose the page to Autofill services at all.
//
// This intentionally checks only for certificate errors and not
// `AutofillClient::IsContextSecure()`, which is also false for pages that are
// secure contexts elsewhere, e.g. http://localhost.
bool HasCertificateError(content::WebContents* web_contents) {
  return security_state::HasMajorCertificateError(
      *security_state::GetCommittedSecurityState(web_contents));
}

// Returns whether Android Autofill should be blocked on the current page of
// `web_contents` because of a certificate error.
bool ShouldBlockForCertificateError(content::WebContents* web_contents) {
  return base::FeatureList::IsEnabled(
             features::kAndroidAutofillBlockOnCertificateError) &&
         HasCertificateError(web_contents);
}

constexpr base::TimeDelta kWasBottomSheetShownFlipTimeout =
    base::Milliseconds(50);

}  // namespace

// static
void AndroidAutofillProvider::CreateForWebContents(
    content::WebContents* web_contents) {
  if (!FromWebContents(web_contents)) {
    web_contents->SetUserData(
        UserDataKey(),
        base::WrapUnique(new AndroidAutofillProvider(web_contents)));
  }
}

AndroidAutofillProvider* AndroidAutofillProvider::FromWebContents(
    content::WebContents* web_contents) {
  return static_cast<AndroidAutofillProvider*>(
      AutofillProvider::FromWebContents(web_contents));
}

AndroidAutofillProvider::AndroidAutofillProvider(
    content::WebContents* web_contents)
    : AutofillProvider(web_contents),
      content::WebContentsObserver(web_contents),
      bridge_(AndroidAutofillBridgeFactory::GetInstance()
                  .CreateAndroidAutofillProviderBridge(/*delegate=*/this)) {}

AndroidAutofillProvider::~AndroidAutofillProvider() = default;

void AndroidAutofillProvider::AttachToJavaAutofillProvider(
    JNIEnv* env,
    const base::android::JavaRef<jobject>& obj) {
  bridge_->AttachToJavaAutofillProvider(env, obj);
}

void AndroidAutofillProvider::RenderFrameDeleted(
    content::RenderFrameHost* rfh) {
  // RenderFrameHostStateChanged() is not called on FrameTree::Shutdown():
  // crbug.com/40693086.
  MaybeHidePopupAndResetCredMan(rfh->GetGlobalId());
}

void AndroidAutofillProvider::RenderFrameHostStateChanged(
    content::RenderFrameHost* rfh,
    content::RenderFrameHost::LifecycleState old_state,
    content::RenderFrameHost::LifecycleState new_state) {
  auto should_hide_popup = [](content::RenderFrameHost::LifecycleState state) {
    switch (state) {
      case content::RenderFrameHost::LifecycleState::kActive:
        return false;
      case content::RenderFrameHost::LifecycleState::kPendingCommit:
      case content::RenderFrameHost::LifecycleState::kPrerendering:
      case content::RenderFrameHost::LifecycleState::kInBackForwardCache:
      case content::RenderFrameHost::LifecycleState::kPendingDeletion:
        return true;
    }
    NOTREACHED();
  };

  if (should_hide_popup(new_state)) {
    MaybeHidePopupAndResetCredMan(rfh->GetGlobalId());
  }
}

void AndroidAutofillProvider::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->HasCommitted() ||
      navigation_handle->IsSameDocument()) {
    return;
  }
  MaybeHidePopupAndResetCredMan(
      navigation_handle->GetPreviousRenderFrameHostId());
}

void AndroidAutofillProvider::MaybeHidePopupAndResetCredMan(
    content::GlobalRenderFrameHostId rfh_id) {
  CHECK(rfh_id);
  // If the popup menu has been triggered from within an iframe and that frame
  // becomes inactive, navigates, or is deleted, hide the popup. This is
  // necessary because `session_state_->manager` may belong to an ancestor
  // frame, which is not reset and therefore won't close the popup via
  // OnManagerResetOrDestroyed().
  if (session_state_ && session_state_->manager &&
      session_state_->last_queried_field_rfh_id == rfh_id) {
    OnHidePopup(session_state_->manager.get());
  }
  if (credman_sheet_rfh_id_ == rfh_id) {
    // Clear the callback to prevent a race condition where the platform UI
    // dismissal calls back and overwrites `credman_sheet_status_` to `kClosed`
    // after we reset it to `kNotShown`. `WebAuthnCredManDelegateFactory` takes
    // care of cleaning up `WebAuthnCredManDelegate` itself on frame deletion.
    ClearCredManCompletionCallback(CredManBottomSheetLifecycle::kNotShown);
  }
}

void AndroidAutofillProvider::OnVisibilityChanged(
    content::Visibility visibility) {
  if (visibility == content::Visibility::HIDDEN && session_state_ &&
      session_state_->manager) {
    OnHidePopup(session_state_->manager.get());
  }
}

void AndroidAutofillProvider::OnAskForValuesToFill(
    AndroidAutofillManager* manager,
    const FormData& form,
    const FormFieldData& field,
    AutofillSuggestionTriggerSource /*unused_trigger_source*/) {
  // The id isn't passed to Java side because Android API guarantees the
  // response is always for current session, so we just use the current id
  // in response, see OnAutofillAvailable.
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  if (credman_sheet_status_ == CredManBottomSheetLifecycle::kIsShowing) {
    // While CredMan is active, the user cannot legitimately interact with the
    // page. We ignore this request to prevent a compromised renderer from
    // spoofing the session origin (overwriting `current_field`) in the
    // background. We preserve the session state that triggered CredMan so that
    // the subsequent fill goes to the correct frame. If the user dismisses
    // CredMan, a new session will be started on the next focus event.
    return;
  }

  // We need to create session state here outside of StartNewSession because
  // StartNewSession is called when the form is focused or the field value is
  // changed, and we need to set the current_field and last_queried_field_rfh_id
  // before StartNewSession is called.
  if (!session_state_) {
    session_state_.emplace();
  }

  if (content::RenderFrameHost* rfh =
          GetRenderFrameHost(manager, field.host_frame())) {
    session_state_->last_queried_field_rfh_id = rfh->GetGlobalId();
  }

  const bool is_cross_origin_field =
      !session_state_->current_field.origin.IsSameOriginWith(field.origin());
  UpdateCurrentField(manager, form, field);

  // Focus or field value change will also trigger the query, so it should be
  // ignored if the form is same and the field's origin has not changed. If the
  // field's origin differs from the current session's origin, start a new
  // session so that suggestions from the previous origin's session cannot be
  // filled under the new origin (crbug.com/578317115).
  if (!IsLinkedForm(form) || is_cross_origin_field) {
    StartNewSession(manager, form, field);
  }

  if (field.datalist_options().empty()) {
    return;
  }
  bridge_->ShowDatalistPopup(
      field.datalist_options(), field.bounds(),
      field.text_direction() == base::i18n::RIGHT_TO_LEFT);
}

bool AndroidAutofillProvider::IsFormSimilarToCachedForm(
    const FormData& form,
    const FormStructure* form_structure) const {
  if (!cached_data_ || !cached_data_->cached_form) {
    return false;
  }
  if (!std::ranges::equal(cached_data_->cached_form->form().fields(),
                          form.fields(), {}, &FormFieldData::global_id,
                          &FormFieldData::global_id)) {
    return false;
  }
  if (form_structure) {
    CHECK_EQ(form.global_id(), form_structure->global_id());
    std::unique_ptr<PasswordForm> pw_form =
        ParseToPasswordForm(*form_structure);
    if (!pw_form || !ShouldCachePasswordForm(*pw_form)) {
      return false;
    }
    PasswordParserOverrides overrides =
        PasswordParserOverrides::FromLoginForm(*pw_form, *form_structure)
            .value_or(PasswordParserOverrides());
    return cached_data_->password_parser_overrides == overrides;
  }
  return cached_data_->cached_form->SimilarFormAs(form);
}

void AndroidAutofillProvider::StartNewSession(AndroidAutofillManager* manager,
                                              const FormData& form,
                                              const FormFieldData& field) {
  // Without a session, the Autofill service is never queried and nothing can
  // be filled or saved, so this is the chokepoint for broken-TLS pages. The
  // metric is recorded independently of the feature state to measure how often
  // sessions would be blocked.
  const bool has_certificate_error = HasCertificateError(web_contents());
  // Interactions with a form can call this function repeatedly (e.g. a blocked
  // form never becomes the linked form), so record the metric once per form.
  if (last_form_with_session_start_attempt_ != form.global_id()) {
    last_form_with_session_start_attempt_ = form.global_id();
    base::UmaHistogramBoolean(kCertificateErrorOnSessionStartUma,
                              has_certificate_error);
  }
  if (has_certificate_error &&
      base::FeatureList::IsEnabled(
          features::kAndroidAutofillBlockOnCertificateError)) {
    return;
  }

  // Create session state if it doesn't exist
  if (!session_state_) {
    session_state_.emplace();
  }

  const FormStructure* form_structure =
      manager->FindCachedFormById(form.global_id());
  const bool is_similar_to_cached_form =
      IsFormSimilarToCachedForm(form, form_structure);

  // The form is assigned the same session id form sent to the Android framework
  // in the prefill request iff all of the following conditions are met:
  // - There is a cached form.
  // - This is the first time we try to show the bottom sheet for the cached
  //   form (on their second interaction, the user should see the keyboard).
  // - The cached form is similar to the current form.
  const bool use_cached_form =
      is_similar_to_cached_form && !has_used_cached_form_;

  // Note that beyond this point `form == session_state_->form.form()`.
  session_state_->form = std::make_unique<FormDataAndroid>(
      form, use_cached_form ? cached_data_->cached_form->session_id()
                            : CreateSessionId());
  session_state_->manager = manager->GetWeakPtrToLeafClass();

  // Set the field type predictions in `session_state_->form`.
  if (form_structure) {
    session_state_->form->UpdateFieldTypes(*form_structure);
    // If there a non-trivial overrides from `FormDataParse` in the cached form,
    // apply them to the new form as well.
    if (use_cached_form &&
        cached_data_->password_parser_overrides != PasswordParserOverrides()) {
      session_state_->form->UpdateFieldTypes(
          cached_data_->password_parser_overrides.ToFieldTypeMap());
    }
  }

  FieldInfo field_info;
  field_info.index = [&] {
    for (size_t i = 0; i < form.fields().size(); ++i) {
      if (field.global_id() == form.fields()[i].global_id()) {
        return i;
      }
    }
    NOTREACHED() << "It is assumed in this function that `field` belongs to "
                    "`form`. Not finding `field`'s index in the list of fields "
                    "in `form` means that this assumption was violated.";
  }();
  field_info.bounds = ToClientAreaBound(field.bounds());

  [&] {
    // Metrics for prefill requests are only emitted if this is the first time
    // a cached form is focused - hence the use of `is_similar_to_cached_form`.
    if (!ArePrefillRequestsSupported() || is_similar_to_cached_form) {
      return;
    }

    const FormDataAndroid* cached_form =
        cached_data_ ? cached_data_->cached_form.get() : nullptr;

    // We sent a cache request for this form element, but the form (or its
    // members) have changed since then.
    if (cached_form && cached_form->form().global_id() == form.global_id()) {
      base::UmaHistogramEnumeration(
          kPrefillRequestStateUma,
          PrefillRequestState::kRequestSentFormChanged);
      return;
    }

    // Prefill request state metrics are for forms that we would have cached.
    if (!form_structure) {
      return;
    }
    std::unique_ptr<PasswordForm> pw_form =
        ParseToPasswordForm(*form_structure);
    if (!pw_form || !ShouldCachePasswordForm(*pw_form)) {
      return;
    }

    if (cached_form) {
      // We would have cached the form, but another cache request had already
      // been sent.
      base::UmaHistogramEnumeration(
          kPrefillRequestStateUma,
          PrefillRequestState::kRequestNotSentMaxNumberReached);
      return;
    }

    // If we reach this point, we know that a) we would have cached the form and
    // b) no other cache request has been sent. That means that we did not
    // receive the predictions for this form in time.
    base::UmaHistogramEnumeration(kPrefillRequestStateUma,
                                  PrefillRequestState::kRequestNotSentNoTime);
  }();

  has_used_cached_form_ = true;
  bridge_->StartAutofillSession(
      *session_state_->form, field_info,
      manager->has_server_prediction(form.global_id()));
}

void AndroidAutofillProvider::UpdateCurrentField(
    AndroidAutofillManager* manager,
    const FormData& form,
    const FormFieldData& field) {
  if (!session_state_) {
    session_state_.emplace();
  }
  if (session_state_->current_field.id &&
      (session_state_->current_field.id != field.global_id() ||
       field.datalist_options().empty())) {
    bridge_->HideDatalistPopup();
  }
  session_state_->current_field = {field.global_id(), field.origin()};
}

void AndroidAutofillProvider::OnAutofillAvailable() {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  was_bottom_sheet_just_shown_ = false;

  if (session_state_ && session_state_->manager && session_state_->form) {
    session_state_->form->UpdateFromJava();
    FillOrPreviewForm(session_state_->manager.get(),
                      session_state_->form->form(),
                      session_state_->current_field.origin);
  }
}

void AndroidAutofillProvider::OnAcceptDatalistSuggestion(
    const std::u16string& value) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (session_state_ && session_state_->manager) {
    RendererShouldAcceptDataListSuggestion(
        session_state_->manager.get(), session_state_->current_field.id, value);
  }
}

void AndroidAutofillProvider::SetAnchorViewRect(
    const base::android::JavaRef<jobject>& anchor,
    const gfx::RectF& bounds) {
  if (ui::ViewAndroid* view_android = web_contents()->GetNativeView()) {
    view_android->SetAnchorRect(anchor, bounds);
  }
}

void AndroidAutofillProvider::OnShowBottomSheetResult(
    bool is_shown,
    bool provided_autofill_structure) {
  was_bottom_sheet_just_shown_ = is_shown;

  if (is_shown) {
    if (session_state_ && session_state_->manager && session_state_->form) {
      session_state_->manager->OnDidShowSuggestions(
          session_state_->form->form().global_id(),
          session_state_->current_field.id);
    }
    base::UmaHistogramEnumeration(
        kPrefillRequestStateUma,
        PrefillRequestState::kRequestSentStructureProvidedBottomSheetShown);
    return;
  }

  if (keyboard_suppressor_) {
    keyboard_suppressor_->Unsuppress();
  }

  // Note that in some cases this metric is not accurate: If, for example,
  // the bottom sheet is not shown because keyboard suppression did not work, it
  // might be that a later interaction triggers the bottom sheet. See
  // b/310634445.
  base::UmaHistogramEnumeration(
      kPrefillRequestStateUma,
      provided_autofill_structure
          ? PrefillRequestState::
                kRequestSentStructureProvidedBottomSheetNotShown
          : PrefillRequestState::kRequestSentStructureNotProvided);
}

void AndroidAutofillProvider::OnDidShowSuggestions() {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (session_state_ && session_state_->manager && session_state_->form) {
    session_state_->manager->OnDidShowSuggestions(
        session_state_->form->form().global_id(),
        session_state_->current_field.id);
  }
}

bool AndroidAutofillProvider::HasPasskeyRequest() {
  if (!session_state_ || !session_state_->manager || !session_state_->form) {
    return false;
  }

  const FormFieldData* field = session_state_->form->form().FindFieldByGlobalId(
      session_state_->current_field.id);
  if (!field || !AllowCredManOnField(*field)) {
    return false;
  }

  return GetCredManDelegate(
      GetRenderFrameHost(session_state_->manager.get(), field->host_frame()));
}

void AndroidAutofillProvider::OnSessionEndedByContextSwitch() {
  Reset();
}

void AndroidAutofillProvider::OnTriggerPasskeyRequest() {
  if (credman_sheet_status_ == CredManBottomSheetLifecycle::kIsShowing) {
    return;
  }
  if (!session_state_ || !session_state_->manager || !session_state_->form) {
    return;
  }
  const FormFieldData* field = session_state_->form->form().FindFieldByGlobalId(
      session_state_->current_field.id);
  if (!field || !AllowCredManOnField(*field)) {
    return;
  }
  ShowCredManSheet(
      GetRenderFrameHost(session_state_->manager.get(), field->host_frame()),
      session_state_->form->form().global_id(),
      /*field_to_focus=*/std::nullopt);
}

void AndroidAutofillProvider::OnTextFieldValueChanged(
    AndroidAutofillManager* manager,
    const FormData& form,
    const FormFieldData& field,
    const base::TimeTicks timestamp) {
  MaybeFireFormFieldDidChange(manager, form, field);
}

void AndroidAutofillProvider::OnSelectControlSelectionChanged(
    AndroidAutofillManager* manager,
    const FormData& form,
    const FormFieldData& field) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (credman_sheet_status_ == CredManBottomSheetLifecycle::kIsShowing) {
    // Ignore selection changes while CredMan is showing to prevent a
    // compromised renderer from spoofing the session origin (see
    // crbug.com/518115316).
    return;
  }
  if (base::FeatureList::IsEnabled(
          features::kAndroidAutofillFieldsUpdatedOnSelect)) {
    if (!IsLinkedForm(form) ||
        (session_state_ &&
         session_state_->current_field.id == field.global_id())) {
      UpdateCurrentField(manager, form, field);
    }
  }
  if (!IsLinkedForm(form)) {
    StartNewSession(manager, form, field);
    // TODO(crbug.com/40929724): Return early at this point?
  }
  MaybeFireFormFieldDidChange(manager, form, field);
}

void AndroidAutofillProvider::FireSuccessfulSubmission(
    SubmissionSource source) {
  bridge_->OnFormSubmitted(source);
  Reset();
}

void AndroidAutofillProvider::OnFormSubmitted(AndroidAutofillManager* manager,
                                              const FormData& form,
                                              SubmissionSource source) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (credman_sheet_status_ == CredManBottomSheetLifecycle::kIsShowing) {
    // Ignore form submissions while CredMan is showing to prevent a compromised
    // renderer from resetting session state and spoofing the origin (see
    // crbug.com/534856303).
    return;
  }
  if (!IsLinkedManager(manager)) {
    return;
  }

  // In the case of form submissions, we want to perform less strict form
  // comparisons than for other form events (focus change, scroll change, etc.):
  // Even if the page modifies the form between the user interaction and the
  // form submission, we want to inform `AutofillManager` about the submission.
  // Otherwise no saving prompt can be offered.
  if (!IsIdOfLinkedForm(form.global_id())) {
    return;
  }
  CHECK(session_state_ && session_state_->manager);

  FireSuccessfulSubmission(source);
}

void AndroidAutofillProvider::OnFocusOnNonFormField(
    AndroidAutofillManager* manager) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (!IsLinkedManager(manager)) {
    return;
  }

  bridge_->OnFocusChanged(std::nullopt);
}

void AndroidAutofillProvider::OnFocusOnFormField(
    AndroidAutofillManager* manager,
    const FormData& form,
    const FormFieldData& field) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (credman_sheet_status_ == CredManBottomSheetLifecycle::kIsShowing) {
    // While CredMan is active, the user cannot legitimately interact with the
    // page. We ignore this request to prevent a compromised renderer from
    // spoofing the session origin (overwriting `current_field`) in the
    // background. We preserve the session state that triggered CredMan so that
    // the subsequent fill goes to the correct frame. If the user dismisses
    // CredMan, a new session will be started on the next focus event.
    return;
  }
  std::optional<FieldInfo> field_to_focus = StartFocusChange(form, field);
  if (content::RenderFrameHost* rfh =
          GetRenderFrameHost(manager, field.host_frame());
      ShouldShowCredManForField(field, rfh) &&
      ShowCredManSheet(rfh, form.global_id(), field_to_focus)) {
    // Proactively update the current field for same-origin session fields,
    // since the subsequent `OnAskForValuesToFill()` IPC will be ignored while
    // CredMan is showing. If an active session belongs to a different origin,
    // cancel it instead so its datasets cannot outlive the CredMan sheet
    // (crbug.com/581907790).
    if (field_to_focus) {
      UpdateCurrentField(manager, form, field);
    } else if (session_state_ &&
               !session_state_->current_field.origin.IsSameOriginWith(
                   field.origin())) {
      session_state_.reset();
      CancelSession();
    }
    return;  // The focus event will be completed after CredMan closes.
  }
  if (field_to_focus) {
    bridge_->OnFocusChanged(std::move(field_to_focus));
  }
}

std::optional<FieldInfo> AndroidAutofillProvider::StartFocusChange(
    const FormData& form,
    const FormFieldData& field) {
  if (!IsLinkedForm(form)) {
    return std::nullopt;  // Form may have changed or was unfocused meanwhile.
  }
  CHECK(session_state_ && session_state_->form);
  if (!session_state_->current_field.origin.IsSameOriginWith(field.origin())) {
    // A session is scoped to a single origin (crbug.com/578317115); do not
    // carry an existing session across origins on focus changes.
    return std::nullopt;
  }
  FieldInfo field_to_focus;
  if (!session_state_->form->GetFieldByGlobalId(field, &field_to_focus.index)) {
    return std::nullopt;
  }
  field_to_focus.bounds = ToClientAreaBound(field.bounds());
  std::vector<int> indices_with_change =
      session_state_->form->UpdateFieldVisibilities(form);
  if (!indices_with_change.empty()) {
    bridge_->OnFormFieldVisibilitiesDidChange(std::move(indices_with_change));
  }
  return field_to_focus;
}

void AndroidAutofillProvider::MaybeFireFormFieldDidChange(
    AndroidAutofillManager* manager,
    const FormData& form,
    const FormFieldData& field) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  FieldInfo field_info;
  if (!IsLinkedForm(form)) {
    return;
  }
  CHECK(session_state_ && session_state_->form);
  if (!session_state_->form->GetFieldByGlobalId(field, &field_info.index)) {
    return;
  }
  // Propagate the changed values to Java.
  session_state_->form->OnFormFieldDidChange(field_info.index, field.value());
  field_info.bounds = ToClientAreaBound(field.bounds());
  bridge_->OnFormFieldDidChange(field_info);
}

void AndroidAutofillProvider::OnDidAutofillForm(AndroidAutofillManager* manager,
                                                const FormData& form) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (!session_state_ || manager != session_state_->manager.get() ||
      !IsIdOfLinkedForm(form.global_id())) {
    return;
  }
  // TODO(crbug.com/40760916): Investigate passing the actually filled fields,
  // in case the passed fields to be filled are different from the fields that
  // were actually filled.
  bridge_->OnDidAutofillForm();
}

void AndroidAutofillProvider::OnHidePopup(AndroidAutofillManager* manager) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (session_state_ && manager == session_state_->manager.get()) {
    bridge_->HideDatalistPopup();
    session_state_->last_queried_field_rfh_id = {};
  }
}

void AndroidAutofillProvider::OnServerPredictionsAvailable(
    AndroidAutofillManager& manager,
    FormGlobalId form_id) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  MaybeSendPrefillRequest(manager, form_id);

  if (!IsIdOfLinkedForm(form_id)) {
    return;
  }

  CHECK(session_state_ && session_state_->manager);
  const FormStructure* form_structure =
      session_state_->manager->FindCachedFormById(form_id);
  if (!form_structure) {
    return;
  }
  session_state_->form->UpdateFieldTypes(*form_structure);
  bridge_->OnServerPredictionsAvailable();
}

void AndroidAutofillProvider::OnManagerResetOrDestroyed(
    AndroidAutofillManager* manager) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (!IsLinkedManager(manager)) {
    return;
  }
  Reset();
}

bool AndroidAutofillProvider::GetCachedIsAutofilled(
    const FormFieldData& field) const {
  if (!session_state_ || !session_state_->form) {
    return false;
  }
  const FormFieldData* cached_field =
      session_state_->form->form().FindFieldByGlobalId(field.global_id());
  return cached_field && cached_field->is_autofilled_according_to_renderer();
}

bool AndroidAutofillProvider::IsAutofillDisabled() const {
  return bridge_->IsAutofillDisabled();
}

bool AndroidAutofillProvider::IntendsToShowBottomSheet(
    AutofillManager& manager,
    FormGlobalId form,
    FieldGlobalId field,
    const FormData& form_data) const {
  const FormFieldData* found_field = form_data.FindFieldByGlobalId(field);
  const bool intends_to_show_credman =
      found_field &&
      IntendsToShowCredMan(
          *found_field,
          GetRenderFrameHost(&manager, found_field->host_frame()));
  // `AutofillManager.showAutofillDialog()` is deprecated in Android 16 and
  // always returns false, so don't suppress the keyboard for prefill requests
  // on Android 16+. Also skip suppression if the form's field IDs no longer
  // match the cached form, since Java will not try to show the bottom sheet.
  const bool skip_unneeded_suppression = base::FeatureList::IsEnabled(
      features::kAndroidAutofillSkipPrefillKeyboardSuppression);
  const bool should_suppress_for_prefill =
      ArePrefillRequestsSupported() &&
      (!skip_unneeded_suppression ||
       base::android::android_info::sdk_int() <
           base::android::android_info::SDK_VERSION_BAKLAVA);
  // `kAndroidAutofillDisablePrefillKeyboardSuppression` is queried last, so
  // that only clients whose keyboard would otherwise be suppressed for a
  // prefill request join its experiment.
  return intends_to_show_credman ||
         (should_suppress_for_prefill && !has_used_cached_form_ &&
          cached_data_ && cached_data_->cached_form &&
          form == cached_data_->cached_form->form().global_id() &&
          (!skip_unneeded_suppression ||
           std::ranges::equal(cached_data_->cached_form->form().fields(),
                              form_data.fields(), {}, &FormFieldData::global_id,
                              &FormFieldData::global_id)) &&
          !base::FeatureList::IsEnabled(
              features::kAndroidAutofillDisablePrefillKeyboardSuppression));
}

bool AndroidAutofillProvider::WasBottomSheetJustShown(
    AutofillManager& manager) {
  if (credman_sheet_status_ == CredManBottomSheetLifecycle::kIsShowing) {
    return true;
  }
  // TODO(crbug.com/40284788) Remove the timer once a fix is landed on the
  // renderer side.
  was_shown_bottom_sheet_timer_.Start(
      FROM_HERE, kWasBottomSheetShownFlipTimeout, this,
      &AndroidAutofillProvider::SetBottomSheetShownOff);
  // If prefill keyboard suppression is disabled, the keyboard isn't suppressed
  // while the prefill bottom sheet is showing either.
  return was_bottom_sheet_just_shown_ &&
         !base::FeatureList::IsEnabled(
             features::kAndroidAutofillDisablePrefillKeyboardSuppression);
}

void AndroidAutofillProvider::SetBottomSheetShownOff() {
  was_bottom_sheet_just_shown_ = false;
}

bool MayOfferUsefulPasskeyOptions(WebAuthnCredManDelegate* delegate) {
  if (!delegate) {
    return false;  // Needs delegate to trigger CredMan:
  }
  // Needs *more* than the hybrid option for passkeys. With a request in flux,
  // the remaining chance is hope enough. This needs to be checked on focus.
  return delegate->HasPasskeys() != WebAuthnCredManDelegate::State::kNoPasskeys;
}

bool AndroidAutofillProvider::IntendsToShowCredMan(
    const FormFieldData& field,
    content::RenderFrameHost* rfh) const {
  return AllowCredManOnField(field) &&
         MayOfferUsefulPasskeyOptions(GetCredManDelegate(rfh)) &&
         // Don't show more than once per page:
         credman_sheet_status_ == CredManBottomSheetLifecycle::kNotShown;
}

bool AndroidAutofillProvider::ShouldShowCredManForField(
    const FormFieldData& field,
    content::RenderFrameHost* rfh) {
  if (!AllowCredManOnField(field)) {
    return false;
  }
  WebAuthnCredManDelegate* delegate = GetCredManDelegate(rfh);
  if (!delegate ||
      delegate->HasPasskeys() == WebAuthnCredManDelegate::State::kNotReady) {
    return false;  // Requests not finished.
  }
  if (!MayOfferUsefulPasskeyOptions(delegate)) {
    return false;  // Returning here hides the entry point to hybrid options.
  }
  return credman_sheet_status_ == CredManBottomSheetLifecycle::kNotShown;
}

bool AndroidAutofillProvider::ShowCredManSheet(
    content::RenderFrameHost* rfh,
    FormGlobalId form_id,
    std::optional<FieldInfo> field_to_focus) {
  // Unlike focus (which only auto-shows when `kNotShown`), long-press
  // (`OnTriggerPasskeyRequest`) can re-open a `kClosed` sheet.
  CHECK_NE(credman_sheet_status_, CredManBottomSheetLifecycle::kIsShowing);
  if (WebAuthnCredManDelegate* delegate = GetCredManDelegate(rfh);
      delegate &&
      delegate->HasPasskeys() != WebAuthnCredManDelegate::State::kNotReady) {
    credman_sheet_status_ = CredManBottomSheetLifecycle::kIsShowing;
    credman_sheet_rfh_id_ = rfh->GetGlobalId();
    delegate->SetRequestCompletionCallback(base::BindRepeating(
        &AndroidAutofillProvider::OnCredManUiClosed,
        weak_ptr_factory_.GetWeakPtr(), credman_sheet_rfh_id_,
        std::move(form_id), std::move(field_to_focus),
        delegate->HasPasskeys()));
    delegate->TriggerCredManUi(RequestPasswords(false));
    return true;
  }
  return false;
}

void AndroidAutofillProvider::MaybeInitKeyboardSuppressor() {
  if (keyboard_suppressor_) {
    return;
  }
  keyboard_suppressor_ = std::make_unique<TouchToFillKeyboardSuppressor>(
      ContentAutofillClient::FromWebContents(web_contents()),
      base::BindRepeating(&AndroidAutofillProvider::WasBottomSheetJustShown,
                          base::Unretained(this)),
      base::BindRepeating(&AndroidAutofillProvider::IntendsToShowBottomSheet,
                          base::Unretained(this)),
      kKeyboardSuppressionTimeout);
}

bool AndroidAutofillProvider::IsLinkedManager(
    AndroidAutofillManager* manager) const {
  return session_state_ && manager == session_state_->manager.get();
}

bool AndroidAutofillProvider::IsIdOfLinkedForm(FormGlobalId form_id) const {
  return session_state_ && session_state_->form &&
         session_state_->form->form().global_id() == form_id;
}

bool AndroidAutofillProvider::IsLinkedForm(const FormData& form) const {
  return session_state_ && session_state_->form &&
         session_state_->form->SimilarFormAs(form);
}

gfx::RectF AndroidAutofillProvider::ToClientAreaBound(
    const gfx::RectF& bounding_box) const {
  gfx::Rect client_area = web_contents()->GetContainerBounds();
  return bounding_box + client_area.OffsetFromOrigin();
}

void AndroidAutofillProvider::Reset() {
  const bool has_active_session = session_state_ || cached_data_;
  ClearCredManCompletionCallback(CredManBottomSheetLifecycle::kNotShown);

  // Clear all session-specific state.
  session_state_.reset();

  was_shown_bottom_sheet_timer_.Stop();
  was_bottom_sheet_just_shown_ = false;

  if (has_active_session) {
    CancelSession();
  }

  // Resets the Java instance and hides the datalist popup if there is one.
  bridge_->Reset();
  // TODO(crbug.com/40283554): Also send an unfocus event to make sure that
  // the Autofill session is truly terminated.
}

void AndroidAutofillProvider::CancelSession() {
  // `bridge_->CancelSession()` discards the framework's cached virtual view
  // responses, so it is safe to recycle session IDs starting from
  // `kMinimumSessionId` again.
  last_session_id_ = std::nullopt;
  cached_data_ = std::nullopt;
  has_used_cached_form_ = false;
  was_bottom_sheet_just_shown_ = false;
  was_shown_bottom_sheet_timer_.Stop();
  bridge_->CancelSession();
}

SessionId AndroidAutofillProvider::CreateSessionId() {
  // Android's `AutofillSession` retains responses from earlier forms in the
  // same framework session keyed by virtual view ID (`(session_id << 16) |
  // field_index`). Cancel the framework session before wrapping the 16-bit
  // counter so recycled session IDs cannot collide with a previously cached
  // form or prefill request.
  if (last_session_id_ == kMaximumSessionId) {
    CancelSession();
  }
  last_session_id_ = last_session_id_ ? SessionId(last_session_id_->value() + 1)
                                      : kMinimumSessionId;
  return *last_session_id_;
}

bool AndroidAutofillProvider::ArePrefillRequestsSupported() const {
  return base::android::android_info::sdk_int() >=
         kMinimumSdkVersionForPrefillRequests;
}

void AndroidAutofillProvider::MaybeSendPrefillRequest(
    const AndroidAutofillManager& manager,
    FormGlobalId form_id) {
  // A prefill request cannot fill without a session (see `StartNewSession()`),
  // but it would still send the form to the Autofill service and suppress the
  // keyboard in anticipation of a bottom sheet.
  if (!ArePrefillRequestsSupported() ||
      ShouldBlockForCertificateError(web_contents())) {
    return;
  }

  // Return if there has already been a cache request or if there is already
  // an ongoing Autofill session.
  if (cached_data_ || (session_state_ && session_state_->form)) {
    return;
  }

  const FormStructure* const form_structure =
      manager.FindCachedFormById(form_id);
  if (!form_structure) {
    return;
  }
  std::unique_ptr<PasswordForm> pw_form = ParseToPasswordForm(*form_structure);
  if (!pw_form || !ShouldCachePasswordForm(*pw_form)) {
    return;
  }

  const SessionId session_id = CreateSessionId();
  cached_data_.emplace();
  cached_data_->prefill_request_creation_time = base::TimeTicks::Now();
  cached_data_->cached_form = std::make_unique<FormDataAndroid>(
      form_structure->ToFormData(), session_id);
  cached_data_->cached_form->UpdateFieldTypes(*form_structure);
  if (std::optional<PasswordParserOverrides> overrides =
          PasswordParserOverrides::FromLoginForm(*pw_form, *form_structure)) {
    // If we manage to match the fields that the password form parser
    // identified as username and password fields, override their types.
    cached_data_->password_parser_overrides = *std::move(overrides);
    cached_data_->cached_form->UpdateFieldTypes(
        cached_data_->password_parser_overrides.ToFieldTypeMap());
  }
  bridge_->SendPrefillRequest(*cached_data_->cached_form);
}

base::flat_map<FieldGlobalId, FieldType>
AndroidAutofillProvider::PasswordParserOverrides::ToFieldTypeMap() const {
  base::flat_map<FieldGlobalId, FieldType> result;
  if (username_field_id) {
    result.emplace(*username_field_id, FieldType::USERNAME);
  }
  if (password_field_id) {
    result.emplace(*password_field_id, FieldType::PASSWORD);
  }
  return result;
}

// static
std::optional<AndroidAutofillProvider::PasswordParserOverrides>
AndroidAutofillProvider::PasswordParserOverrides::FromLoginForm(
    const PasswordForm& pw_form,
    const FormStructure& form_structure) {
  PasswordParserOverrides result;
  for (const std::unique_ptr<AutofillField>& field : form_structure) {
    if (field->renderer_id() == pw_form.username_element_renderer_id) {
      if (result.username_field_id) {
        return std::nullopt;
      }
      result.username_field_id = field->global_id();
    } else if (field->renderer_id() == pw_form.password_element_renderer_id) {
      if (result.password_field_id) {
        return std::nullopt;
      }
      result.password_field_id = field->global_id();
    }
  }

  if (!result.username_field_id || !result.password_field_id) {
    return std::nullopt;
  }
  return result;
}

AndroidAutofillProvider::SessionState::SessionState() = default;

AndroidAutofillProvider::SessionState::SessionState(SessionState&&) = default;

AndroidAutofillProvider::SessionState&
AndroidAutofillProvider::SessionState::operator=(SessionState&&) = default;

AndroidAutofillProvider::SessionState::~SessionState() = default;

AndroidAutofillProvider::CachedData::CachedData() = default;

AndroidAutofillProvider::CachedData::CachedData(CachedData&&) = default;

AndroidAutofillProvider::CachedData&
AndroidAutofillProvider::CachedData::operator=(CachedData&&) = default;

AndroidAutofillProvider::CachedData::~CachedData() = default;

void AndroidAutofillProvider::ClearCredManCompletionCallback(
    CredManBottomSheetLifecycle new_status) {
  CHECK_NE(new_status, CredManBottomSheetLifecycle::kIsShowing);
  credman_sheet_status_ = new_status;
  if (!credman_sheet_rfh_id_) {
    return;
  }
  if (content::RenderFrameHost* rfh =
          content::RenderFrameHost::FromID(credman_sheet_rfh_id_)) {
    if (WebAuthnCredManDelegate* delegate = GetCredManDelegate(rfh)) {
      delegate->SetRequestCompletionCallback(base::DoNothing());
    }
  }
  credman_sheet_rfh_id_ = {};
}

void AndroidAutofillProvider::OnCredManUiClosed(
    content::GlobalRenderFrameHostId rfh_id,
    FormGlobalId form_id,
    std::optional<FieldInfo> field_to_focus,
    WebAuthnCredManDelegate::State has_passkeys,
    bool success) {
  // Ignore stale callbacks from a frame whose sheet was already closed or
  // reset.
  if (credman_sheet_status_ != CredManBottomSheetLifecycle::kIsShowing ||
      credman_sheet_rfh_id_ != rfh_id) {
    return;
  }
  ClearCredManCompletionCallback(CredManBottomSheetLifecycle::kClosed);
  if (keyboard_suppressor_) {
    keyboard_suppressor_->Unsuppress();
  }
  if (!success && field_to_focus && IsIdOfLinkedForm(form_id)) {
    // TODO: crbug.com/332471454 - Open the keyboard.
    bridge_->OnFocusChanged(field_to_focus);
  }
  base::UmaHistogramEnumeration(
      "Autofill.ConditionalPasskeysFlow.PasskeysState", has_passkeys);
}

}  // namespace autofill
