// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/identity_manager/identity_utils.h"

#include <memory>
#include <string>
#include <string_view>

#include "base/check.h"
#include "base/containers/to_vector.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "third_party/icu/source/common/unicode/unistr.h"
#include "third_party/icu/source/i18n/unicode/regex.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/feature_list.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace signin {

namespace {

// Patterns like "*@foo.com" are not accepted by our regex engine (since they
// are not valid regular expressions - they should instead be ".*@foo.com").
// For convenience, detect these patterns and insert a "." character at the
// front.
std::unique_ptr<icu::RegexMatcher> CreateUsernamePatternMatcher(
    std::string_view pattern) {
  std::u16string utf16_pattern = base::UTF8ToUTF16(pattern);
  if (utf16_pattern.starts_with(u'*')) {
    utf16_pattern.insert(utf16_pattern.begin(), u'.');
  }

  UErrorCode status = U_ZERO_ERROR;
  icu::UnicodeString icu_pattern(utf16_pattern.data(), utf16_pattern.length());
  auto matcher = std::make_unique<icu::RegexMatcher>(
      icu_pattern, UREGEX_CASE_INSENSITIVE, status);
  if (!U_SUCCESS(status)) {
    LOG(ERROR) << "Invalid login regex: " << utf16_pattern
               << ", status: " << status;
    return nullptr;
  }
  return matcher;
}

bool MatchesUsername(std::string_view username, icu::RegexMatcher& matcher) {
  icu::UnicodeString icu_input = icu::UnicodeString::fromUTF8(username);
  matcher.reset(icu_input);
  UErrorCode status = U_ZERO_ERROR;
  UBool match = matcher.matches(status);
  return U_SUCCESS(status) && match;
}

bool IsRestrictSigninToPatternSupported() {
#if BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(
      switches::kSupportRestrictSigninToPatternPolicy);
#else
  return true;
#endif  // BUILDFLAG(IS_ANDROID)
}

// Returns the `RestrictSigninToPattern` pattern that applies to primary
// accounts, or an empty string if no pattern applies. The result points into
// `local_state`, so it must not outlive a change of the pref.
std::string_view GetAppliedUsernamePattern(const PrefService* local_state) {
  if (!local_state) {
    return {};
  }

  const std::string& pattern =
      local_state->GetString(prefs::kGoogleServicesUsernamePattern);
  if (pattern.empty() || !IsRestrictSigninToPatternSupported()) {
    return {};
  }
  return pattern;
}

}  // namespace

SignedInState GetSignedInState(const IdentityManager* identity_manager) {
  if (!identity_manager) {
    return SignedInState::kSignedOut;
  }

  if (identity_manager->HasPrimaryAccount(ConsentLevel::kSync)) {
    return identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
               identity_manager->GetPrimaryAccountId(ConsentLevel::kSync))
               ? SignedInState::kSyncPaused
               : SignedInState::kSyncing;
  }

  if (identity_manager->HasPrimaryAccount(ConsentLevel::kSignin)) {
    return identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
               identity_manager->GetPrimaryAccountId(ConsentLevel::kSignin))
               ? SignedInState::kSignInPending
               : SignedInState::kSignedIn;
  }

  if (!identity_manager->GetAccountsWithRefreshTokens().empty()) {
    return SignedInState::kWebOnlySignedIn;
  }

  return SignedInState::kSignedOut;
}

std::string SignedInStateToString(SignedInState state) {
  switch (state) {
    case SignedInState::kSignedOut:
      return "Signed Out";
    case SignedInState::kSignedIn:
      return "Signed In";
    case SignedInState::kSyncing:
      return "Syncing";
    case SignedInState::kSignInPending:
      return "Sign-in Pending";
    case SignedInState::kWebOnlySignedIn:
      return "Web Only Signed In";
    case SignedInState::kSyncPaused:
      return "Sync Paused";
  }
  NOTREACHED();
}

bool IsUsernameAllowedByPattern(std::string_view username,
                                std::string_view pattern) {
  if (pattern.empty()) {
    return true;
  }

  // If an invalid pattern is provided, then prohibit *all* logins (better to
  // break signin than to quietly allow users to sign in).
  std::unique_ptr<icu::RegexMatcher> matcher =
      CreateUsernamePatternMatcher(pattern);
  return matcher && MatchesUsername(username, *matcher);
}

bool IsUsernamePatternValid(std::string_view pattern) {
  if (pattern.empty()) {
    return true;
  }

  std::unique_ptr<icu::RegexMatcher> matcher =
      CreateUsernamePatternMatcher(pattern);
  if (!matcher) {
    return false;
  }

  // Semantic catch-all probe. If `user@example.com` matches, the pattern
  // accepts arbitrary Google account emails (e.g. `.*`, `.+`,
  // `.*@example.com`).
  if (MatchesUsername("user@example.com", *matcher)) {
    return true;
  }

  // Verify that `@` is preceded by a non-anchor local-part pattern (rejecting
  // `@domain.com` and `^@domain.com`) and followed by a domain label, dot
  // separator (escaped or literal), and a literal or wildcard TLD expression.
  UErrorCode status = U_ZERO_ERROR;
  const icu::UnicodeString kDomainRegex(
      uR"regex([^^*+?()|\s][^@|\s]*@)regex"
      uR"regex([^@\s]+?(?:\\*\.|\[\.\]))regex"
      uR"regex((?:\((?:\?[a-zA-Z]*:)?)*)regex"
      uR"regex((?:[a-zA-Z0-9]{2,}|\.[*+]|)regex"
      uR"regex(\[[^\]]+\](?:[*+]|\{[0-9,]+\}|\[[^\]]+\])|)regex"
      uR"regex(\\[a-zA-Z](?:[*+]|\{[0-9,]+\})))regex");
  const icu::UnicodeString normalized_pattern = matcher->pattern().pattern();
  icu::RegexMatcher domain_matcher(kDomainRegex, UREGEX_CASE_INSENSITIVE,
                                   status);
  CHECK(U_SUCCESS(status));
  domain_matcher.reset(normalized_pattern);
  status = U_ZERO_ERROR;
  return domain_matcher.find(status) && U_SUCCESS(status);
}

#if !BUILDFLAG(IS_ANDROID)
bool IsUsernameAllowedByPatternFromPrefs(const PrefService* prefs,
                                         std::string_view username) {
  if (!prefs) {
    return true;
  }

  return IsUsernameAllowedByPattern(
      username, prefs->GetString(prefs::kGoogleServicesUsernamePattern));
}
#endif  // !BUILDFLAG(IS_ANDROID)

PrimaryAccountEligibility GetPrimaryAccountEligibility(
    const PrefService* local_state,
    std::string_view email) {
  const std::string_view pattern = GetAppliedUsernamePattern(local_state);
  if (pattern.empty()) {
    return PrimaryAccountEligibility::kEligible;
  }
  if (email.empty()) {
    return PrimaryAccountEligibility::kNotAllowedByPolicy;
  }

  return IsUsernameAllowedByPattern(email, pattern)
             ? PrimaryAccountEligibility::kEligible
             : PrimaryAccountEligibility::kNotAllowedByPolicy;
}

bool IsPrimaryAccountEligibilityRestrictedByPolicy(
    const PrefService* local_state) {
  return !GetAppliedUsernamePattern(local_state).empty();
}

base::flat_set<GaiaId> GetAllGaiaIdsForKeyedPreferences(
    const IdentityManager* identity_manager,
    const AccountsInCookieJarInfo& accounts_in_cookie_jar_info) {
  CHECK(accounts_in_cookie_jar_info.AreAccountsFresh());
  // Get all accounts in Chrome; both signed in and signed out accounts in
  // cookies.

  // `base::flat_set` has an optimized constructor from a vector.
  base::flat_set<GaiaId> gaia_ids(
      base::ToVector(accounts_in_cookie_jar_info.GetAllAccounts(),
                     &gaia::ListedAccount::gaia_id));

  // If there is a Primary account, also keep it even if it was removed (not in
  // the cookie jar at all).
  GaiaId primary_account_gaia_id =
      identity_manager
          ? identity_manager
                ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
                .gaia
          : GaiaId();
  if (!primary_account_gaia_id.empty()) {
    gaia_ids.insert(primary_account_gaia_id);
  }

  // Also keep the accounts with refresh tokens, even when they are not the
  // primary account nor in the cookie jar (e.g. after sign-out on platforms
  // where accounts are tied to the OS, like Android), so that their preferences
  // survive until the account is removed from Chrome.
  if (identity_manager) {
    for (const CoreAccountInfo& account :
         identity_manager->GetAccountsWithRefreshTokens()) {
      if (!account.gaia.empty()) {
        gaia_ids.insert(account.gaia);
      }
    }
  }

  return gaia_ids;
}


}  // namespace signin
