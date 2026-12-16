// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_manual_fallback_flow.h"

#include <algorithm>
#include <optional>
#include <string>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/utf_string_conversions.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/integrators/password_manager/password_manager_delegate.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_hiding_reason.h"
#include "components/autofill/core/browser/ui/popup_open_enums.h"
#include "components/autofill/core/common/aliases.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/form_fetcher_impl.h"
#include "components/password_manager/core/browser/form_parsing/form_data_parser.h"
#include "components/password_manager/core/browser/manage_passwords_referrer.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_cache.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_constants.h"
#include "components/password_manager/core/browser/password_manager_driver.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_manual_fallback_metrics_recorder.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/password_ui_utils.h"
#include "components/password_manager/core/browser/ui/credential_ui_entry.h"
#include "url/gurl.h"

namespace password_manager {

namespace {
using autofill::Suggestion;

// If `label` was made for an empty username, then return the empty string,
// otherwise return `label`.
std::u16string GetUsernameFromLabel(const std::u16string& label) {
  return label == l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_EMPTY_LOGIN)
             ? std::u16string()
             : label;
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_CHROMEOS)
// Returns the password form corresponding to the `payload` data. In most
// cases there is only one such form stored, but having more than one or no
// forms is also possible. If there is more than one form, showing any of them
// is acceptable and the first one found is returned. The absence of forms is
// expected to be even rarer, `std::nullopt` is returned in this case (no bubble
// is triggered).
std::optional<password_manager::PasswordForm> GetCorrespondingPasswordForm(
    const Suggestion::PasswordSuggestionDetails& payload,
    const SavedPasswordsPresenter& presenter) {
  const std::vector<CredentialUIEntry>& credential_ui_entries =
      presenter.GetSavedCredentials();
  const auto& found_credential_it = std::ranges::find_if(
      credential_ui_entries, [&payload](const CredentialUIEntry& ui_entry) {
        return ui_entry.username == payload.username &&
               ui_entry.password == payload.password &&
               std::ranges::contains(
                   ui_entry.GetAffiliatedDomains(), payload.signon_realm,
                   &CredentialUIEntry::DomainInfo::signon_realm);
      });

  if (found_credential_it == credential_ui_entries.end()) {
    return std::nullopt;
  }

  const std::vector<PasswordForm> forms = ToPasswordForms(
      presenter.GetCorrespondingStoredCredentials(*found_credential_it));
  const std::vector<PasswordForm>::const_iterator& found_form_it =
      std::ranges::find_if(forms, [&payload](const PasswordForm& form) {
        return form.signon_realm == payload.signon_realm;
      });
  CHECK(found_form_it != forms.end());
  return *found_form_it;
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) ||
        // BUILDFLAG(IS_CHROMEOS)

}  // namespace

PasswordManualFallbackFlow::PasswordManualFallbackFlow(
    PasswordManagerDriver* password_manager_driver,
    autofill::AutofillClient* autofill_client,
    PasswordManagerClient* password_client,
    PasswordManualFallbackMetricsRecorder* manual_fallback_metrics_recorder,
    const PasswordFormCache* password_form_cache,
    std::unique_ptr<SavedPasswordsPresenter> passwords_presenter)
    : suggestion_generator_(password_manager_driver,
                            password_client,
                            autofill_client),
      password_manager_driver_(password_manager_driver),
      autofill_client_(autofill_client),
      password_client_(password_client),
      manual_fallback_metrics_recorder_(manual_fallback_metrics_recorder),
      password_form_cache_(password_form_cache),
      passwords_presenter_(std::move(passwords_presenter)) {
  passwords_presenter_observation_.Observe(passwords_presenter_.get());
  passwords_presenter_->Init();

  manual_fallback_metrics_recorder_->DataFetchingStarted();

  const GURL origin_as_gurl = password_manager_driver_->GetLastCommittedURL();
  password_manager::PasswordFormDigest form_digest(
      password_manager::PasswordForm::Scheme::kHtml,
      password_manager::GetSignonRealm(origin_as_gurl), origin_as_gurl);
  form_fetcher_ = std::make_unique<FormFetcherImpl>(
      form_digest, password_client, /*should_migrate_http_passwords=*/false);
  form_fetcher_->set_filter_grouped_credentials(false);
  form_fetcher_->AddConsumer(this);
  form_fetcher_->Fetch();
}

PasswordManualFallbackFlow::~PasswordManualFallbackFlow() {
  CancelBiometricReauthIfOngoing();
  // Hiding the popup must not call back into `this`, which is being destroyed,
  // possibly together with its driver (e.g. when its frame is deleted).
  weak_ptr_factory_.InvalidateWeakPtrs();
  // The weak pointers are gone, so the popup reports no filling product.
  // Matching session IDs identify it as ours.
  if (autofill_client_ && last_session_id_ &&
      last_session_id_ ==
          autofill_client_->GetSessionIdForCurrentAutofillSuggestions()) {
    autofill_client_->HideSuggestions(
        autofill::SuggestionHidingReason::kStaleData, /*product=*/std::nullopt);
  }
  form_fetcher_->RemoveConsumer(this);
}

// static
bool PasswordManualFallbackFlow::SupportsSuggestionType(
    autofill::SuggestionType type) {
  switch (type) {
    case autofill::SuggestionType::kPasswordEntry:
    case autofill::SuggestionType::kPasswordFieldByFieldFilling:
    case autofill::SuggestionType::kFillPassword:
    case autofill::SuggestionType::kViewPasswordDetails:
    case autofill::SuggestionType::kAllSavedPasswordsEntry:
    case autofill::SuggestionType::kWebauthnSignInWithAnotherDevice:
    case autofill::SuggestionType::kWebauthnPasskeyQrCode:
      return true;
    default:
      return false;
  }
}

void PasswordManualFallbackFlow::OnFetchCompleted() {
  if (flow_state_ == FlowState::kCreated) {
    flow_state_ = FlowState::kSuggestedPasswordsReady;
  } else if (flow_state_ == FlowState::kAllUserPasswordsFetched) {
    flow_state_ = FlowState::kFlowInitialized;
    // The flow state transition to `FlowState::kFlowInitialized` can happen
    // only once.
    if (on_all_password_data_ready_) {
      std::move(on_all_password_data_ready_).Run();
    }
  }
}

void PasswordManualFallbackFlow::OnSavedPasswordsChanged(
    const PasswordStoreChangeList& changes) {
  if (flow_state_ == FlowState::kCreated) {
    flow_state_ = FlowState::kAllUserPasswordsFetched;
  } else if (flow_state_ == FlowState::kSuggestedPasswordsReady) {
    flow_state_ = FlowState::kFlowInitialized;
    // The flow state transition to `FlowState::kFlowInitialized` can happen
    // only once.
    if (on_all_password_data_ready_) {
      std::move(on_all_password_data_ready_).Run();
    }
  }
}

void PasswordManualFallbackFlow::RunFlow(
    const autofill::FieldGlobalId& field_id,
    const gfx::RectF& bounds,
    base::i18n::TextDirection text_direction) {
  // `ContentPasswordManagerDriverFactory::DidFinishNavigation()` keeps BFCached
  // drivers and their `PasswordManualFallbackFlow` alive without calling
  // `DidNavigateFrame()`, whereas Autofill popups are `WebContents`-level UI.
  // Bail out if the originating frame is no longer active.
  if (!password_manager_driver_->CanShowAutofillUi()) {
    return;
  }
  field_id_ = field_id;
  bounds_ = bounds;
  text_direction_ = text_direction;

  if (flow_state_ != FlowState::kFlowInitialized) {
    on_all_password_data_ready_ =
        base::BindOnce(&PasswordManualFallbackFlow::RunFlowImpl,
                       base::Unretained(this), bounds, text_direction);
    return;
  }
  RunFlowImpl(bounds, text_direction);
}

void PasswordManualFallbackFlow::OnSuggestionsShown(
    base::span<const Suggestion> suggestions,
    const SuggestionUiMetadata& metadata) {
  if (metadata.is_subpopup()) {
    // This event corresponds to a sub-popup - we can ignore it.
    return;
  }
  const PasswordForm* const form = password_form_cache_->GetPasswordForm(
      password_manager_driver_, field_id_.renderer_id);
  manual_fallback_metrics_recorder_->OnDidShowSuggestions(
      IsTriggerFieldRelevantInPasswordForm(form));

  if (std::ranges::contains(suggestions,
                            autofill::SuggestionType::kWebauthnPasskeyQrCode,
                            &Suggestion::type)) {
    if (autofill::PasswordManagerDelegate* password_manager_delegate =
            password_manager_driver_->GetPasswordManagerDelegate()) {
      password_manager_delegate->OnWebauthnInlineQrCodeSuggestionShown();
    }
  }
}

void PasswordManualFallbackFlow::OnSuggestionsHidden(
    autofill::SuggestionHidingReason reason) {}

bool PasswordManualFallbackFlow::OnFilterChanged(const std::u16string& filter) {
  return false;
}

bool PasswordManualFallbackFlow::OnSearchSubmitted(
    const std::u16string& filter) {
  return false;
}

void PasswordManualFallbackFlow::DidSelectSuggestion(
    const Suggestion& suggestion,
    const autofill::FormGlobalId& form_id,
    const autofill::FieldGlobalId& field_id) {
  CHECK(SupportsSuggestionType(suggestion.type));
  if (!password_manager_driver_->CanShowAutofillUi()) {
    return;
  }
  if (!suggestion.IsAcceptable()) {
    return;
  }
  switch (suggestion.type) {
    case autofill::SuggestionType::kPasswordEntry: {
      const auto entry_payload =
          suggestion.GetPayload<Suggestion::PasswordSuggestionDetails>();
      if (base::FeatureList::IsEnabled(
              password_manager::features::
                  kFallbackNoPreviewForCrossDomainCredentials) &&
          entry_payload.is_cross_domain) {
        // Do not preview cross-domain credentials to avoid leaking sensitive
        // data without a consent.
        return;
      }
      const PasswordForm* form = password_form_cache_->GetPasswordForm(
          password_manager_driver_, field_id_.renderer_id);
      if (!form) {
        return;
      }
      password_manager_driver_->PreviewSuggestionById(
          form->username_element_renderer_id,
          form->password_element_renderer_id,
          GetUsernameFromLabel(suggestion.labels[0][0].value),
          std::u16string(kPasswordPreviewMask));
      break;
    }
    case autofill::SuggestionType::kPasswordFieldByFieldFilling: {
      if (base::FeatureList::IsEnabled(
              password_manager::features::
                  kFallbackNoPreviewForCrossDomainCredentials) &&
          suggestion.GetPayload<Suggestion::PasswordSuggestionDetails>()
              .is_cross_domain) {
        // Do not preview cross-domain credentials to avoid leaking sensitive
        // data without a consent.
        return;
      }
      password_manager_driver_->PreviewField(field_id_.renderer_id,
                                             suggestion.main_text.value);
      break;
    }
    case autofill::SuggestionType::kWebauthnSignInWithAnotherDevice:
    case autofill::SuggestionType::kWebauthnPasskeyQrCode:
      if (auto* password_manager_delegate =
              password_manager_driver_->GetPasswordManagerDelegate()) {
        password_manager_delegate->SelectSuggestion(suggestion);
      }
      break;
    case autofill::SuggestionType::kFillPassword:
    case autofill::SuggestionType::kViewPasswordDetails:
    case autofill::SuggestionType::kAllSavedPasswordsEntry:
      // No preview for these suggestions.
      break;
    default:
      // Other suggestion types are not supported.
      NOTREACHED();
  }
}

void PasswordManualFallbackFlow::DidAcceptSuggestion(
    const Suggestion& suggestion,
    const SuggestionMetadata& metadata,
    const autofill::FormGlobalId& form_id,
    const autofill::FieldGlobalId& field_id) {
  CHECK(SupportsSuggestionType(suggestion.type));
  // Ignore stale suggestion acceptances from an inactive (e.g. BFCached) frame
  // so they cannot fill fields, open `WebContents`-level UI, record acceptance
  // metrics, or call `HideSuggestions()` on the newly active frame's popup.
  if (!password_manager_driver_->CanShowAutofillUi()) {
    return;
  }
  if (!suggestion.IsAcceptable()) {
    return;
  }
  const PasswordForm* const form = password_form_cache_->GetPasswordForm(
      password_manager_driver_, field_id_.renderer_id);
  manual_fallback_metrics_recorder_->OnDidFillSuggestion(
      IsTriggerFieldRelevantInPasswordForm(form));
  base::UmaHistogramEnumeration("Autofill.Suggestions.AcceptedType",
                                suggestion.type);
  base::UmaHistogramBoolean(
      "PasswordManager.ManualFallback.AcceptedSuggestion.SearchInputUsed",
      metadata.from_search_result);
  base::UmaHistogramBoolean(
      "PasswordManager.ManualFallback.AcceptedSuggestion.FromRootPopup",
      metadata.sub_popup_level() == 0);

  switch (suggestion.type) {
    case autofill::SuggestionType::kPasswordEntry: {
      if (!form) {
        return;
      }
      Suggestion::PasswordSuggestionDetails payload =
          suggestion.GetPayload<Suggestion::PasswordSuggestionDetails>();
      EnsureCrossDomainPasswordUsageGetsConsent(
          payload, /*on_allowed=*/base::BindOnce(
              &PasswordManualFallbackFlow::MaybeAuthenticateBeforeFilling,
              weak_ptr_factory_.GetWeakPtr(),
              base::BindOnce(
                  &PasswordManagerDriver::FillSuggestionById,
                  base::Unretained(password_manager_driver_),
                  form->username_element_renderer_id,
                  form->password_element_renderer_id,
                  GetUsernameFromLabel(suggestion.labels[0][0].value),
                  payload.password,
                  autofill::AutofillSuggestionTriggerSource::
                      kManualFallbackPasswords),
              /*is_password_filled_in_non_password_field=*/false));
      break;
    }
    case autofill::SuggestionType::kPasswordFieldByFieldFilling:
      password_manager_driver_->FillField(
          field_id_.renderer_id, suggestion.main_text.value,
          autofill::FieldPropertiesFlags::
              kAutofilledPasswordFormFilledViaManualFallback,
          base::DoNothing());
      break;
    case autofill::SuggestionType::kFillPassword: {
      Suggestion::PasswordSuggestionDetails payload =
          suggestion.GetPayload<Suggestion::PasswordSuggestionDetails>();
      EnsureCrossDomainPasswordUsageGetsConsent(
          payload, /*on_allowed=*/base::BindOnce(
              &PasswordManualFallbackFlow::MaybeAuthenticateBeforeFilling,
              weak_ptr_factory_.GetWeakPtr(),
              base::BindOnce(
                  [](PasswordManagerDriver* driver,
                     autofill::FieldRendererId field_id,
                     const PasswordString& password) {
                    driver->FillField(
                        field_id, password.value(),
                        autofill::FieldPropertiesFlags::
                            kAutofilledPasswordFormFilledViaManualFallback,
                        base::DoNothing());
                  },
                  base::Unretained(password_manager_driver_),
                  field_id_.renderer_id, payload.password),

              // Request reauth if filling the password on a non password field.
              form ? field_id_.renderer_id != form->password_element_renderer_id
                   : true));
      break;
    }
    case autofill::SuggestionType::kViewPasswordDetails: {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_CHROMEOS)
      std::optional<password_manager::PasswordForm> credentials =
          GetCorrespondingPasswordForm(
              suggestion.GetPayload<Suggestion::PasswordSuggestionDetails>(),
              *passwords_presenter_);
      if (credentials) {
        password_client_->OpenPasswordDetailsBubble(*credentials);
      }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) ||
        // BUILDFLAG(IS_CHROMEOS)
      break;
    }
    case autofill::SuggestionType::kAllSavedPasswordsEntry:
      password_client_->NavigateToManagePasswordsPage(
          ManagePasswordsReferrer::kPasswordDropdown);
      metrics_util::LogPasswordSuggestionSelected(
          metrics_util::PasswordDropdownSelectedOption::kShowAll,
          password_client_->IsOffTheRecord());
      break;
    case autofill::SuggestionType::kWebauthnSignInWithAnotherDevice:
    case autofill::SuggestionType::kWebauthnPasskeyQrCode:
      if (auto* password_manager_delegate =
              password_manager_driver_->GetPasswordManagerDelegate()) {
        password_manager_delegate->AcceptSuggestion(suggestion, metadata);
      }
      break;
    default:
      // Other suggestion types are not supported.
      NOTREACHED();
  }
  autofill_client_->HideSuggestions(
      autofill::SuggestionHidingReason::kAcceptSuggestion,
      GetMainFillingProduct());
}

bool PasswordManualFallbackFlow::RemoveSuggestion(
    const Suggestion& suggestion) {
  // Password suggestions cannot be deleted this way.
  // See http://crbug.com/329038#c15
  return false;
}

void PasswordManualFallbackFlow::ClearPreviewedForm() {
  password_manager_driver_->ClearPreviewedForm();
}

autofill::FillingProduct PasswordManualFallbackFlow::GetMainFillingProduct()
    const {
  return autofill::FillingProduct::kPassword;
}

void PasswordManualFallbackFlow::OnTabSelected(
    autofill::TabbedPaneTabType tab_type) {
  // Tabbed panes do not currently exist for passwords.
  NOTREACHED();
}

autofill::FieldGlobalId PasswordManualFallbackFlow::GetQueriedFieldId() const {
  return field_id_;
}

void PasswordManualFallbackFlow::RunFlowImpl(
    const gfx::RectF& bounds,
    base::i18n::TextDirection text_direction) {
  // `RunFlowImpl()` can run asynchronously via `on_all_password_data_ready_`
  // once `SavedPasswordsPresenter` and `FormFetcher` finish reading from the
  // store. Re-check `CanShowAutofillUi()` in case the frame entered
  // BackForwardCache while password data was loading, preventing the
  // `WebContents`-level popup from appearing over the newly active page.
  if (!password_manager_driver_->CanShowAutofillUi()) {
    return;
  }
  const PasswordForm* const password_form =
      password_form_cache_->GetPasswordForm(password_manager_driver_,
                                            field_id_.renderer_id);
  // Generate suggestions for the given context. IsTriggeredOnPasswordForm is
  // targeting contexts where the focused field is a relevant field in the
  // parsed password form and the form contains at most one password field.
  std::vector<Suggestion> suggestions =
      suggestion_generator_.GetManualFallbackSuggestions(
          base::ToVector(form_fetcher_->GetBestMatches(),
                         [](const auto& cred) { return ToPasswordForm(cred); }),
          passwords_presenter_->GetSavedPasswords(),
          IsTriggeredOnPasswordForm(
              password_form &&
              IsTriggerFieldRelevantInPasswordForm(password_form) &&
              !password_form->HasNewPasswordElement()));
  // TODO(crbug.com/41474723): Set the right `form_control_ax_id`.
  // TODO(crbug.com/563089510): Set the right FormGlobalId.
  autofill::AutofillClient::PopupOpenArgs open_args(
      autofill::FormGlobalId(), field_id_, bounds, text_direction,
      std::move(suggestions),
      autofill::AutofillSuggestionTriggerSource::kManualFallbackPasswords,
      /*form_control_ax_id=*/0, autofill::PopupAnchorType::kField);
  last_session_id_ = autofill_client_->ShowAutofillSuggestions(
      open_args, weak_ptr_factory_.GetWeakPtr());
}

void PasswordManualFallbackFlow::MaybeAuthenticateBeforeFilling(
    base::OnceClosure fill_fields,
    bool is_password_filled_in_non_password_field) {
  CancelBiometricReauthIfOngoing();
  // This method can run asynchronously after the user accepts the cross-domain
  // confirmation popup. Verify the frame is still active before prompting for
  // OS reauth or filling credentials.
  if (!password_manager_driver_->CanShowAutofillUi()) {
    return;
  }
  bool authentication_required = false;
  std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator;
  if (!base::FeatureList::IsEnabled(features::kDeviceReauthRefactor)) {
    authenticator = password_client_->GetDeviceAuthenticator();
    authentication_required =
        password_client_->IsReauthBeforeFillingRequiredLegacy(
            authenticator.get()) ||
        is_password_filled_in_non_password_field;
  } else {
    std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker> checker =
        password_client_->GetDeviceAuthAvailabilityChecker();
    authentication_required =
        password_client_->IsReauthBeforeFillingRequired(checker.get()) ||
        is_password_filled_in_non_password_field;
    if (authentication_required) {
      authenticator = password_client_->GetDeviceAuthenticator();
    }
  }

  if (!authentication_required || !authenticator) {
    std::move(fill_fields).Run();
    return;
  }

  authenticator_ = std::move(authenticator);

  std::u16string message;
  auto on_reath_complete =
      base::BindOnce(&PasswordManualFallbackFlow::OnBiometricReauthCompleted,
                     weak_ptr_factory_.GetWeakPtr(), std::move(fill_fields));

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  const std::u16string origin = base::UTF8ToUTF16(GetShownOrigin(
      url::Origin::Create(password_manager_driver_->GetLastCommittedURL())));
  message =
      l10n_util::GetStringFUTF16(IDS_PASSWORD_MANAGER_FILLING_REAUTH, origin);
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  authenticator_->AuthenticateWithMessage(
      message, metrics_util::TimeCallbackMediumTimes(
                   std::move(on_reath_complete),
                   "PasswordManager.PasswordFilling.AuthenticationTime2"));
}

void PasswordManualFallbackFlow::OnBiometricReauthCompleted(
    base::OnceClosure fill_fields,
    bool auth_succeeded) {
  authenticator_.reset();
  base::UmaHistogramBoolean(
      "PasswordManager.PasswordFilling.AuthenticationResult", auth_succeeded);
  // OS biometric/device authentication completes asynchronously; drop the fill
  // if the originating frame became inactive while authentication was pending.
  if (!auth_succeeded || !password_manager_driver_->CanShowAutofillUi()) {
    return;
  }
  std::move(fill_fields).Run();
}

void PasswordManualFallbackFlow::CancelBiometricReauthIfOngoing() {
  if (!authenticator_) {
    return;
  }
  authenticator_->Cancel();
  authenticator_.reset();
}

void PasswordManualFallbackFlow::EnsureCrossDomainPasswordUsageGetsConsent(
    const Suggestion::PasswordSuggestionDetails& payload,
    base::OnceClosure on_allowed) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || \
    BUILDFLAG(IS_CHROMEOS)
  if (payload.is_cross_domain) {
    CHECK(payload.display_signon_realm);
    cross_domain_confirmation_popup_controller_ =
        password_client_->ShowCrossDomainConfirmationPopup(
            bounds_, text_direction_,
            password_manager_driver_->GetLastCommittedURL(),
            payload.display_signon_realm.value(), /*show_warning_text=*/false,
            std::move(on_allowed));
    return;
  }
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) ||
        // BUILDFLAG(IS_CHROMEOS)

  std::move(on_allowed).Run();
}

bool PasswordManualFallbackFlow::IsTriggerFieldRelevantInPasswordForm(
    const PasswordForm* password_form) const {
  return password_form &&
         (password_form->username_element_renderer_id ==
              field_id_.renderer_id ||
          password_form->password_element_renderer_id == field_id_.renderer_id);
}

}  // namespace password_manager
