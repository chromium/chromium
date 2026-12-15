// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/keyboard_accessory/android/password_accessory_controller_impl.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/base64.h"
#include "base/check.h"
#include "base/containers/fixed_flat_set.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/trace_event/trace_event.h"
#include "chrome/browser/android/resource_mapper.h"
#include "chrome/browser/autofill/android/autofill_fallback_surface_launcher.h"
#include "chrome/browser/keyboard_accessory/android/accessory_sheet_data.h"
#include "chrome/browser/keyboard_accessory/android/accessory_sheet_enums.h"
#include "chrome/browser/keyboard_accessory/android/manual_filling_controller.h"
#include "chrome/browser/keyboard_accessory/android/manual_filling_utils.h"
#include "chrome/browser/keyboard_accessory/android/password_accessory_controller.h"
#include "chrome/browser/password_manager/android/all_passwords_bottom_sheet_controller.h"
#include "chrome/browser/password_manager/android/grouped_affiliations/acknowledge_grouped_credential_sheet_controller.h"
#include "chrome/browser/password_manager/android/password_generation_controller.h"
#include "chrome/browser/password_manager/android/password_manager_error_message_helper_bridge_impl.h"
#include "chrome/browser/password_manager/android/password_manager_launcher_android.h"
#include "chrome/browser/password_manager/android/password_manager_ui_util_android.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/password_manager/chrome_webauthn_credentials_delegate.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ui/passwords/ui_utils.h"
#include "chrome/browser/webauthn/android/webauthn_request_delegate_android.h"
#include "chrome/grit/generated_resources.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/common/autofill_util.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/password_manager/content/browser/content_password_manager_driver.h"
#include "components/password_manager/core/browser/credential_cache.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/origin_credential_store.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_driver.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_backend_error.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/browser/webauthn_credentials_delegate.h"
#include "components/resources/android/theme_resources.h"
#include "components/sync/service/sync_service_utils.h"
#include "components/url_formatter/elide_url.h"
#include "components/webauthn/android/webauthn_cred_man_delegate.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"

using autofill::AccessorySheetData;
using autofill::AccessorySheetField;
using autofill::FooterCommand;
using autofill::PasskeySection;
using autofill::UserInfo;
using autofill::mojom::FocusedFieldType;
using password_manager::CredentialCache;
using password_manager::UiCredential;
using webauthn::WebAuthnCredManDelegate;
using BlocklistedStatus =
    password_manager::OriginCredentialStore::BlocklistedStatus;
using BackendErrorType = password_manager::PasswordStoreBackendErrorType;
using FillingSource = ManualFillingController::FillingSource;
using IsExactMatch = autofill::UserInfo::IsExactMatch;
using ShouldShowAction = ManualFillingController::ShouldShowAction;
using password_manager_util::GetLoginMatchType;

namespace {

constexpr auto kRequiresTrustedVaultRetrievalErrorTypes =
    base::MakeFixedFlatSet<BackendErrorType>(
        {BackendErrorType::kKeyRetrievalRequired,
         BackendErrorType::kEmptySecurityDomain,
         BackendErrorType::kIrretrievableSecurityDomain});

bool RequiresTrustedVaultRetrieval(
    const std::optional<password_manager::PasswordStoreBackendError>&
        backend_error) {
  return backend_error &&
         kRequiresTrustedVaultRetrievalErrorTypes.contains(backend_error->type);
}

autofill::UserInfo TranslateCredentials(const UiCredential& credential,
                                        const url::Origin& frame_origin,
                                        bool current_field_is_password) {
  CHECK(!credential.origin().opaque(), base::NotFatalUntil::M161);

  UserInfo user_info(
      credential.origin().Serialize(),
      IsExactMatch(credential.match_type() ==
                   password_manager_util::GetLoginMatchType::kExact),
      UserInfo::IsBackupCredential(credential.is_backup_credential().value()));

  std::u16string username = GetDisplayUsername(credential);
  user_info.add_field(
      AccessorySheetField::Builder()
          .SetSuggestionType(
              autofill::AccessorySuggestionType::kCredentialUsername)
          .SetDisplayText(username)
          .SetSelectable(!credential.username().empty())
          .Build());

  user_info.add_field(
      AccessorySheetField::Builder()
          .SetSuggestionType(
              autofill::AccessorySuggestionType::kCredentialPassword)
          .SetDisplayText(credential.password().value())
          .SetA11yDescription(l10n_util::GetStringFUTF16(
              IDS_PASSWORD_MANAGER_ACCESSORY_PASSWORD_DESCRIPTION, username))
          .SetIsObfuscated(true)
          .SetSelectable(current_field_is_password)
          .Build());

  return user_info;
}

std::u16string GetPasswordTitle(
    bool has_credentials,
    std::optional<password_manager::PasswordStoreBackendError> backend_error,
    const url::Origin& origin) {
  const std::u16string elided_url =
      url_formatter::FormatOriginForSecurityDisplay(
          origin, url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC);
  if (RequiresTrustedVaultRetrieval(backend_error)) {
    return l10n_util::GetStringUTF16(
        IDS_PASSWORD_MANAGER_ACCESSORY_TRUSTED_VAULT_KEY_RETRIEVAL_REQUIRED_MESSAGE);
  }
  if (!has_credentials) {
    return l10n_util::GetStringFUTF16(
        IDS_PASSWORD_MANAGER_ACCESSORY_PASSWORD_LIST_EMPTY_MESSAGE, elided_url);
  }
  return std::u16string();
}

password_manager::PasswordManagerDriver* GetPasswordManagerDriver(
    content::WebContents* web_contents) {
  if (content::RenderFrameHost* rfh = web_contents->GetFocusedFrame()) {
    return password_manager::ContentPasswordManagerDriver::
        GetForRenderFrameHost(rfh);
  }
  return nullptr;  // No driver without focused frame!
}

ShouldShowAction ShouldShowCredManReentryAction(
    FocusedFieldType focused_field_type,
    bool has_pending_credman_flow) {
  if (!has_pending_credman_flow) {
    return ShouldShowAction(false);
  }
  switch (focused_field_type) {
    case FocusedFieldType::kFillablePasswordField:
    case FocusedFieldType::kFillableUsernameField:
    case FocusedFieldType::kFillableWebauthnTaggedField:
      return ShouldShowAction(true);
    case FocusedFieldType::kFillableNonSearchField:
    case FocusedFieldType::kFillableSearchField:
    case FocusedFieldType::kFillableTextArea:
    case FocusedFieldType::kContenteditableField:
    case FocusedFieldType::kUnfillableElement:
    case FocusedFieldType::kUnknown:
      return ShouldShowAction(false);
  }
  NOTREACHED() << "Showing undefined for " << focused_field_type;
}

base::span<const UiCredential>::iterator GetUiCredentialForSelection(
    base::span<const UiCredential> matching_creds,
    const AccessorySheetField& suggestion) {
  return std::ranges::find_if(matching_creds, [&](const auto& cred) {
    return suggestion.is_obfuscated()
               ? cred.password() == suggestion.display_text()
               : cred.username() == suggestion.display_text();
  });
}

}  // namespace

PasswordAccessoryControllerImpl::~PasswordAccessoryControllerImpl() {
  // Invalidate weak pointers before canceling because `Cancel()` may
  // synchronously invoke the authentication callback.
  weak_ptr_factory_.InvalidateWeakPtrs();
  if (authenticator_) {
    authenticator_->Cancel();
  }
}

void PasswordAccessoryControllerImpl::RegisterFillingSourceObserver(
    FillingSourceObserver observer) {
  source_observer_ = std::move(observer);
}

std::optional<AccessorySheetData>
PasswordAccessoryControllerImpl::GetSheetData() const {
  // Prevent crashing by returning a nullopt if no field was focused yet or if
  // the frame was (possibly temporarily) unfocused. This signals to the caller
  // that no sheet is available right now.
  if (GetWebContents().GetFocusedFrame() == nullptr) {
    return std::nullopt;
  }
  if (!last_focus_info_) {
    return std::nullopt;
  }
  url::Origin origin = GetFocusedFrameOrigin();
  // If the focused origin doesn't match the last known origin, it is not safe
  // to provide any suggestions (because e.g. information about field type isn't
  // reliable).
  if (!last_focus_info_->origin.IsSameOriginWith(origin)) {
    return std::nullopt;
  }

  std::vector<PasskeySection> passkeys_to_add;
  std::vector<UserInfo> info_to_add;

  const bool is_password_field = last_focus_info_->focused_field_type ==
                                 FocusedFieldType::kFillablePasswordField;
  if (autofill::IsFillable(last_focus_info_->focused_field_type)) {
    info_to_add = base::ToVector(
        credential_cache_->GetCredentialStore(origin).GetCredentials(),
        [&origin, is_password_field](const UiCredential& credential) {
          return TranslateCredentials(credential, origin, is_password_field);
        });
  }

  if (password_manager::PasswordManagerDriver* driver =
          driver_supplier_.Run((&GetWebContents()))) {
    if (password_manager::WebAuthnCredentialsDelegate* credentials_delegate =
            password_client_->GetWebAuthnCredentialsDelegateForDriver(driver)) {
      credentials_delegate->NotifyForPasskeysDisplay();
      auto passkeys = credentials_delegate->GetPasskeys();
      if (passkeys.has_value()) {
        passkeys_to_add = base::ToVector(
            *passkeys.value(),
            [](const password_manager::PasskeyCredential& passkey) {
              return PasskeySection(passkey.display_name(),
                                    passkey.credential_id());
            });
      }
    }
  }
  bool has_suggestions = !info_to_add.empty() || !passkeys_to_add.empty();
  AccessorySheetData data = autofill::CreateAccessorySheetData(
      autofill::AccessoryTabType::PASSWORDS,
      GetPasswordTitle(has_suggestions, credential_cache_->backend_error(),
                       origin),
      std::move(info_to_add), CreateManagePasswordsFooter());
  std::ranges::for_each(std::move(passkeys_to_add),
                        [&data](PasskeySection section) {
                          data.add_passkey_section(std::move(section));
                        });

  if (ShouldShowRecoveryToggle(origin)) {
    BlocklistedStatus blocklisted_status =
        credential_cache_->GetCredentialStore(origin).GetBlocklistedStatus();
    if (blocklisted_status == BlocklistedStatus::kWasBlocklisted ||
        blocklisted_status == BlocklistedStatus::kIsBlocklisted) {
      autofill::OptionToggle option_toggle = autofill::OptionToggle(
          l10n_util::GetStringUTF16(IDS_PASSWORD_SAVING_STATUS_TOGGLE),
          /*enabled=*/blocklisted_status == BlocklistedStatus::kWasBlocklisted,
          autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS);
      data.set_option_toggle(option_toggle);
    }
  }
  return data;
}

void PasswordAccessoryControllerImpl::OnFillingTriggered(
    autofill::FieldGlobalId focused_field_id,
    const AccessorySheetField& selection) {
  EnsureAcknowledgementBeforeFilling(selection);
}

void PasswordAccessoryControllerImpl::OnPasskeySelected(
    const std::vector<uint8_t>& passkey_id) {
  if (password_manager::PasswordManagerDriver* driver =
          driver_supplier_.Run((&GetWebContents()))) {
    if (password_manager::WebAuthnCredentialsDelegate* credentials_delegate =
            password_client_->GetWebAuthnCredentialsDelegateForDriver(driver)) {
      credentials_delegate->SelectPasskey(base::Base64Encode(passkey_id),
                                          base::DoNothing());
    }
  }
}

// static
PasswordAccessoryController* PasswordAccessoryController::GetOrCreate(
    content::WebContents* web_contents,
    CredentialCache* credential_cache) {
  PasswordAccessoryControllerImpl::CreateForWebContents(web_contents,
                                                        credential_cache);
  return PasswordAccessoryControllerImpl::FromWebContents(web_contents);
}

// static
PasswordAccessoryController* PasswordAccessoryController::GetIfExisting(
    content::WebContents* web_contents) {
  return PasswordAccessoryControllerImpl::FromWebContents(web_contents);
}

// static
void PasswordAccessoryControllerImpl::CreateForWebContents(
    content::WebContents* web_contents,
    CredentialCache* credential_cache) {
  DCHECK(web_contents) << "Need valid WebContents to attach controller to!";
  CHECK(credential_cache, base::NotFatalUntil::M161);

  if (!FromWebContents(web_contents)) {
    web_contents->SetUserData(
        UserDataKey(),
        base::WrapUnique(new PasswordAccessoryControllerImpl(
            web_contents, credential_cache, nullptr,
            ChromePasswordManagerClient::FromWebContents(web_contents),
            base::BindRepeating(GetPasswordManagerDriver),
            std::make_unique<AcknowledgeGroupedCredentialSheetController>(),
            std::make_unique<PasswordManagerErrorMessageHelperBridgeImpl>())));
  }
}

// static
void PasswordAccessoryControllerImpl::CreateForWebContentsForTesting(
    content::WebContents* web_contents,
    CredentialCache* credential_cache,
    base::WeakPtr<ManualFillingController> manual_filling_controller,
    password_manager::PasswordManagerClient* password_client,
    PasswordDriverSupplierForFocusedFrame driver_supplier,
    std::unique_ptr<AcknowledgeGroupedCredentialSheetController>
        grouped_credential_sheet_controller,
    std::unique_ptr<PasswordManagerErrorMessageHelperBridge>
        password_manager_error_message_helper_bridge) {
  DCHECK(web_contents) << "Need valid WebContents to attach controller to!";
  DCHECK(!FromWebContents(web_contents)) << "Controller already attached!";
  CHECK(manual_filling_controller, base::NotFatalUntil::M161);
  CHECK(password_client, base::NotFatalUntil::M161);

  web_contents->SetUserData(
      UserDataKey(),
      base::WrapUnique(new PasswordAccessoryControllerImpl(
          web_contents, credential_cache, std::move(manual_filling_controller),
          password_client, std::move(driver_supplier),
          std::move(grouped_credential_sheet_controller),
          std::move(password_manager_error_message_helper_bridge))));
}

void PasswordAccessoryControllerImpl::OnOptionSelected(
    autofill::AccessoryAction selected_action) {
  switch (selected_action) {
    case autofill::AccessoryAction::USE_OTHER_PASSWORD:
      ShowAllPasswords();
      return;
    case autofill::AccessoryAction::MANAGE_PASSWORDS:
      password_manager_launcher::ShowPasswordSettings(
          &GetWebContents(),
          password_manager::ManagePasswordsReferrer::kPasswordsAccessorySheet,
          /*manage_passkeys=*/false);
      return;
    case autofill::AccessoryAction::GENERATE_PASSWORD_MANUAL:
      OnGenerationRequested(
          autofill::password_generation::PasswordGenerationType::kManual);
      GetManualFillingController()->Hide();
      return;
    case autofill::AccessoryAction::GENERATE_PASSWORD_AUTOMATIC:
      OnGenerationRequested(
          autofill::password_generation::PasswordGenerationType::kAutomatic);
      GetManualFillingController()->Hide();
      return;
    case autofill::AccessoryAction::CREDMAN_CONDITIONAL_UI_REENTRY:
      if (password_manager::PasswordManagerDriver* driver =
              driver_supplier_.Run(&GetWebContents())) {
        WebAuthnCredManDelegate* delegate =
            password_client_->GetWebAuthnCredManDelegateForDriver(driver);
        if (!delegate) {
          return;
        }
        switch (WebAuthnCredManDelegate::CredManMode()) {
          case WebAuthnCredManDelegate::CredManEnabledMode::kAllCredMan:
            delegate->TriggerCredManUi(
                WebAuthnCredManDelegate::RequestPasswords(true));
            return;
          case WebAuthnCredManDelegate::CredManEnabledMode::kNonGpmPasskeys:
            delegate->TriggerCredManUi(
                WebAuthnCredManDelegate::RequestPasswords(false));
            return;
          default:
            NOTREACHED() << "WebAuthnCredManDelegate should not be used if "
                            "CredManMode is kNotEnabled!";
        }
      }
      return;
    case autofill::AccessoryAction::CROSS_DEVICE_PASSKEY:
      if (password_manager::PasswordManagerDriver* driver =
              driver_supplier_.Run(&GetWebContents())) {
        if (password_manager::
                WebAuthnCredentialsDelegate* credentials_delegate =
                    password_client_->GetWebAuthnCredentialsDelegateForDriver(
                        driver)) {
          // The option was built for the frame focused at that time. The frame
          // that is focused now may not offer the flow.
          if (!credentials_delegate->IsSecurityKeyOrHybridFlowAvailable()) {
            return;
          }
          credentials_delegate->LaunchSecurityKeyOrHybridFlow();
        }
      }
      return;
    case autofill::AccessoryAction::RETRIEVE_TRUSTED_VAULT_KEY:
      password_manager_error_message_helper_bridge_
          ->StartTrustedVaultKeyRetrievalFlow(
              &GetWebContents(),
              trusted_vault::TrustedVaultUserActionTriggerForUMA::
                  kPasswordManagerKeyboardAccessory,
              base::DoNothing());
      return;
    case autofill::AccessoryAction::AUTOFILL_SUGGESTION:
    case autofill::AccessoryAction::MANAGE_CREDIT_CARDS:
    case autofill::AccessoryAction::MANAGE_ADDRESSES:
    case autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS:
    case autofill::AccessoryAction::MANAGE_LOYALTY_CARDS:
    case autofill::AccessoryAction::AUTOFILL_SUGGESTION_FROM_ACCESSORY_SHEET:
    case autofill::AccessoryAction::DISMISS:
    case autofill::AccessoryAction::COUNT:
      NOTREACHED() << "Unhandled selected action: "
                   << std::to_underlying(selected_action);
  }
}

void PasswordAccessoryControllerImpl::OnToggleChanged(
    autofill::AccessoryAction toggled_action,
    bool enabled) {
  if (toggled_action == autofill::AccessoryAction::TOGGLE_SAVE_PASSWORDS) {
    ChangeCurrentOriginSavePasswordsStatus(enabled);
    return;
  }
  NOTREACHED() << "Unhandled selected action: "
               << std::to_underlying(toggled_action);
}

void PasswordAccessoryControllerImpl::RefreshSuggestionsForField(
    FocusedFieldType focused_field_type,
    bool is_field_eligible_for_manual_generation) {
  // Discard all frame data. This ensures that the data is never used for an
  // incorrect frame.
  last_focus_info_ = std::nullopt;
  all_passwords_helper_.SetLastFocusedFieldType(focused_field_type);

  // Prevent crashing by not acting at all if frame became unfocused at any
  // point. The next time a focus event happens, this will be called again and
  // ensure we show correct data.
  if (GetWebContents().GetFocusedFrame() == nullptr) {
    return;
  }
  url::Origin origin = GetFocusedFrameOrigin();
  if (origin.opaque()) {
    return;  // Don't proceed for invalid origins.
  }
  password_manager::PasswordManagerDriver* driver =
      driver_supplier_.Run(&GetWebContents());
  if (!driver) {
    return;
  }
  TRACE_EVENT0("passwords",
               "PasswordAccessoryControllerImpl::RefreshSuggestionsForField");
  const bool is_generation_allowed_in_frame =
      password_manager_util::ManualPasswordGenerationEnabled(driver) &&
      password_client_->GetPasswordManager()->HaveFormManagersReceivedData(
          driver);

  last_focus_info_.emplace(origin, focused_field_type,
                           is_generation_allowed_in_frame,
                           is_field_eligible_for_manual_generation);

  RefreshSuggestions();
}

void PasswordAccessoryControllerImpl::OnGenerationRequested(
    autofill::password_generation::PasswordGenerationType type) {
  PasswordGenerationController* pwd_generation_controller =
      PasswordGenerationController::GetIfExisting(&GetWebContents());

  CHECK(pwd_generation_controller, base::NotFatalUntil::M161);
  pwd_generation_controller->OnGenerationRequested(type);
}

void PasswordAccessoryControllerImpl::UpdateCredManReentryUi(
    FocusedFieldType focused_field_type) {
  if (WebAuthnCredManDelegate::CredManMode() ==
      WebAuthnCredManDelegate::CredManEnabledMode::kNotEnabled) {
    return;  // No updates required.
  }
  if (password_manager::PasswordManagerDriver* driver =
          driver_supplier_.Run(&GetWebContents())) {
    if (WebAuthnCredManDelegate* delegate =
            password_client_->GetWebAuthnCredManDelegateForDriver(driver)) {
      GetManualFillingController()->OnAccessoryActionAvailabilityChanged(
          ShouldShowCredManReentryAction(
              focused_field_type,
              delegate->HasPasskeys() == WebAuthnCredManDelegate::kHasPasskeys),
          autofill::AccessoryAction::CREDMAN_CONDITIONAL_UI_REENTRY);
    }
  }
}

base::WeakPtr<PasswordAccessoryController>
PasswordAccessoryControllerImpl::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

PasswordAccessoryControllerImpl::LastFocusInfo::LastFocusInfo(
    url::Origin focused_origin,
    FocusedFieldType focused_field,
    bool generation_allowed_in_frame,
    bool field_eligible_for_manual_generation)
    : origin(focused_origin),
      focused_field_type(focused_field),
      is_generation_allowed_in_frame(generation_allowed_in_frame),
      is_field_eligible_for_manual_generation(
          field_eligible_for_manual_generation) {}

PasswordAccessoryControllerImpl::PasswordAccessoryControllerImpl(
    content::WebContents* web_contents,
    CredentialCache* credential_cache,
    base::WeakPtr<ManualFillingController> manual_filling_controller,
    password_manager::PasswordManagerClient* password_client,
    PasswordDriverSupplierForFocusedFrame driver_supplier,
    std::unique_ptr<AcknowledgeGroupedCredentialSheetController>
        grouped_credential_sheet_controller,
    std::unique_ptr<PasswordManagerErrorMessageHelperBridge>
        password_manager_error_message_helper_bridge)
    : content::WebContentsObserver(web_contents),
      content::WebContentsUserData<PasswordAccessoryControllerImpl>(
          *web_contents),
      credential_cache_(credential_cache),
      manual_filling_controller_(std::move(manual_filling_controller)),
      password_client_(password_client),
      driver_supplier_(std::move(driver_supplier)),
      password_manager_error_message_helper_bridge_(
          std::move(password_manager_error_message_helper_bridge)),
      grouped_credential_sheet_controller_(
          std::move(grouped_credential_sheet_controller)) {}

std::vector<FooterCommand>
PasswordAccessoryControllerImpl::CreateManagePasswordsFooter() const {
  std::vector<FooterCommand> footer_commands_to_add;
  bool has_passkeys = false;
  if (password_manager::PasswordManagerDriver* driver =
          driver_supplier_.Run((&GetWebContents()))) {
    if (webauthn::WebAuthnCredManDelegate::CredManMode() !=
        webauthn::WebAuthnCredManDelegate::kNotEnabled) {
      if (auto* delegate =
              password_client_->GetWebAuthnCredManDelegateForDriver(driver)) {
        has_passkeys |= delegate->HasPasskeys();
        if (delegate->HasPasskeys()) {
          footer_commands_to_add.emplace_back(
              l10n_util::GetStringUTF16(
                  IDS_PASSWORD_MANAGER_ACCESSORY_SELECT_PASSKEY),
              autofill::AccessoryAction::CREDMAN_CONDITIONAL_UI_REENTRY);
        }
      }
    }
  }

  if (RequiresTrustedVaultRetrieval(credential_cache_->backend_error())) {
    footer_commands_to_add.emplace_back(
        l10n_util::GetStringUTF16(
            IDS_PASSWORD_MANAGER_ACCESSORY_RETRIEVE_TRUSTED_VAULT_KEY),
        autofill::AccessoryAction::RETRIEVE_TRUSTED_VAULT_KEY);
  }

  if (all_passwords_helper_.available_credentials().has_value() &&
      all_passwords_helper_.available_credentials().value() > 0 &&
      AllPasswordsBottomSheetController::CanFillTargetFrame(
          driver_supplier_.Run(&GetWebContents()), *password_client_,
          GetFocusedFrameOrigin(), IsSecureSite())) {
    footer_commands_to_add.emplace_back(
        l10n_util::GetStringUTF16(
            IDS_PASSWORD_MANAGER_ACCESSORY_SELECT_PASSWORD),
        autofill::AccessoryAction::USE_OTHER_PASSWORD);
  }

  if (last_focus_info_->is_field_eligible_for_manual_generation &&
      last_focus_info_->is_generation_allowed_in_frame) {
    std::u16string generate_password_title = l10n_util::GetStringUTF16(
        IDS_PASSWORD_MANAGER_ACCESSORY_GENERATE_PASSWORD_BUTTON_TITLE);
    footer_commands_to_add.emplace_back(
        generate_password_title,
        autofill::AccessoryAction::GENERATE_PASSWORD_MANUAL);
  }

  if (password_manager::PasswordManagerDriver* driver =
          driver_supplier_.Run((&GetWebContents()))) {
    if (password_manager::WebAuthnCredentialsDelegate* credentials_delegate =
            password_client_->GetWebAuthnCredentialsDelegateForDriver(driver)) {
      auto passkeys = credentials_delegate->GetPasskeys();
      has_passkeys |= passkeys.has_value() && !passkeys.value()->empty();
      if (credentials_delegate->IsSecurityKeyOrHybridFlowAvailable()) {
        std::u16string passkey_other_device_title = l10n_util::GetStringUTF16(
            IDS_PASSWORD_MANAGER_ACCESSORY_USE_DEVICE_PASSKEY);
        footer_commands_to_add.emplace_back(
            passkey_other_device_title,
            autofill::AccessoryAction::CROSS_DEVICE_PASSKEY);
      }
    }
  }

  auto manage_passwords_message_id =
      has_passkeys
          ? IDS_PASSWORD_MANAGER_ACCESSORY_ALL_PASSWORDS_AND_PASSKEYS_LINK
          : IDS_PASSWORD_MANAGER_ACCESSORY_ALL_PASSWORDS_LINK;
  std::u16string manage_passwords_title =
      l10n_util::GetStringUTF16(manage_passwords_message_id);
  footer_commands_to_add.emplace_back(
      manage_passwords_title, autofill::AccessoryAction::MANAGE_PASSWORDS);
  return footer_commands_to_add;
}

void PasswordAccessoryControllerImpl::WebContentsDestroyed() {
  // Remove itself to avoid that pointers to other `WebContentsUserData` objects
  // become invalid.
  GetWebContents().RemoveUserData(UserDataKey());
  // Do not add code - `this` is now destroyed.
}

void PasswordAccessoryControllerImpl::ChangeCurrentOriginSavePasswordsStatus(
    bool saving_enabled) {
  if (GetWebContents().GetFocusedFrame() == nullptr || !last_focus_info_) {
    return;
  }
  const url::Origin origin = GetFocusedFrameOrigin();
  if (origin.opaque() || !last_focus_info_->origin.IsSameOriginWith(origin)) {
    return;
  }

  const GURL origin_as_gurl = origin.GetURL();
  password_manager::PasswordFormDigest form_digest(
      password_manager::PasswordForm::Scheme::kHtml,
      password_manager::GetSignonRealm(origin_as_gurl), origin_as_gurl);

  password_manager::PasswordStoreInterface* store;
  if (password_client_->GetPasswordFeatureManager()->IsAccountStorageActive()) {
    store = password_client_->GetAccountPasswordStore();
  } else {
    store = password_client_->GetProfilePasswordStore();
  }

  if (saving_enabled) {
    store->Unblocklist(form_digest);
  } else {
    password_manager::PasswordForm form =
        password_manager_util::MakeNormalizedBlocklistedForm(
            std::move(form_digest));
    form.date_created = base::Time::Now();
    store->AddLogin(password_manager::FromPasswordForm(std::move(form)));
  }
  password_client_->UpdateFormManagers();
}

bool PasswordAccessoryControllerImpl::AppearsInSuggestions(
    const AccessorySheetField& suggestion,
    const url::Origin& origin) const {
  if (origin.opaque()) {
    return false;  // Don't proceed for invalid origins.
  }
  base::span<const UiCredential> best_matches =
      credential_cache_->GetCredentialStore(origin).GetCredentials();
  return GetUiCredentialForSelection(best_matches, suggestion) !=
         best_matches.end();
}

bool PasswordAccessoryControllerImpl::ShouldShowRecoveryToggle(
    const url::Origin& origin) const {
  return password_client_->IsSavingAndFillingEnabled(origin);
}

base::WeakPtr<ManualFillingController>
PasswordAccessoryControllerImpl::GetManualFillingController() {
  if (!manual_filling_controller_) {
    manual_filling_controller_ =
        ManualFillingController::GetOrCreate(&GetWebContents());
  }
  CHECK(manual_filling_controller_, base::NotFatalUntil::M161);
  return manual_filling_controller_;
}

url::Origin PasswordAccessoryControllerImpl::GetFocusedFrameOrigin() const {
  if (GetWebContents().GetFocusedFrame() == nullptr) {
    LOG(DFATAL) << "Tried to get retrieve origin without focused "
                   "frame.";
    return url::Origin();  // Nonce!
  }
  return GetWebContents().GetFocusedFrame()->GetLastCommittedOrigin();
}

void PasswordAccessoryControllerImpl::ShowAllPasswords() {
  // If the controller is initialized that means that the UI is showing.
  if (all_passords_bottom_sheet_controller_ || !last_focus_info_) {
    return;
  }
  // Avoid opening the sheet UI when the tab is hidden or backgrounded.
  if (GetWebContents().GetVisibility() != content::Visibility::VISIBLE) {
    return;
  }
  // `AllPasswordsBottomSheetController` `CHECK`s that the focused frame is live
  // and has a `ContentPasswordManagerDriver`, which is absent in PDF processes.
  // TODO(crbug.com/40815830): Investigate if focused frame really needs
  // to return RenderFrameHosts with non-live RenderFrames.
  content::RenderFrameHost* focused_frame = GetWebContents().GetFocusedFrame();
  if (!focused_frame || !focused_frame->IsRenderFrameLive()) {
    return;
  }
  if (!AllPasswordsBottomSheetController::CanFillTargetFrame(
          driver_supplier_.Run(&GetWebContents()), *password_client_,
          last_focus_info_->origin, IsSecureSite())) {
    return;
  }

  all_passords_bottom_sheet_controller_ =
      std::make_unique<AllPasswordsBottomSheetController>(
          &GetWebContents(), password_client_->GetProfilePasswordStore(),
          password_client_->GetAccountPasswordStore(),
          base::BindOnce(
              &PasswordAccessoryControllerImpl::AllPasswordsSheetDismissed,
              weak_ptr_factory_.GetWeakPtr()),
          last_focus_info_->focused_field_type);

  all_passords_bottom_sheet_controller_->Show();
}

bool PasswordAccessoryControllerImpl::ShouldTriggerBiometricReauth(
    const AccessorySheetField& selection) const {
  if (!selection.is_obfuscated()) {
    return false;
  }

  if (!base::FeatureList::IsEnabled(
          password_manager::features::kDeviceReauthRefactor)) {
    return password_client_->IsReauthBeforeFillingRequiredLegacy(
        authenticator_.get());
  }

  std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker> checker =
      password_client_->GetDeviceAuthAvailabilityChecker();
  return password_client_->IsReauthBeforeFillingRequired(checker.get());
}

void PasswordAccessoryControllerImpl::OnReauthCompleted(
    AccessorySheetField selection,
    const url::Origin& origin_to_fill_on,
    bool auth_succeeded) {
  authenticator_.reset();
  if (!auth_succeeded) {
    return;
  }
  FillSelection(selection, origin_to_fill_on);
}

void PasswordAccessoryControllerImpl::FillSelection(
    const AccessorySheetField& selection,
    const url::Origin& origin_to_fill_on) {
  if (origin_to_fill_on != GetFocusedFrameOrigin()) {
    // If focused frame origin changed during the verification or
    // authentication, don't fill.
    return;
  }
  password_manager::PasswordManagerDriver* driver =
      driver_supplier_.Run(&GetWebContents());
  if (!driver) {
    return;
  }
  driver->FillIntoFocusedField(selection.is_obfuscated(),
                               selection.display_text());
}

void PasswordAccessoryControllerImpl::AllPasswordsSheetDismissed() {
  all_passords_bottom_sheet_controller_.reset();
}

void PasswordAccessoryControllerImpl::RefreshSuggestions() {
  if (!last_focus_info_) {
    return;
  }

  bool sheet_provides_value = last_focus_info_->is_generation_allowed_in_frame;

  ShouldShowAction show_unlock_password(
      (last_focus_info_->focused_field_type ==
           FocusedFieldType::kFillableUsernameField ||
       last_focus_info_->focused_field_type ==
           FocusedFieldType::kFillablePasswordField) &&
      RequiresTrustedVaultRetrieval(credential_cache_->backend_error()));
  sheet_provides_value |= show_unlock_password.value();
  GetManualFillingController()->OnAccessoryActionAvailabilityChanged(
      show_unlock_password,
      autofill::AccessoryAction::RETRIEVE_TRUSTED_VAULT_KEY);

  all_passwords_helper_.ClearUpdateCallback();

  if (!all_passwords_helper_.available_credentials().has_value()) {
    all_passwords_helper_.SetUpdateCallback(base::BindOnce(
        &PasswordAccessoryControllerImpl::RefreshSuggestionsForField,
        base::Unretained(this), last_focus_info_->focused_field_type,
        last_focus_info_->is_field_eligible_for_manual_generation));
  } else {
    sheet_provides_value |=
        all_passwords_helper_.available_credentials().value() > 0;
  }

  if (ShouldShowRecoveryToggle(last_focus_info_->origin)) {
    if (credential_cache_->GetCredentialStore(last_focus_info_->origin)
            .GetBlocklistedStatus() == BlocklistedStatus::kIsBlocklisted) {
      UMA_HISTOGRAM_BOOLEAN(
          "KeyboardAccessory.DisabledSavingAccessoryImpressions", true);
    }
    sheet_provides_value = true;
  }

  // The all passwords sheet could cover this but if it's still loading, use
  // this data as the next closest proxy to minimize delayed updates UI.
  sheet_provides_value |=
      !credential_cache_->GetCredentialStore(last_focus_info_->origin)
           .GetCredentials()
           .empty();

  CHECK(source_observer_);
  // The "Manage Passwords" entry point doesn't justify showing this fallback
  // sheet for non-password fields.
  source_observer_.Run(
      this, IsFillingSourceAvailable(
                autofill::IsFillable(last_focus_info_->focused_field_type) &&
                sheet_provides_value));
}

void PasswordAccessoryControllerImpl::EnsureAcknowledgementBeforeFilling(
    const autofill::AccessorySheetField& selection) {
  url::Origin origin = GetFocusedFrameOrigin();
  if (!AppearsInSuggestions(selection, origin)) {
    DUMP_WILL_BE_NOTREACHED() << "Tried to fill a suggestion into " << origin;
    return;  // Never fill anything, that was not listed in suggestions.
  }
  // Show acknowledgement warning before filling password, which has grouped
  // affiliation (username is filled right away).
  base::span<const UiCredential> matching_creds =
      credential_cache_->GetCredentialStore(origin).GetCredentials();
  base::span<const UiCredential>::iterator cred =
      GetUiCredentialForSelection(matching_creds, selection);

  if (cred != matching_creds.end() && cred->is_backup_credential()) {
    password_manager::metrics_util::LogPasswordDropdownItemSelected(
        password_manager::metrics_util::PasswordDropdownSelectedOption::
            kBackupPassword);
  }

  if (selection.is_obfuscated() && cred != matching_creds.end() &&
      cred->match_type() == GetLoginMatchType::kGrouped) {
    // Use `cred->display_name()` instead of origin here to correctly display
    // credentials saved for android apps.
    grouped_credential_sheet_controller_->ShowAcknowledgeSheet(
        GetDisplayOrigin(origin), cred->display_name(),
        web_contents()->GetTopLevelNativeWindow(),
        base::BindOnce(&PasswordAccessoryControllerImpl::
                           OnAcknowledgementBeforeFillingReceived,
                       weak_ptr_factory_.GetWeakPtr(), selection, origin));
    return;
  }
  ReauthenticateAndFill(selection, origin);
}

void PasswordAccessoryControllerImpl::OnAcknowledgementBeforeFillingReceived(
    const autofill::AccessorySheetField& selection,
    const url::Origin& origin_to_fill_on,
    AcknowledgeGroupedCredentialSheetBridge::DismissReason dismiss_reason) {
  if (dismiss_reason !=
      AcknowledgeGroupedCredentialSheetBridge::DismissReason::kAccept) {
    return;
  }

  ReauthenticateAndFill(selection, origin_to_fill_on);
}

void PasswordAccessoryControllerImpl::ReauthenticateAndFill(
    const autofill::AccessorySheetField& selection,
    const url::Origin& origin_to_fill_on) {
  bool should_reauth = false;
  if (!base::FeatureList::IsEnabled(
          password_manager::features::kDeviceReauthRefactor)) {
    authenticator_ = password_client_->GetDeviceAuthenticator();
    should_reauth = ShouldTriggerBiometricReauth(selection);
  } else {
    should_reauth = ShouldTriggerBiometricReauth(selection);
    if (should_reauth) {
      authenticator_ = password_client_->GetDeviceAuthenticator();
    }
  }

  if (!should_reauth) {
    authenticator_.reset();
    FillSelection(selection, origin_to_fill_on);
    return;
  }

  CHECK(authenticator_);
  authenticator_->AuthenticateWithMessage(
      u"", base::BindOnce(&PasswordAccessoryControllerImpl::OnReauthCompleted,
                          weak_ptr_factory_.GetWeakPtr(), selection,
                          origin_to_fill_on));
}

bool PasswordAccessoryControllerImpl::IsSecureSite() const {
  if (security_level_for_testing_) {
    return security_level_for_testing_ == security_state::SECURE;
  }

  return chrome_security_state::GetCommittedSecurityLevel(&GetWebContents()) ==
         security_state::SECURE;
}

content::WebContents& PasswordAccessoryControllerImpl::GetWebContents() const {
  // While a const_cast is not ideal. The Autofill API uses const in various
  // spots and the content public API doesn't have const accessors. So the const
  // cast is the lesser of two evils.
  return const_cast<content::WebContents&>(
      content::WebContentsUserData<
          PasswordAccessoryControllerImpl>::GetWebContents());
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(PasswordAccessoryControllerImpl);
