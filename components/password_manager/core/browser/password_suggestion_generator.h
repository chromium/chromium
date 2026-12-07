// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_SUGGESTION_GENERATOR_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_SUGGESTION_GENERATOR_H_

#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/types/optional_ref.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/common/password_form_fill_data.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/ui/credential_ui_entry.h"

namespace password_manager {

class PasswordManagerClient;
class PasswordManagerDriver;
class UndoPasswordChangeController;

using OffersGeneration = base::StrongAlias<class OffersGenerationTag, bool>;
using ShowAllPasswords = base::StrongAlias<class ShowAllPasswordsTag, bool>;
using ShowPasswordSuggestions =
    base::StrongAlias<class ShowPasswordSuggestionsTag, bool>;
using ShowWebAuthnCredentials =
    base::StrongAlias<class ShowWebAuthnCredentialsTag, bool>;
using ShowIdentityCredentials =
    base::StrongAlias<class ShowWebIdentityCredentialsTag, bool>;
using IsTriggeredOnPasswordForm =
    base::StrongAlias<class IsTriggeredOnPasswordFormTag, bool>;
using IsCrossDomain = base::StrongAlias<class IsCrossDomainTag, bool>;

extern const char kReauthPromoHistogramName[];
inline constexpr char kTrustedVaultPromoHistogramName[] =
    "PasswordManager.PasswordFilling.TrustedVaultPromo";

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(PasswordFillingReauthPromoShown)
enum class FillingReauthPromoShown {
  kNotShown,
  kShownWithOtherSuggestions,
  kShownAlone,

  kMaxValue = kShownAlone
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/password/enums.xml:PasswordFillingReauthPromoShown)

// Helper class to generate password suggestions. Calls to the generation do not
// modify the state of this class.
class PasswordSuggestionGenerator {
 public:
  PasswordSuggestionGenerator(PasswordManagerDriver* password_manager_driver,
                              PasswordManagerClient* password_client,
                              autofill::AutofillClient* autofill_client);

  // Generates password form suggestions. If `fill_data` is empty, no
  // credential suggestions will be generated. `page_favicon` represents the
  // favicon for the credentials offered on the current page. `username_filter`
  // specifies the value typed into the username form field. This value is empty
  // if the suggestions are triggered on a password field. `offers_generation`
  // specifies whether password generation suggestion should be added.
  // `show_password_suggestions` specifies whether suggestions should be
  // specified from the `fill_data`. `show_webauthn_credentials` specifies
  // whether web auth credential suggestion should be added.
  // `show_identity_credentials` specifies whether federated identity credential
  // suggestion should be added.
  std::vector<autofill::Suggestion> GetSuggestionsForDomain(
      const UndoPasswordChangeController& undo_password_change_controller,
      base::optional_ref<const autofill::PasswordFormFillData> fill_data,
      const gfx::Image& page_favicon,
      const std::u16string& username_filter,
      OffersGeneration offers_generation,
      ShowPasswordSuggestions show_password_suggestions,
      ShowWebAuthnCredentials show_webauthn_credentials,
      ShowIdentityCredentials show_identity_credentials) const;

  // Creates the suggestions used in the proactive recovery popup of the
  // password recovery flow. This is always just 1 backup password suggestion, a
  // separator and a free form footer explaining the popup.
  std::vector<autofill::Suggestion> GetProactiveRecoverySuggestions(
      const autofill::Suggestion::PasswordSuggestionDetails& payload);

  // Generates suggestions shown when user triggers password Autofill from the
  // Chrome context menu. Every suggestion will have several sub suggestions to
  // fill username, password and open credential details dialog. If both
  // `suggested_credentials` and `all_credentials` are non-emtpy, the list of
  // suggestions will have the following structure:
  //
  // Suggested
  //   Suggested password 1
  //   ...
  // All passwords
  //   Password 1
  //   ...
  // ----- separator ------
  // Manage passwords...
  //
  // If either `suggested_credentials` or `all_credentials` is empty, the
  // section titles won't be generated. If both `suggested_credentials` and
  // `all_credentials` are empty, no suggestions will be generated.
  // `suggested_credentials` contains the following types of passwords: exact,
  // strongly affiliated, PSL and weakly affiliated matches. `all_credentials`
  // contains all user passwords as displayed in settings.
  std::vector<autofill::Suggestion> GetManualFallbackSuggestions(
      base::span<const PasswordForm> suggested_credentials,
      base::span<const CredentialUIEntry> all_credentials,
      IsTriggeredOnPasswordForm on_password_form) const;

  // Returns a `kWebauthnSignInWithAnotherDevice` suggestion if it should be
  // shown for the current context.
  std::optional<autofill::Suggestion>
  GetWebauthnSignInWithAnotherDeviceSuggestion() const;
  // Returns a `kWebauthnPasskeyQrCode` suggestion if it should be shown on the
  // official Chrome Sign-in page guarded by a feature flag.
  std::optional<autofill::Suggestion> GetWebauthnInlineQrCodeSuggestion() const;
  // Returns a `kPendingStateTrustedVaultError` suggestion if trusted vault
  // error resolution is needed.
  std::optional<autofill::Suggestion> GetTrustedVaultUnlockSuggestion() const;

 private:
  bool IsLastCommittedUrlCryptographic() const;
  bool ShouldShowTrustedVaultUnlock() const;

  // If there are any fillable suggestions already in the list, append a "Manage
  // passwords" entry (and a preceding separator) to `suggestions`. If Passkeys
  // may assist with the focused field, adds the entry point to the hybrid
  // passkey flow.
  void AppendOptionalFooterSection(
      std::vector<autofill::Suggestion>* suggestions) const;

  const raw_ptr<PasswordManagerDriver> password_manager_driver_;
  const raw_ptr<PasswordManagerClient> password_client_;
  const raw_ptr<autofill::AutofillClient> autofill_client_;
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_PASSWORD_SUGGESTION_GENERATOR_H_
