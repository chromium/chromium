// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BASE_SIGNIN_PREF_NAMES_H_
#define COMPONENTS_SIGNIN_PUBLIC_BASE_SIGNIN_PREF_NAMES_H_

#include "base/component_export.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "components/signin/public/base/signin_buildflags.h"

namespace prefs {

#if BUILDFLAG(IS_CHROMEOS)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountIdMigrationState[];
#endif
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountInfo[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountPreviewPreference[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountPreviewSwitchingPreference[];
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// String pref that contains the GaiaId of the best cross-device secondary
// account selected by `ComputeBestCrossDeviceAccount()`. Stored separately from
// `kAccountPreviewSwitchingPreference` so promo callers and rollbacks never
// mistake relaxed candidates for promo-eligible switching candidates.
inline constexpr char kAccountPreviewBestCrossDeviceAccount[] =
    "signin.account_preview_best_cross_device_account";
#endif
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountPreviewDataLastUpdatePref[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountPreviewDataLast429TimePref[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountPreviewNonPeriodicFetchCountPref[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountPreviewDataLastFetchAccounts[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountPreviewSelectionHeuristicScoresLastRecordedPref[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountPreviewSwitchingHeuristicLastRecordedPref[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountPreviewDailyStateLastRecordedPref[];
#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAccountPreviewExternalAppAccount[];
#endif
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGaiaCookieHash[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGaiaCookieChangedTime[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGaiaCookiePeriodicReportTime[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleServicesAccountId[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleServicesConsentedToSync[];
#if !BUILDFLAG(IS_IOS)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleServicesLastSyncingGaiaId[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleServicesLastSyncingUsername[];
#endif  // !BUILDFLAG(IS_IOS)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleServicesLastSignedInUsername[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleServicesSigninScopedDeviceId[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleServicesSyncingGaiaIdMigratedToSignedIn[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleServicesSyncingUsernameMigratedToSignedIn[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleServicesSyncingUserMigrationType[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleServicesUsernamePattern[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleWebAccountAlignmentLastRecordedTime[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleWebUnparameterizedActiveDaysBitmask[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGoogleWebUnparameterizedLastActiveDay[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kHistorySyncLastDeclinedTimestamp[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kHistorySyncSuccessiveDeclineCount[];
#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kWebSigninAccountPickerActiveDismissalCount[];
#endif  // BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_IOS)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kRestrictAccountsToPatterns[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kSigninAllowedOnDevice[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kBrowserSigninPolicy[];
#endif  // BUILDFLAG(IS_IOS)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kSignedInWithCredentialProvider[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kSigninAllowed[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kGaiaCookieLastListAccountsBinaryData[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kSigninAllowedOnNextStartup[];
// Local cache of the effective value of `kSigninAllowedOnNextStartup` from the
// previous session, persisted in user prefs to avoid startup races when policy
// loading is delayed. Managed internally by `AccountConsistencyModeManager`;
// other callers should use `kSigninAllowed` or `kSigninAllowedOnNextStartup`.
inline constexpr char kSigninAllowedOnNextStartupCache[] =
    "signin.allowed_on_next_startup_cache";
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kAddressSignInPromoShownCountPerProfile[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kBookmarkSignInPromoShownCountPerProfile[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kPasswordSignInPromoShownCountPerProfile[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kProfileSeparationSettings[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kProfileSeparationDataMigrationSettings[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kProfileSeparationDomainExceptionList[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kUserCloudSigninPolicyResponseFromPolicyTestPage[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kExplicitBrowserSignin[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kBoundSessionCredentialsEnabled[];
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kPrimaryAccountSetAfterSigninMigration[];
}  // namespace prefs

#endif  // COMPONENTS_SIGNIN_PUBLIC_BASE_SIGNIN_PREF_NAMES_H_
