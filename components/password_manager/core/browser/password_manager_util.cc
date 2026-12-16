// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/password_manager_util.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/affiliations/core/browser/affiliation_utils.h"
#include "components/affiliations/core/browser/match_type.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/logging/log_manager.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/device_reauth/device_auth_availability_checker.h"
#include "components/google/core/common/google_util.h"
#include "components/password_manager/core/browser/browser_save_password_progress_logger.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/password_bubble_experiment.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_form_digest.h"
#include "components/password_manager/core/browser/password_form_manager_for_ui.h"
#include "components/password_manager/core/browser/password_generation_frame_helper.h"
#include "components/password_manager/core/browser/password_manager.h"
#include "components/password_manager/core/browser/password_manager_client.h"
#include "components/password_manager/core/browser/password_manager_driver.h"
#include "components/password_manager/core/browser/password_manager_metrics_util.h"
#include "components/password_manager/core/browser/password_save_manager_impl.h"
#include "components/password_manager/core/browser/password_store/actionable_error.h"
#include "components/password_manager/core/browser/password_store/password_form_converters.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store/password_store_util.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/password_sync_util.h"
#include "components/password_manager/core/common/password_manager_constants.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/service/sync_service.h"
#include "crypto/process_bound_string.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"
#include "url/url_util.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/strings/string_number_conversions.h"
#endif

using autofill::password_generation::PasswordGenerationType;
using password_manager::PasswordForm;
using password_manager::StoredCredential;
using password_manager::constants::kSpecialSymbols;

namespace password_manager_util {
namespace {

using enum password_manager::PasswordForm::Store;

std::tuple<int, base::Time, int> GetPriorityProperties(
    const StoredCredential& form) {
  return std::make_tuple(-static_cast<int>(GetMatchType(form)),
                         form.date_last_used, static_cast<int>(form.in_store));
}

bool IsBetterMatchStored(const StoredCredential& lhs,
                         const StoredCredential& rhs) {
  return GetPriorityProperties(lhs) > GetPriorityProperties(rhs);
}

// Returns whether we should attempt to match |submitted_form| against stored
// credentials by password value.
//
// This returns true if the username is empty, which typically happens when:
// 1. The browser failed to detect the username field on the page.
// 2. It is a password-only submission (e.g., a re-auth or step-up flow).
//
// Forms submitted via the Credential Management API (kApi) are explicitly
// excluded. In the context of the API, an empty username is an intentional,
// explicit signal from the site, not a parsing failure, so we should not
// try to second-guess it.
bool IsEligibleForEmptyUsernameMatching(const PasswordForm& submitted_form) {
  return submitted_form.username_value.empty() &&
         submitted_form.type != PasswordForm::Type::kApi;
}

bool IsFillingEnabledForDriver(
    const password_manager::PasswordManagerClient& client,
    const password_manager::PasswordManagerDriver& driver) {
  const url::Origin& frame_origin = driver.GetLastCommittedOrigin();
  const GURL& frame_url = driver.GetLastCommittedURL();
  // TODO(crbug.com/523735038): Remove the `url` fallback once
  // `kPasswordBlockOpaqueOrigins` is cleaned up.
  // Match `GetURLFromRenderFrameHost()`: `about:blank` / `about:srcdoc`
  // documents inherit their origin, while `CanShowBubbleOnURL()` rejects
  // `about:` URLs when `kPasswordBlockOpaqueOrigins` is disabled.
  if (frame_url.SchemeIs(url::kAboutScheme)) {
    return client.IsFillingEnabled(frame_origin, frame_origin.GetURL());
  }
  return client.IsFillingEnabled(frame_origin, frame_url);
}
}  // namespace

// Update |credential| to reflect usage.
void UpdateMetadataForUsage(PasswordForm* credential) {
  if (credential->scheme == PasswordForm::Scheme::kHtml) {
    ++credential->times_used_in_html_form;
  }

  // Remove alternate usernames. At this point we assume that we have found
  // the right username.
  credential->all_alternative_usernames.clear();
}

bool IsLoggingActive(password_manager::PasswordManagerClient* client) {
  autofill::LogManager* log_manager = client->GetCurrentLogManager();
  return log_manager && log_manager->IsLoggingActive();
}

std::unique_ptr<password_manager::BrowserSavePasswordProgressLogger>
GetLoggerIfAvailable(password_manager::PasswordManagerClient* client) {
  if (!IsLoggingActive(client)) {
    return nullptr;
  }
  return std::make_unique<password_manager::BrowserSavePasswordProgressLogger>(
      client->GetCurrentLogManager());
}

bool ManualPasswordGenerationEnabled(
    password_manager::PasswordManagerDriver* driver) {
  password_manager::PasswordGenerationFrameHelper* password_generation_manager =
      driver ? driver->GetPasswordGenerationHelper() : nullptr;
  if (!password_generation_manager ||
      !password_generation_manager->IsGenerationEnabled(false /*logging*/)) {
    return false;
  }

  LogPasswordGenerationEvent(
      autofill::password_generation::PASSWORD_GENERATION_CONTEXT_MENU_SHOWN);
  return true;
}

void UserTriggeredManualGenerationFromContextMenu(
    password_manager::PasswordManagerClient* password_manager_client,
    autofill::AutofillClient* autofill_client) {
  if (autofill_client) {
    autofill_client->HideSuggestions(
        autofill::SuggestionHidingReason::
            kOverlappingWithPasswordGenerationPopup,
        /*product=*/std::nullopt);
    autofill_client->HideAutofillFieldIph();
  }
  password_manager_client->GeneratePassword(PasswordGenerationType::kManual);
  LogPasswordGenerationEvent(
      autofill::password_generation::PASSWORD_GENERATION_CONTEXT_MENU_PRESSED);
}

bool IsAbleToSavePasswords(password_manager::PasswordManagerClient* client) {
#if BUILDFLAG(IS_ANDROID)
  if (password_manager::sync_util::HasChosenToSyncPasswords(
          client->GetSyncService())) {
    const password_manager::PasswordStoreInterface* account_store =
        client->GetAccountPasswordStore();
    return account_store && IsAbleToSavePasswords(account_store->GetError());
  }
#endif
  // TODO(b/324054761): Check AccountPasswordStore store when needed.
  const password_manager::PasswordStoreInterface* profile_store =
      client->GetProfilePasswordStore();
  return profile_store && IsAbleToSavePasswords(profile_store->GetError());
}

namespace {

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
std::optional<password_manager::ActionableError>
GetRecoverableErrorBlockingPasswordSavingOnMobile(
    const password_manager::PasswordManagerClient* client) {
  const password_manager::PasswordStoreInterface* account_store =
      client->GetAccountPasswordStore();
  if (!account_store ||
      account_store->GetError() !=
          password_manager::ActionableError::kTrustedVaultKeyNeeded ||
      !base::FeatureList::IsEnabled(
          password_manager::features::kPasswordSaveInContextErrorResolution)) {
    return std::nullopt;
  }

#if BUILDFLAG(IS_ANDROID)
  int gms_version = 0;
  if (!base::StringToInt(base::android::device_info::gms_version_code(),
                         &gms_version) ||
      gms_version <
          password_manager::features::
              kPasswordSaveInContextErrorResolutionMinGmsVersion.Get()) {
    return std::nullopt;
  }
  return password_manager::ActionableError::kTrustedVaultKeyNeeded;
#elif BUILDFLAG(IS_IOS)
  return password_manager::ActionableError::kTrustedVaultKeyNeeded;
#else
  NOTREACHED();
#endif
}
#else   // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
std::optional<password_manager::ActionableError>
GetRecoverableErrorBlockingPasswordSavingOnDesktop(
    const password_manager::PasswordManagerClient* client,
    const password_manager::PasswordFormManagerForUI* form_manager) {
  if (!form_manager) {
    return std::nullopt;
  }
  bool has_recoverable_passphrase_error = false;
  bool has_recoverable_trusted_vault_error = false;
  bool has_other_blocking_errors = false;
  // It might be that the credential is updated in both stores. In this case
  // `store_for_saving` will be the enum value with both bits set (the account
  // and the profile store bits).
  password_manager::PasswordForm::Store store_for_saving =
      form_manager->GetPasswordStoreForSaving(
          form_manager->GetPendingCredentials());
  for (password_manager::PasswordForm::Store store_type :
       {password_manager::PasswordForm::Store::kProfileStore,
        password_manager::PasswordForm::Store::kAccountStore}) {
    if ((store_for_saving & store_type) != store_type) {
      continue;
    }
    const password_manager::PasswordStoreInterface* store =
        (store_type == password_manager::PasswordForm::Store::kAccountStore)
            ? client->GetAccountPasswordStore()
            : client->GetProfilePasswordStore();
    if (!store) {
      continue;
    }
    password_manager::ActionableError error = store->GetError();
    if (error == password_manager::ActionableError::kNeedsPassphrase &&
        base::FeatureList::IsEnabled(
            password_manager::features::
                kPasswordSaveInContextPassphraseErrorResolution)) {
      has_recoverable_passphrase_error = true;
    } else if (error ==
                   password_manager::ActionableError::kTrustedVaultKeyNeeded &&
               base::FeatureList::IsEnabled(
                   password_manager::features::
                       kPasswordSaveInContextErrorResolution)) {
      has_recoverable_trusted_vault_error = true;
    } else if (!IsAbleToSavePasswords(error)) {
      has_other_blocking_errors = true;
    }
  }
  if (has_other_blocking_errors) {
    return std::nullopt;
  }
  // In practice, `has_recoverable_passphrase_error` and
  // `has_recoverable_trusted_vault_error` cannot both be true: on desktop, both
  // `kProfileStore` and `kAccountStore` use `PasswordStoreBuiltInBackend`,
  // observe the same `SyncService`, and map
  // `SyncService::GetUserActionableError()` (which returns a single error, and
  // Sync's Nigori encryption has a single mutually exclusive `PassphraseType`).
  DCHECK(!(has_recoverable_passphrase_error &&
           has_recoverable_trusted_vault_error));
  if (has_recoverable_passphrase_error) {
    return password_manager::ActionableError::kNeedsPassphrase;
  }
  if (has_recoverable_trusted_vault_error) {
    return password_manager::ActionableError::kTrustedVaultKeyNeeded;
  }
  return std::nullopt;
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

}  // namespace

bool IsLocalPasswordUpdate(
    const password_manager::PasswordFormManagerForUI* form_manager) {
  if (!form_manager) {
    return false;
  }
  if (form_manager->IsPasswordUpdate()) {
    return !form_manager->IsUpdateAffectingPasswordsStoredInTheGoogleAccount();
  }
  const base::span<const StoredCredential> best_matches =
      form_manager->GetBestMatches();
  if (best_matches.empty()) {
    return false;
  }
  const PasswordForm& pending_credentials =
      form_manager->GetPendingCredentials();
  if (pending_credentials.type == PasswordForm::Type::kGenerated) {
    return false;
  }
  if (GetMatchForUpdating(pending_credentials,
                          password_manager::AccountStoreMatches(best_matches),
                          /*username_updated_in_bubble=*/true)) {
    return false;
  }
  const StoredCredential* profile_match = GetMatchForUpdating(
      pending_credentials, password_manager::ProfileStoreMatches(best_matches),
      /*username_updated_in_bubble=*/true);
  return profile_match != nullptr &&
         profile_match->password_value == pending_credentials.password_value;
}

std::optional<password_manager::ActionableError>
GetRecoverableErrorBlockingPasswordSaving(
    const password_manager::PasswordManagerClient* client,
    const password_manager::PasswordFormManagerForUI* form_manager) {
  // If the user disabled password syncing the passwords will be saved locally,
  // and saving should not be blocked by password store errors in this case.
  if (!password_manager::sync_util::HasChosenToSyncPasswords(
          client->GetSyncService())) {
    return std::nullopt;
  }

  // The updates of the locally stored passwords should not be blocked by
  // password store errors.
  if (IsLocalPasswordUpdate(form_manager)) {
    return std::nullopt;
  }

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  return GetRecoverableErrorBlockingPasswordSavingOnMobile(client);
#else
  return GetRecoverableErrorBlockingPasswordSavingOnDesktop(client,
                                                            form_manager);
#endif
}

bool IsSavingBlockedByTrustedVaultError(
    const password_manager::PasswordManagerClient* client,
    const password_manager::PasswordFormManagerForUI* form_manager) {
  return GetRecoverableErrorBlockingPasswordSaving(client, form_manager) ==
         password_manager::ActionableError::kTrustedVaultKeyNeeded;
}

bool IsSavingBlockedByRecoverableError(
    const password_manager::PasswordManagerClient* client,
    const password_manager::PasswordFormManagerForUI* form_manager) {
#if BUILDFLAG(IS_IOS)
  if (!password_manager::sync_util::HasChosenToSyncPasswords(
          client->GetSyncService())) {
    return false;
  }
  // The updates of the locally stored passwords should not be blocked by
  // recoverable errors.
  if (IsLocalPasswordUpdate(form_manager)) {
    return false;
  }
  const password_manager::PasswordStoreInterface* account_store =
      client->GetAccountPasswordStore();
  if (!account_store) {
    return false;
  }
  password_manager::ActionableError error = account_store->GetError();
  return (error == password_manager::ActionableError::kTrustedVaultKeyNeeded ||
          error == password_manager::ActionableError::kSignInNeeded ||
          error == password_manager::ActionableError::kNeedsPassphrase) &&
         base::FeatureList::IsEnabled(
             password_manager::features::kPasswordSaveInContextErrorResolution);
#else  // !BUILDFLAG(IS_IOS)
  return false;
#endif
}

bool ShouldShowTrustedVaultErrorInAutofill(
    const password_manager::PasswordManagerClient* client,
    const password_manager::PasswordManagerDriver* driver) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  if (!base::FeatureList::IsEnabled(
          password_manager::features::
              kPasswordSignInInContextErrorResolution)) {
    return false;
  }

  if (!client || client->IsOffTheRecord()) {
    return false;
  }

  if (!password_manager::sync_util::HasChosenToSyncPasswords(
          client->GetSyncService())) {
    return false;
  }

  auto is_eligible_url = [](const GURL& url) {
    return url.is_valid() && url.SchemeIsHTTPOrHTTPS() &&
           !google_util::IsGoogleDomainUrl(
               url, google_util::ALLOW_SUBDOMAIN,
               google_util::ALLOW_NON_STANDARD_PORTS);
  };
  if (!is_eligible_url(client->GetLastCommittedURL())) {
    return false;
  }
  if (driver && !is_eligible_url(driver->GetLastCommittedOrigin().GetURL())) {
    return false;
  }

  const password_manager::PasswordStoreInterface* account_store =
      client->GetAccountPasswordStore();
  if (account_store &&
      account_store->GetError() ==
          password_manager::ActionableError::kTrustedVaultKeyNeeded) {
    return true;
  }
  const password_manager::PasswordStoreInterface* profile_store =
      client->GetProfilePasswordStore();
  if (profile_store &&
      profile_store->GetError() ==
          password_manager::ActionableError::kTrustedVaultKeyNeeded) {
    return true;
  }
  const syncer::SyncService* sync_service = client->GetSyncService();
  if (sync_service) {
    const syncer::SyncService::UserActionableError sync_error =
        sync_service->GetUserActionableError();
    if (sync_error == syncer::SyncService::UserActionableError::
                          kNeedsTrustedVaultKeyForPasswords ||
        sync_error == syncer::SyncService::UserActionableError::
                          kNeedsTrustedVaultKeyForEverything) {
      return true;
    }
  }
#endif
  return false;
}

std::string_view GetSignonRealmWithProtocolExcluded(const PasswordForm& form) {
  std::string_view signon_realm = form.signon_realm;

  // Find the web origin (with protocol excluded) in the signon_realm.
  const size_t after_protocol = signon_realm.find(form.url.host());

  // Keep the string starting with position |after_protocol|.
  return signon_realm.substr(std::min(after_protocol, signon_realm.size()));
}

GetLoginMatchType GetMatchType(const password_manager::PasswordForm& form) {
  CHECK(form.match_type.has_value());
  if (form.match_type.value() == affiliations::MatchType::kExact) {
    return GetLoginMatchType::kExact;
  }

  if (static_cast<int>(form.match_type.value() &
                       affiliations::MatchType::kAffiliated)) {
    return GetLoginMatchType::kAffiliated;
  }

  if (static_cast<int>(form.match_type.value() &
                       affiliations::MatchType::kPSL)) {
    return GetLoginMatchType::kPSL;
  }

  if (static_cast<int>(form.match_type.value() &
                       affiliations::MatchType::kGrouped)) {
    return GetLoginMatchType::kGrouped;
  }

  NOTREACHED();
}

GetLoginMatchType GetMatchType(const password_manager::StoredCredential& form) {
  CHECK(form.match_type.has_value());
  if (form.match_type.value() == affiliations::MatchType::kExact) {
    return GetLoginMatchType::kExact;
  }

  if (static_cast<int>(form.match_type.value() &
                       affiliations::MatchType::kAffiliated)) {
    return GetLoginMatchType::kAffiliated;
  }

  if (static_cast<int>(form.match_type.value() &
                       affiliations::MatchType::kPSL)) {
    return GetLoginMatchType::kPSL;
  }

  if (static_cast<int>(form.match_type.value() &
                       affiliations::MatchType::kGrouped)) {
    return GetLoginMatchType::kGrouped;
  }

  NOTREACHED();
}

bool IsCredentialWeakMatch(const password_manager::PasswordForm& form) {
  GetLoginMatchType match_type = GetMatchType(form);
  return match_type == GetLoginMatchType::kPSL ||
         match_type == GetLoginMatchType::kGrouped;
}

bool IsCredentialWeakMatch(const password_manager::StoredCredential& form) {
  GetLoginMatchType match_type = GetMatchType(form);
  return match_type == GetLoginMatchType::kPSL ||
         match_type == GetLoginMatchType::kGrouped;
}

std::vector<StoredCredential> FindBestMatches(
    base::span<StoredCredential> matches) {
  CHECK(std::ranges::none_of(matches, &StoredCredential::blocked_by_user));

  std::ranges::sort(matches, IsBetterMatchStored, {});

  std::vector<StoredCredential> best_matches;

  // Map from usernames to the best matching password forms.
  std::map<std::u16string, std::vector<StoredCredential>> matches_per_username;
  for (auto& match : matches) {
    auto it = matches_per_username.find(match.username_value);
    // The first match for |username_value| in the sorted array is best
    // match.
    if (it == matches_per_username.end()) {
      matches_per_username[match.username_value].push_back(
          CloneStoredCredential(match));
      best_matches.push_back(CloneStoredCredential(match));
    } else {
      // Insert another credential only if the store is different as well as the
      // password value.
      if (std::ranges::contains(
              it->second, match.in_store,
              [](const auto& form) { return form.in_store; })) {
        continue;
      };
      // If 2 credential have the same password and the same username, update
      // the in_store value in the best matches.
      auto duplicate_match_it = std::ranges::find_if(
          best_matches, [&match](const StoredCredential& form) {
            return match.username_value == form.username_value &&
                   match.password_value == form.password_value;
          });
      if (duplicate_match_it != best_matches.end()) {
        duplicate_match_it->in_store =
            duplicate_match_it->in_store | match.in_store;
        continue;
      }
      best_matches.push_back(CloneStoredCredential(match));
      it->second.push_back(CloneStoredCredential(match));
    }
  }
  return best_matches;
}

const PasswordForm* FindFormByUsername(base::span<const PasswordForm> forms,
                                       const std::u16string& username_value) {
  for (const PasswordForm& form : forms) {
    if (form.username_value == username_value) {
      return &form;
    }
  }
  return nullptr;
}

const PasswordForm* FindFormByUsername(
    const std::vector<raw_ptr<const PasswordForm>>& forms,
    const std::u16string& username_value) {
  for (const PasswordForm* form : forms) {
    if (form->username_value == username_value) {
      return form;
    }
  }
  return nullptr;
}

const StoredCredential* FindCredentialByUsername(
    base::span<const StoredCredential> forms,
    const std::u16string& username_value) {
  for (const StoredCredential& form : forms) {
    if (form.username_value == username_value) {
      return &form;
    }
  }
  return nullptr;
}

const StoredCredential* FindCredentialByUsername(
    const std::vector<raw_ptr<const StoredCredential>>& forms,
    const std::u16string& username_value) {
  for (const StoredCredential* form : forms) {
    if (form->username_value == username_value) {
      return form;
    }
  }
  return nullptr;
}

const password_manager::StoredCredential* FindChangedPasswordLoginWithBackup(
    const password_manager::PasswordFormManagerForUI& submitted_manager) {
  const password_manager::StoredCredential* match = FindCredentialByUsername(
      submitted_manager.GetBestMatches(),
      submitted_manager.GetPendingCredentials().username_value);
  return match &&
                 match->type ==
                     password_manager::PasswordForm::Type::kChangeSubmission &&
                 match->GetPasswordBackup().has_value()
             ? match
             : nullptr;
}

const StoredCredential* GetMatchForUpdating(
    const PasswordForm& submitted_form,
    const std::vector<raw_ptr<const StoredCredential>>& credentials,
    bool username_updated_in_bubble) {
  // This is the case for the credential management API. It should not depend on
  // form managers. Once that's the case, this should be turned into a DCHECK.
  // TODO(crbug.com/40620575): turn it into a DCHECK.
  if (submitted_form.IsFederatedCredential()) {
    return nullptr;
  }

  crypto::SecureU16String submitted_form_password_value =
      submitted_form.password_value.secure_value();

  if (IsEligibleForEmptyUsernameMatching(submitted_form)) {
    // Prioritize matching by password value.
    const StoredCredential* best_match = nullptr;
    for (const StoredCredential* stored_match : credentials) {
      if (stored_match->password_value == submitted_form_password_value &&
          (!best_match || IsBetterMatchStored(*stored_match, *best_match))) {
        best_match = stored_match;
      }
    }
    if (best_match) {
      return best_match;
    }
  }

  // Match credential by username.
  const StoredCredential* username_match =
      FindCredentialByUsername(credentials, submitted_form.username_value);
  if (username_match) {
    const bool password_change_should_update_match =
        submitted_form.type == PasswordForm::Type::kChangeSubmission &&
        // Password change should update all matches that are PSL or stronger.
        username_match->match_type < affiliations::MatchType::kGrouped;
    if (!IsCredentialWeakMatch(*username_match) ||
        password_change_should_update_match) {
      return username_match;
    }
    const auto& password_to_save = submitted_form.new_password_value.empty()
                                       ? submitted_form.password_value
                                       : submitted_form.new_password_value;
    // Normally, the copy of the PSL matched credentials, adapted for the
    // current domain, is saved automatically without asking the user, because
    // the copy likely represents the same account, i.e., the one for which
    // the user already agreed to store a password.
    //
    // However, if the user changes the suggested password, it might indicate
    // that the autofilled credentials and |submitted_password_form|
    // actually correspond to two different accounts (see
    // http://crbug.com/385619).
    return password_to_save == username_match->password_value ? username_match
                                                              : nullptr;
  }

  // Ultimate fallback: The submitted form had no username but a password.
  // Assume that it corresponds to an existing credential.
  if (IsEligibleForEmptyUsernameMatching(submitted_form) &&
      !username_updated_in_bubble && !credentials.empty()) {
    return credentials.front();
  }
  return nullptr;
}

PasswordForm MakeNormalizedBlocklistedForm(
    password_manager::PasswordFormDigest digest) {
  PasswordForm result;
  result.blocked_by_user = true;
  result.scheme = std::move(digest.scheme);
  result.signon_realm = std::move(digest.signon_realm);
  // In case |digest| corresponds to an Android credential copy the origin as
  // is, otherwise clear out the path by calling GetOrigin().
  if (affiliations::FacetURI::FromPotentiallyInvalidSpec(digest.url.spec())
          .IsValidAndroidFacetURI()) {
    result.url = std::move(digest.url);
  } else {
    // GetOrigin() will return an empty GURL if the origin is not valid or
    // standard. DCHECK that this will not happen.
    DCHECK(digest.url.is_valid());
    DCHECK(digest.url.IsStandard());
    result.url = digest.url.DeprecatedGetOriginAsURL();
  }
  return result;
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
// TODO(crbug.com/367336383): Make the this block Ash only for
// ChromeOS.
bool ShouldBiometricAuthenticationForFillingToggleBeVisible(
    const PrefService* local_state) {
  return local_state->GetBoolean(
      password_manager::prefs::kHadBiometricsAvailable);
}

bool ShouldShowBiometricAuthenticationBeforeFillingPromo(
    password_manager::PasswordManagerClient* client) {
  if (!client) {
    return false;
  }
  if (!base::FeatureList::IsEnabled(
          password_manager::features::kDeviceReauthRefactor)) {
    std::unique_ptr<device_reauth::DeviceAuthenticator> device_authenticator =
        client->GetDeviceAuthenticator();
    if (!device_authenticator) {
      return false;
    }
    if (!device_authenticator->CanAuthenticateWithBiometrics()) {
      return false;
    }
    return !client->GetPrefs()->GetBoolean(
        password_manager::prefs::kBiometricAuthenticationBeforeFilling);
  }

  std::unique_ptr<device_reauth::DeviceAuthAvailabilityChecker> checker =
      client->GetDeviceAuthAvailabilityChecker();
  if (!checker) {
    return false;
  }

  if (!checker->CanAuthenticateWithBiometrics()) {
    return false;
  }
  return !client->GetPrefs()->GetBoolean(
      password_manager::prefs::kBiometricAuthenticationBeforeFilling);
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)

GURL StripAuthAndParams(const GURL& gurl) {
  GURL::Replacements rep;
  rep.ClearUsername();
  rep.ClearPassword();
  rep.ClearQuery();
  rep.ClearRef();
  return gurl.ReplaceComponents(rep);
}

GURL ConstructGURLWithScheme(const std::string& url) {
  GURL gurl = GURL(url);
  if (!gurl.has_scheme()) {
    GURL https_url(
        base::StrCat({url::kHttpsScheme, url::kStandardSchemeSeparator, url}));
    if (url::HostIsIPAddress(https_url.GetHost())) {
      GURL::Replacements replacements;
      replacements.SetSchemeStr(url::kHttpScheme);
      return https_url.ReplaceComponents(replacements);
    }
    return https_url;
  }
  return gurl;
}

std::string GetSignonRealm(const GURL& url) {
  GURL::Replacements rep;
  rep.ClearUsername();
  rep.ClearPassword();
  rep.ClearQuery();
  rep.ClearRef();
  rep.SetPathStr("");
  return url.ReplaceComponents(rep).spec();
}

#if BUILDFLAG(IS_IOS)
bool IsCredentialProviderEnabledOnStartup(const PrefService* local_state) {
  return local_state->GetBoolean(
      password_manager::prefs::kCredentialProviderEnabledOnStartup);
}

void SetCredentialProviderEnabledOnStartup(PrefService* local_state,
                                           bool enabled) {
  local_state->SetBoolean(
      password_manager::prefs::kCredentialProviderEnabledOnStartup, enabled);
}
#endif

bool IsNumeric(char16_t c) {
  return '0' <= c && c <= '9';
}

bool IsLetter(char16_t c) {
  return IsLowercaseLetter(c) || IsUppercaseLetter(c);
}

bool IsLowercaseLetter(char16_t c) {
  return 'a' <= c && c <= 'z';
}

bool IsUppercaseLetter(char16_t c) {
  return 'A' <= c && c <= 'Z';
}

bool IsSpecialSymbol(char16_t c) {
  // The static assert is intended to ensure that the underlying type of
  // `kSpecialSymbols` does not become a char. If that happened, the call to
  // `std::ranges::contains` would lead to (silent) overflow.
  static_assert(sizeof(decltype(kSpecialSymbols)::value_type) == sizeof(c));
  return kSpecialSymbols.contains(c);
}

bool IsSingleUsernameType(autofill::FieldType type) {
  return type == autofill::SINGLE_USERNAME ||
         type == autofill::SINGLE_USERNAME_FORGOT_PASSWORD ||
         type == autofill::SINGLE_USERNAME_WITH_INTERMEDIATE_VALUES;
}

std::u16string GetHumanReadableRealm(const std::string& signon_realm) {
  // For Android application realms, remove the hash component. Otherwise, make
  // no changes.
  affiliations::FacetURI maybe_facet_uri(
      affiliations::FacetURI::FromPotentiallyInvalidSpec(signon_realm));
  if (maybe_facet_uri.IsValidAndroidFacetURI()) {
    return base::UTF8ToUTF16("android://" +
                             maybe_facet_uri.android_package_name() + "/");
  }
  GURL realm(signon_realm);
  if (realm.is_valid() && realm.has_host()) {
    return base::UTF8ToUTF16(realm.GetHost());
  }
  return base::UTF8ToUTF16(signon_realm);
}

FrameFillingStatus CheckFillingEnabledForFrame(
    const password_manager::PasswordManagerClient& client,
    const password_manager::PasswordManagerDriver& driver) {
  if (!IsFillingEnabledForDriver(client, driver)) {
    return FrameFillingStatus::kTargetFrameDisabled;
  }
  const url::Origin main_frame_origin = client.GetLastCommittedOrigin();
  if (!driver.GetLastCommittedOrigin().IsSameOriginWith(main_frame_origin) &&
      !client.IsFillingEnabled(main_frame_origin)) {
    return FrameFillingStatus::kMainFrameDisabled;
  }
  return FrameFillingStatus::kAllowed;
}

bool IsFillingEnabledForFrame(
    const password_manager::PasswordManagerClient& client,
    const password_manager::PasswordManagerDriver& driver) {
  return CheckFillingEnabledForFrame(client, driver) ==
         FrameFillingStatus::kAllowed;
}

}  // namespace password_manager_util
