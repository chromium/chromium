// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/base/signin_switches.h"

#include "base/feature.h"
#include "base/feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_pref_names.h"

#if BUILDFLAG(IS_WIN)
#include "base/win/windows_version.h"
#endif

namespace switches {

// Command line switches, sorted by name.

// Clears the token service before using it. This allows simulating the
// expiration of credentials during testing.
const char kClearTokenService[] = "clear-token-service";

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Disables the sign-in promo on the avatar pill for tests by default, as it has
// impact on the startup behavior. Tests that need to test this specific
// behavior needs to explicitly enable it.
const char kDisableSigninPromoOnAvatarPillForTesting[] =
    "disable-signin-promo-on-avatar-pill-for-testing";

// Force enable the default browser step in the first run experience on Desktop.
const char kForceFreDefaultBrowserStep[] = "force-fre-default-browser-step";

// Overrides the eligible steps in the Feature Showcase step of the first run
// experience. Step names should be valid values separated by commas.
const char kForceFreFeatureShowcaseSteps[] = "force-fre-feature-showcase-steps";
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_ANDROID)
// Feature param to pass probability for identity surveys.
constexpr char kHatsSurveyProbabilityName[] = "probability";
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_ANDROID)

// Feature declarations, sorted by the name of the BASE_FEATURE in each block.
// Please keep all FeatureParam and helper function definitions for a given
// feature in the same block as the feature definition.
//
// clang-format off
// keep-sorted start allow_yaml_lists=yes case=no group_prefixes=["#if", "#else", "#endif", "const", "};", "}", ");", "//", "bool", "base::", "BASE_FEATURE", "BASE_FEATURE_PARAM"] by_regex=["BASE_FEATURE\\(.*\\);"] skip_lines=2
// clang-format on

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kAccountRetrievalWaitsForRestoration,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_ANDROID)
// When enabled, an ADDSESSION Mirror header without an email is handled for the
// primary account if the primary account is not in the Gaia cookies: Chrome
// waits for the cookies of the primary account (or starts the reauth flow if
// the primary account is in a persistent auth error) instead of starting the
// add account flow.
BASE_FEATURE(kAddSessionFallbackToPrimaryAccount,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, an ADDSESSION Mirror header for a secondary account on the
// device starts the reauth flow for the primary account if the primary account
// is in a persistent auth error and the secondary account is not.
BASE_FEATURE(kAddSessionReauthPrimaryAccountFirst,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kAiSubscriptionAvatarRingFollowup,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAvoidAutoTriggerListAccountsOnStale,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kBeforeFirstRunDesktopRefreshSurvey,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
// Allows to disable the bound session credentials code in case of emergency.
BASE_FEATURE(kBoundSessionCredentialsKillSwitch,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kBuildExternalPrivacyContext, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string>
    kBuildExternalPrivacyContextAgeMismatchLearnMoreUrl{
        &kBuildExternalPrivacyContext, "AgeMismatchLearnMoreUrl",
        "https://support.google.com/families/answer/"
        "7087030#zippy=%2Ciphone-and-ipad"};
#endif

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kCctSignInPrompt, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
// The probabilities are calculated based on a 1% stable experiment and scaling
// the response count for 1 week to give around 2000 responses per milestone for
// total stable population.
BASE_FEATURE(kChromeAndroidIdentitySurveyBookmarkPromo,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeAndroidIdentitySurveyBookmarkPromoProbability,
                   &kChromeAndroidIdentitySurveyBookmarkPromo,
                   kHatsSurveyProbabilityName,
                   0.42);
BASE_FEATURE(kChromeAndroidIdentitySurveyFirstRun,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeAndroidIdentitySurveyFirstRunProbability,
                   &kChromeAndroidIdentitySurveyFirstRun,
                   kHatsSurveyProbabilityName,
                   0.004);
BASE_FEATURE(kChromeAndroidIdentitySurveyNtpAccountAvatarTap,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeAndroidIdentitySurveyNtpAccountAvatarTapProbability,
                   &kChromeAndroidIdentitySurveyNtpAccountAvatarTap,
                   kHatsSurveyProbabilityName,
                   0.003);
BASE_FEATURE(kChromeAndroidIdentitySurveyNtpPromo,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeAndroidIdentitySurveyNtpPromoProbability,
                   &kChromeAndroidIdentitySurveyNtpPromo,
                   kHatsSurveyProbabilityName,
                   0.048);
BASE_FEATURE(kChromeAndroidIdentitySurveyNtpSigninButton,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeAndroidIdentitySurveyNtpSigninButtonProbability,
                   &kChromeAndroidIdentitySurveyNtpSigninButton,
                   kHatsSurveyProbabilityName,
                   0.026);
BASE_FEATURE(kChromeAndroidIdentitySurveyWeb, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeAndroidIdentitySurveyWebProbability,
                   &kChromeAndroidIdentitySurveyWeb,
                   kHatsSurveyProbabilityName,
                   1.0);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
constexpr double kMediumSurveyProbability = 0.08;
constexpr double kLowSurveyProbability = 0.008;
BASE_FEATURE(kChromeIdentitySurveyAddressBubbleSignin,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeIdentitySurveyAddressBubbleSigninProbability,
                   &kChromeIdentitySurveyAddressBubbleSignin,
                   kHatsSurveyProbabilityName,
                   kMediumSurveyProbability);
BASE_FEATURE(kChromeIdentitySurveyDiceWebSigninAccepted,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeIdentitySurveyDiceWebSigninAcceptedProbability,
                   &kChromeIdentitySurveyDiceWebSigninAccepted,
                   kHatsSurveyProbabilityName,
                   kMediumSurveyProbability);
BASE_FEATURE(kChromeIdentitySurveyDiceWebSigninDeclined,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeIdentitySurveyDiceWebSigninDeclinedProbability,
                   &kChromeIdentitySurveyDiceWebSigninDeclined,
                   kHatsSurveyProbabilityName,
                   kMediumSurveyProbability);
BASE_FEATURE(kChromeIdentitySurveyFirstRunSignin,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeIdentitySurveyFirstRunSigninProbability,
                   &kChromeIdentitySurveyFirstRunSignin,
                   kHatsSurveyProbabilityName,
                   kMediumSurveyProbability);
BASE_FEATURE(kChromeIdentitySurveyPasswordBubbleSignin,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeIdentitySurveyPasswordBubbleSigninProbability,
                   &kChromeIdentitySurveyPasswordBubbleSignin,
                   kHatsSurveyProbabilityName,
                   kMediumSurveyProbability);
BASE_FEATURE(kChromeIdentitySurveyProfileMenuDismissed,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeIdentitySurveyProfileMenuDismissedProbability,
                   &kChromeIdentitySurveyProfileMenuDismissed,
                   kHatsSurveyProbabilityName,
                   kLowSurveyProbability);
BASE_FEATURE(kChromeIdentitySurveyProfileMenuSignin,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeIdentitySurveyProfileMenuSigninProbability,
                   &kChromeIdentitySurveyProfileMenuSignin,
                   kHatsSurveyProbabilityName,
                   kMediumSurveyProbability);
BASE_FEATURE(kChromeIdentitySurveyProfilePickerAddProfileSignin,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(
    double,
    kChromeIdentitySurveyProfilePickerAddProfileSigninProbability,
    &kChromeIdentitySurveyProfilePickerAddProfileSignin,
    kHatsSurveyProbabilityName,
    kMediumSurveyProbability);
BASE_FEATURE(kChromeIdentitySurveySigninInterceptProfileSeparation,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(
    double,
    kChromeIdentitySurveySigninInterceptProfileSeparationProbability,
    &kChromeIdentitySurveySigninInterceptProfileSeparation,
    kHatsSurveyProbabilityName,
    kMediumSurveyProbability);
BASE_FEATURE(kChromeIdentitySurveySigninPromoBubbleDismissed,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeIdentitySurveySigninPromoBubbleDismissedProbability,
                   &kChromeIdentitySurveySigninPromoBubbleDismissed,
                   kHatsSurveyProbabilityName,
                   kMediumSurveyProbability);
BASE_FEATURE(kChromeIdentitySurveySwitchProfileFromProfileMenu,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChromeIdentitySurveySwitchProfileFromProfileMenuProbability,
                   &kChromeIdentitySurveySwitchProfileFromProfileMenu,
                   kHatsSurveyProbabilityName,
                   kLowSurveyProbability);
BASE_FEATURE(kChromeIdentitySurveySwitchProfileFromProfilePicker,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(
    double,
    kChromeIdentitySurveySwitchProfileFromProfilePickerProbability,
    &kChromeIdentitySurveySwitchProfileFromProfilePicker,
    kHatsSurveyProbabilityName,
    kMediumSurveyProbability);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kChromeIdentitySurveyLaunchWithDelay,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kChromeIdentitySurveyLaunchWithDelayDuration,
                   &kChromeIdentitySurveyLaunchWithDelay,
                   "launch_delay_duration",
                   base::Milliseconds(3000));
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kChromeOsUseConsentLevelSigninForNewUsers,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
BASE_FEATURE(kCrossDeviceSignin, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kCrossDeviceSigninUrl{
    &kCrossDeviceSignin, "url", "https://www.google.com/chrome/go-mobile"};
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kCrossDeviceSigninDismissModals, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kCrossDeviceSigninFromDesktop, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kCrossDeviceSigninFromDesktopUrl{
    &kCrossDeviceSigninFromDesktop, "url",
    "https://www.google.com/chrome/go-mobile?entry_point_id=1&email=$1"};
const base::FeatureParam<bool> kCrossDeviceSigninFromDesktopNewBadge{
    &kCrossDeviceSigninFromDesktop, "show_new_badge", true};

BASE_FEATURE(kCrossDeviceSigninFromDesktopFollowup,
             base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kCrossDeviceSigninFromDesktopWhatsNew{
    &kCrossDeviceSigninFromDesktopFollowup, "whats_new", true};

BASE_FEATURE(kCrossDeviceSigninPromoEligibilityLogging,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kDiceHeaderVersion2, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kDiceInterceptSanitizeGaiaUrl, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kDiceLinkedAccounts, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kDisableFirstRunAnimationsForTesting,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kDontIncludeSIDUnsecureCookiesInGaiaAuthFetcher,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// Enables fetching sync preview data from the server for accounts with refresh
// tokens.
BASE_FEATURE(kEnableAccountPreviewData, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta>
    kAccountPreviewDataPeriodicRefreshTiming{
        &kEnableAccountPreviewData, "AccountPreviewDataPeriodicRefreshTiming",
        base::Hours(24)};
BASE_FEATURE_PARAM(base::TimeDelta,
                   kAccountPreviewData429RateLimitDuration,
                   &kEnableAccountPreviewData,
                   base::Hours(24));
// Controls whether fetched accounts are stored to reduce redundant fetches.
const base::FeatureParam<bool> kAccountPreviewDataPersistAccounts{
    &kEnableAccountPreviewData, "persist_accounts", true};

// Controls optimizations for fetching account preview data. This flag has no
// effect if `kEnableAccountPreviewData` is not enabled.
BASE_FEATURE(kEnableAccountPreviewDataFetchOptimizations,
             base::FEATURE_DISABLED_BY_DEFAULT);
// Controls whether only the reduced set of data types (required for heuristics
// and string personalization) is requested and recorded for account preview
// data.
BASE_FEATURE_PARAM(bool,
                   kAccountPreviewDataReducedTypes,
                   &kEnableAccountPreviewDataFetchOptimizations,
                   true);
// Controls whether sockets are preconnected to the Sync Preview server before
// fetching account preview data.
BASE_FEATURE_PARAM(bool,
                   kAccountPreviewDataPreconnect,
                   &kEnableAccountPreviewDataFetchOptimizations,
                   true);
// Controls whether account preview data network requests use `net::MEDIUM`
// priority instead of the default `net::IDLE` priority.
BASE_FEATURE_PARAM(bool,
                   kAccountPreviewDataMediumPriority,
                   &kEnableAccountPreviewDataFetchOptimizations,
                   true);

// Controls whether fetching entity preview data is enabled (via a specific api
// method). This flag has no effect if `kEnableAccountPreviewData` is not
// enabled.
BASE_FEATURE(kEnableAccountPreviewEntityPreviews,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether storing and exposing the preferred account when offering
// signed-out users to sign in is enabled. This flag has no effect if
// `kEnableAccountPreviewData` is not enabled.
BASE_FEATURE(kEnableAccountPreviewPreferredAccount,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(size_t,
                   kPasswordsQ1Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   9);
BASE_FEATURE_PARAM(size_t,
                   kPasswordsMedianThreshold,
                   &kEnableAccountPreviewPreferredAccount,
                   32);
BASE_FEATURE_PARAM(size_t,
                   kPasswordsQ3Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   92);
BASE_FEATURE_PARAM(size_t,
                   kBookmarksQ1Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   4);
BASE_FEATURE_PARAM(size_t,
                   kBookmarksMedianThreshold,
                   &kEnableAccountPreviewPreferredAccount,
                   13);
BASE_FEATURE_PARAM(size_t,
                   kBookmarksQ3Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   41);
BASE_FEATURE_PARAM(size_t,
                   kAutofillQ1Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   15);
BASE_FEATURE_PARAM(size_t,
                   kAutofillMedianThreshold,
                   &kEnableAccountPreviewPreferredAccount,
                   95);
BASE_FEATURE_PARAM(size_t,
                   kAutofillQ3Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   363);
BASE_FEATURE_PARAM(size_t,
                   kAutofillWalletMetadataQ1Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   1);
BASE_FEATURE_PARAM(size_t,
                   kAutofillWalletMetadataMedianThreshold,
                   &kEnableAccountPreviewPreferredAccount,
                   2);
BASE_FEATURE_PARAM(size_t,
                   kAutofillWalletMetadataQ3Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   3);
BASE_FEATURE_PARAM(size_t,
                   kReadingListQ1Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   1);
BASE_FEATURE_PARAM(size_t,
                   kReadingListMedianThreshold,
                   &kEnableAccountPreviewPreferredAccount,
                   2);
BASE_FEATURE_PARAM(size_t,
                   kReadingListQ3Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   3);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE_PARAM(size_t,
                   kExtensionsQ1Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   2);
BASE_FEATURE_PARAM(size_t,
                   kExtensionsMedianThreshold,
                   &kEnableAccountPreviewPreferredAccount,
                   3);
BASE_FEATURE_PARAM(size_t,
                   kExtensionsQ3Threshold,
                   &kEnableAccountPreviewPreferredAccount,
                   6);
#endif

// Controls followup features for preferred account preview (new promos, and
// updated strings). This flag has no effect if
// `kEnableAccountPreviewPreferredAccount` is not enabled.
BASE_FEATURE(kEnableAccountPreviewPreferredAccountFollowup,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
BASE_FEATURE(kEnableAccountPreviewPreferredAccountFRE,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kAccountPreviewPreferredAccountFREFetchTimeout,
                   &kEnableAccountPreviewPreferredAccountFRE,
                   base::Seconds(1));
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Controls whether preferred account preview personalization is enabled for
// sign-in interceptions. This flag has no effect if
// `kEnableAccountPreviewPreferredAccount` is not enabled.
BASE_FEATURE(kEnableAccountPreviewPreferredAccountIntercept,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kAccountPreviewPreferredAccountInterceptFetchTimeout,
                   &kEnableAccountPreviewPreferredAccountIntercept,
                   base::Seconds(1));
#endif

// Controls whether storing and exposing the preferred account for switching is
// enabled. This flag has no effect if `kEnableAccountPreviewData` is not
// enabled.
BASE_FEATURE(kEnableAccountPreviewSwitchingAccount,
             base::FEATURE_DISABLED_BY_DEFAULT);
// When true, skips cooldowns and per-account-pair throttling limits for the
// account switching promo. Used for manual testing only.
BASE_FEATURE_PARAM(bool,
                   kEnableAccountPreviewSwitchingAccountSkipCooldown,
                   &kEnableAccountPreviewSwitchingAccount,
                   "SkipCooldown",
                   false);

#if BUILDFLAG(IS_ANDROID)
// This flag controls whether the CCT captures the account name of the 1p app
// account when triggered in this context, and passes it to the native
// AccountPreviewService
BASE_FEATURE(kEnableAccountPreviewUseAppAccount,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kAccountPreviewAppAccountExpirationDuration,
                   &kEnableAccountPreviewUseAppAccount,
                   base::Days(180));
#endif

#if BUILDFLAG(IS_ANDROID)
// Whether activityless sign-in should be used for all entry points.
BASE_FEATURE(kEnableActivitylessSigninAllEntryPoint,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kEnableAddSessionRedirect, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Enables the AI subscription level decorative ring around the user's avatar.
BASE_FEATURE(kEnableAiSubscriptionAvatarRing,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kEnableASWebAuthenticationSession,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
// Enable experimental binding session credentials to the device.
BASE_FEATURE(kEnableBoundSessionCredentials,
#if BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
bool IsBoundSessionCredentialsEnabled(const PrefService* profile_prefs) {
  // Enterprise policy takes precedence over the feature value.
  if (profile_prefs->HasPrefPath(prefs::kBoundSessionCredentialsEnabled)) {
    return profile_prefs->GetBoolean(prefs::kBoundSessionCredentialsEnabled);
  }
  return base::FeatureList::IsEnabled(kEnableBoundSessionCredentials);
}
// Restricts the DBSC registration URL path to a single allowed string.
// Set to "/" to denote an empty path.
// Set to an empty string to remove the restriction.
const base::FeatureParam<std::string>
    kEnableBoundSessionCredentialsExclusiveRegistrationPath{
        &kEnableBoundSessionCredentials, "exclusive-registration-path", ""};
#endif  // BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Enables Chrome refresh tokens binding to a device.
BASE_FEATURE(kEnableChromeRefreshTokenBinding,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
bool IsChromeRefreshTokenBindingEnabled(const PrefService* profile_prefs) {
  // Enterprise policy takes precedence over the feature value.
  if (profile_prefs->HasPrefPath(prefs::kBoundSessionCredentialsEnabled)) {
    return profile_prefs->GetBoolean(prefs::kBoundSessionCredentialsEnabled);
  }
  return base::FeatureList::IsEnabled(kEnableChromeRefreshTokenBinding);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Enables opportunistically upgrading unbound refresh tokens and session
// cookies to be hardware-bound on supported device platforms. Requires
// kEnableChromeRefreshTokenBinding to be enabled as a prerequisite.
BASE_FEATURE(kEnableChromeRefreshTokenBindingUpgrade,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kOamlCookieUpgradeEnabled,
                   &kEnableChromeRefreshTokenBindingUpgrade,
                   "oaml-cookie-upgrade-enabled",
                   true);
constexpr base::FeatureParam<RefreshTokenBindingUpgradeType>::Option
    kRefreshTokenBindingUpgradeTypeOptions[] = {
        {RefreshTokenBindingUpgradeType::kDarkLaunch, "dark-launch"},
        {RefreshTokenBindingUpgradeType::kLiveLaunch, "live-launch"},
};
BASE_FEATURE_ENUM_PARAM(RefreshTokenBindingUpgradeType,
                        kRefreshTokenBindingUpgradeType,
                        &kEnableChromeRefreshTokenBindingUpgrade,
                        "upgrade-type",
                        RefreshTokenBindingUpgradeType::kLiveLaunch,
                        &kRefreshTokenBindingUpgradeTypeOptions);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kEnableCookieBindingCookieUpgrade,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(std::string,
                   kCookieBindingUpgradeSessionId,
                   &kEnableCookieBindingCookieUpgrade,
                   "sidts_session");
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Enables mTLS token binding in the identity stack. This allows binding tokens
// to an mTLS certificate upon receiving the `mtl_token_binding` indicator in
// the Dice sigin header.
BASE_FEATURE(kEnableMtlsTokenBinding, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Enables binding the OAuthMultilogin cookies to a device with DBSC prototype.
//
// If `kEnableOAuthMultiloginStandardCookiesBinding` is enabled, DBSC standard
// takes precedence over DBSC prototype.
BASE_FEATURE(kEnableOAuthMultiloginCookiesBinding,
#if BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(IS_WIN)
);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// When enabled, Chrome will send a specific URL parameter to Gaia to trigger
// the server-side experiment for binding the OAuthMultilogin cookies to
// cryptographic keys.
//
// NOTE: This flag is meant to be used in conjunction with the
// `kEnableOAuthMultiloginCookiesBinding` flag.
BASE_FEATURE(kEnableOAuthMultiloginCookiesBindingServerExperiment,
#if BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(IS_WIN)
);
BASE_FEATURE_PARAM(bool,
                   kOAuthMultiloginCookieBindingEnforced,
                   &kEnableOAuthMultiloginCookiesBindingServerExperiment,
                   "enforced",
                   true);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Enables binding the OAuthMultilogin cookies to a device with DBSC standard.
//
// It takes precedence over the `kEnableOAuthMultiloginCookiesBinding` flag.
BASE_FEATURE(kEnableOAuthMultiloginStandardCookiesBinding,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// Enables binding the OAuthMultilogin cookies to a device with DBSC standard
// for secondary partitions.
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kEnableOAuthMultiloginStandardCookiesBindingForSecondaryPartitions,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kEnableOAuthMultiloginYoutubeCookiesBinding,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kOAuthMultiloginYoutubeCookieBindingEnforced,
                   &kEnableOAuthMultiloginYoutubeCookiesBinding,
                   true);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

BASE_FEATURE(kEnablePreferencesAccountStorage,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kEnableSearchAIModeSigninPromo, base::FEATURE_DISABLED_BY_DEFAULT);
// The delay we allow for the AIM search result to load before we display the
// sign-in promo bubble.
const base::FeatureParam<base::TimeDelta> kSearchAIModePromoPageLoadDelay{
    &kEnableSearchAIModeSigninPromo, "SearchAIModePromoPageLoadDelay",
    base::Seconds(4)};
// The gap between impressions of the Signin AI Search Mode promo.
const base::FeatureParam<base::TimeDelta> kSearchAIModePromoFrequency{
    &kEnableSearchAIModeSigninPromo, "SearchAIModePromoFrequency",
    base::Days(14)};
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kEnableWebSigninLoadingDialog, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Enables the management disclaimer for managed signed profiles. All signed in
// profiles that never saw the management disclaimer will be shown the
// management disclaimer when they open Chrome. Every time the primary signed in
// account changes to a managed account, the management disclaimer will be
// shown. This is only for desktop platforms.
BASE_FEATURE(kEnforceManagementDisclaimer, base::FEATURE_ENABLED_BY_DEFAULT);
// The delay between policy registration retry.
const base::FeatureParam<base::TimeDelta>
    kPolicyDisclaimerRegistrationRetryDelay{
        &kEnforceManagementDisclaimer, "PolicyDisclaimerRegistrationRetryDelay",
        base::Hours(8)};
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kEnterpriseSigninDialogsRefresh,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsEnterpriseSigninDialogsRefreshEnabled(
    bool is_in_search_engine_choice_region) {
  return IsFirstRunDesktopRefreshEnabled(is_in_search_engine_choice_region) &&
         base::FeatureList::IsEnabled(kEnterpriseSigninDialogsRefresh);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
BASE_FEATURE(kExtensionWebAuthFlowInitiatorOrigin,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kFetchAccountCapabilitiesOnRestart,
#if BUILDFLAG(IS_IOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#if BUILDFLAG(IS_WIN)
BASE_FEATURE(kFirstRunDesktopChoiceScreenRefresh,
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
BASE_FEATURE(kFirstRunDesktopChoiceScreenRefresh,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#if BUILDFLAG(IS_WIN)
BASE_FEATURE(kFirstRunDesktopRefresh, base::FEATURE_ENABLED_BY_DEFAULT);
#else
BASE_FEATURE(kFirstRunDesktopRefresh, base::FEATURE_DISABLED_BY_DEFAULT);
#endif
bool IsFirstRunDesktopRefreshEnabled(bool is_in_search_engine_choice_region) {
  if (is_in_search_engine_choice_region &&
      !base::FeatureList::IsEnabled(kFirstRunDesktopChoiceScreenRefresh)) {
    return false;
  }
  return base::FeatureList::IsEnabled(kFirstRunDesktopRefresh);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kFirstRunDesktopRefreshSurvey, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kFirstRunDesktopRevamp, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsFirstRunDesktopRevampEnabled(bool is_in_search_engine_choice_region) {
  return IsFirstRunDesktopRefreshEnabled(is_in_search_engine_choice_region) &&
         base::FeatureList::IsEnabled(kFirstRunDesktopRevamp);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kFirstRunDesktopRevampNoFeatureShowcaseSurvey,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kFirstRunDesktopRevampSound, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kFirstRunDesktopRevampSurvey, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kForceHistoryOptInScreen, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kForceShowWebSigninLoadingDialog,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
// Features to trigger the startup sign-in promo at boot.
BASE_FEATURE(kForceStartupSigninPromo, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kFullscreenSigninMediatorStateMachine,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
BASE_FEATURE(kFullscreenSignInPromoUseDate, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(int,
                   kFullscreenSignInPromoUseDateInterval,
                   &kFullscreenSignInPromoUseDate,
                   "interval",
                   -1);
#endif

// TODO(crbug.com/594679878): Re-enable on iOS once the supervised user
// regression is fixed.
BASE_FEATURE(kGaiaAccountIdEnforcement,
#if BUILDFLAG(IS_IOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kHandleMdmErrorsForDasherAccounts,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kHandleMdmErrorsForDasherAccountsOnAndroid,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kMagiChromePasskeySignIn, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kMagiChromePasskeySignInFlowType{
    &kMagiChromePasskeySignIn, "flow_type", ""};
const base::FeatureParam<int> kMagiChromePasskeySignInGaiaExpBranch{
    &kMagiChromePasskeySignIn, "magichrome_fre_exp_branch", 0};
bool IsMagiChromePasskeyAutofillEnabled() {
  return base::FeatureList::IsEnabled(kMagiChromePasskeySignIn) &&
         kMagiChromePasskeySignInFlowType.Get() == "autofill";
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
// When enabled, IdentityManager is used as source of accounts instead of
// AccountManagerFacade.
BASE_FEATURE(kMakeIdentityManagerSourceOfAccounts,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
// When enabled, IdentityManager is used as source of accounts instead of
// AccountManagerFacade. This flag is used for changes merged after M150.
BASE_FEATURE(kMakeIdentityManagerSourceOfAccountsPart2,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
// When enabled a new library is used to fetch accounts via
// AccountManagerAccountManagerDelegate
BASE_FEATURE(kMigrateAccountManagerDelegate, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kMigrateToSigninReauthCoordinator,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_IOS)

BASE_FEATURE(kNonDefaultGaiaOriginCheck, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kOpenSystemAccountSettingsDirectly,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kPreFirstRunDesktopRefresh, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsPreFirstRunDesktopRefreshEnabled() {
  return base::FeatureList::IsEnabled(kFirstRunDesktopRefresh) &&
         base::FeatureList::IsEnabled(kFirstRunDesktopChoiceScreenRefresh) &&
         base::FeatureList::IsEnabled(kFirstRunDesktopRevamp) &&
         base::FeatureList::IsEnabled(kPreFirstRunDesktopRefresh);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kPreFirstRunDesktopRefreshNoFeatureShowcaseSurvey,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kPreFirstRunDesktopRefreshSurvey,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kProfileCreationDeclineSigninCTAExperiment,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kProfileDiscOnAllPages, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kProfilesReordering, base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kReauthSkipIdentifierPage, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kReauthSkipIdentifierPageFollowup,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kRecordChromeLastSigninTime, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if !BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kRestrictDeviceManagementServiceOAuthScope,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kSearchAIModeSignInPromoSelfDismissal,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kSecondaryGoogleAccountsSigninAllowedOnAndroid,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kSigninButtonProfileMenu, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSigninButtonProfileMenuErrorCard,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSigninButtonProfileMenuRefinements,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kSigninInterceptGraphicUpdate, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kSigninLevelUpButton, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kSignInPromoMaterialNextUI, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

BASE_FEATURE(kSigninWindows10DepreciationStateBypassForTesting,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSigninWindows10DepreciationStateForTesting,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsSigninWindows10DepreciationState() {
  // Bypass the feature for testing.
  if (base::FeatureList::IsEnabled(
          switches::kSigninWindows10DepreciationStateBypassForTesting)) {
    return false;
  }

  // Force enable the feature for testing.
  if (base::FeatureList::IsEnabled(
          switches::kSigninWindows10DepreciationStateForTesting)) {
    return true;
  }
#if BUILDFLAG(IS_WIN)
  return base::win::GetVersion() >= base::win::Version::WIN7 &&
         base::win::GetVersion() <= base::win::Version::WIN10_22H2;
#else
  return false;
#endif
}

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kSignOutDeletesBrowsingData, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kSignOutOfChrome, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
// Feature to bypass double-checking that signin callers have correctly gotten
// the user to accept account management. This check is slow and not strictly
// necessary, so disable it while we work on adding caching.
// TODO(https://crbug.com/339457762): Restore the check when we implement
// caching.
BASE_FEATURE(kSkipCheckForAccountManagementOnSignin,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kSkipListAccountsWithoutGaiaCookies,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSkipRefreshTokenCheckInIdentityManager,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kSmartEmailLineBreaking, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
// Enables the generation of pseudo-stable per-user per-device device
// identifiers. This identifier can be reset by the user by powerwashing the
// device.
BASE_FEATURE(kStableDeviceId, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kSupportAddSessionEmailPrefill, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Kill switch for displaying sign-in errors in the profile picker.
BASE_FEATURE(kSupportErrorsInProfilePicker, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
BASE_FEATURE(kSupportSigninInterceptionInPopups,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
// Killswitch for the support of AddSession in web sign-in flow.
BASE_FEATURE(kSupportWebSigninAddSession, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
// Enables an option in settings to open an Incognito window on Desktop Android.
BASE_FEATURE(kSwitchToIncognitoInSettings, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kSyncEnableBookmarksInTransportMode,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kUndoChromeOsUseConsentLevelSignin,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
BASE_FEATURE(kUnifyWaitForCookies, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kUseAccountInfoFetcherIos, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kUserPolicyFetchRequiresAcceptance,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kVerifyRequestInitiatorForMirrorHeaders,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_IOS)

// keep-sorted end

}  // namespace switches
