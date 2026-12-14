// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_IDENTITY_MANAGER_IDENTITY_UTILS_H_
#define COMPONENTS_SIGNIN_PUBLIC_IDENTITY_MANAGER_IDENTITY_UTILS_H_

#include <string_view>

#include "base/containers/flat_set.h"
#include "build/build_config.h"

class GaiaId;
class PrefService;

namespace signin {

class AccountsInCookieJarInfo;
class IdentityManager;

// High-level sign-in state of the primary account in `IdentityManager`.
// Explicit integer values are serialized to WebUI (`sync_browser_proxy.ts`)
// and must not be renumbered.
enum class SignedInState {
  kSignedOut = 0,
  kSignedIn = 1,
  kSyncing = 2,
  kSignInPending = 3,
  kWebOnlySignedIn = 4,
  kSyncPaused = 5,
};

// Returns the current `SignedInState` for `identity_manager` (or
// `SignedInState::kSignedOut` if `identity_manager` is null).
SignedInState GetSignedInState(const IdentityManager* identity_manager);

// Returns a human-readable string representation of `state`.
std::string SignedInStateToString(SignedInState state);

// Returns true if the username matches the pattern.
// The pattern is a RE2 pattern. If the pattern is empty, all usernames are
// allowed. If the pattern is invalid, no usernames are allowed.
bool IsUsernameAllowedByPattern(std::string_view username,
                                std::string_view pattern);

// Returns true if `pattern` is empty or is a valid regular expression that can
// match standard `user@domain.tld` email addresses.
bool IsUsernamePatternValid(std::string_view pattern);

#if !BUILDFLAG(IS_ANDROID)
// Returns true if the username is allowed based on a pattern registered
// |prefs::kGoogleServicesUsernamePattern| with the preferences service
// referenced by |prefs|.
// Not built on Android, where `GetPrimaryAccountEligibility()` must be used
// instead because it also checks
// `switches::kSupportRestrictSigninToPatternPolicy`. The two functions differ
// for an empty username. This function matches it against the pattern, so a
// pattern such as `.*` allows it, and `GetPrimaryAccountEligibility()` never
// allows it when a pattern is set.
// TODO(b/466096572): After `switches::kSupportRestrictSigninToPatternPolicy` is
// cleaned up, look into replacing this function with
// `GetPrimaryAccountEligibility()` on all platforms.
bool IsUsernameAllowedByPatternFromPrefs(const PrefService* prefs,
                                         std::string_view username);
#endif  // !BUILDFLAG(IS_ANDROID)

// Result of checking whether an account can become Chrome's primary account.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.signin.identitymanager
enum class PrimaryAccountEligibility {
  // The account can become the primary account.
  kEligible = 0,
  // A policy doesn't allow the account (for example, the email doesn't match
  // the `RestrictSigninToPattern` pattern, or the pattern is invalid).
  kNotAllowedByPolicy = 1,
};

// Returns whether an account with `email` can become Chrome's primary account.
// The only policy checked is `RestrictSigninToPattern`, whose pattern is read
// from `prefs::kGoogleServicesUsernamePattern` in `local_state`. Other policies
// that restrict accounts (for example `RestrictAccountsToPatterns`) aren't
// checked.
// Returns `kEligible` if `local_state` is null. Otherwise
// `prefs::kGoogleServicesUsernamePattern` must be registered in `local_state`.
// When `IsPrimaryAccountEligibilityRestrictedByPolicy()` returns true, an empty
// `email` returns `kNotAllowedByPolicy`. On Android, the pattern is applied
// only when `switches::kSupportRestrictSigninToPatternPolicy` is enabled.
PrimaryAccountEligibility GetPrimaryAccountEligibility(
    const PrefService* local_state,
    std::string_view email);

// Returns true if the `RestrictSigninToPattern` policy restricts which accounts
// can become Chrome's primary account, which means that
// `prefs::kGoogleServicesUsernamePattern` in `local_state` isn't empty. Returns
// false if `local_state` is null. Otherwise
// `prefs::kGoogleServicesUsernamePattern` must be registered in `local_state`.
// On Android, returns true only when
// `switches::kSupportRestrictSigninToPatternPolicy` is enabled. When this
// returns false, `GetPrimaryAccountEligibility()` returns `kEligible` for every
// account.
bool IsPrimaryAccountEligibilityRestrictedByPolicy(
    const PrefService* local_state);

// Returns all accounts for which Chrome should keep account-keyed preferences.
// These are the accounts in the cookie (signed in or signed out), the primary
// account and the accounts with refresh tokens.
// In particular, when the cookies are cleared while signed in, they may be
// rebuilt immediately, and in that case it is very important to not clear the
// preferences.
// Accounts with refresh tokens are kept even if they are not in the cookie nor
// the primary account (e.g. on Android, the accounts on the device after
// sign-out). Callers should make sure that refresh tokens are loaded
// (`IdentityManager::AreRefreshTokensLoaded()`) before relying on the result
// to remove preferences.
// `identity_manager` may be nullptr.
// `accounts_in_cookie_jar_info.AreAccountsFresh()` must be true.
base::flat_set<GaiaId> GetAllGaiaIdsForKeyedPreferences(
    const IdentityManager* identity_manager,
    const AccountsInCookieJarInfo& accounts_in_cookie_jar_info);

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_IDENTITY_MANAGER_IDENTITY_UTILS_H_
