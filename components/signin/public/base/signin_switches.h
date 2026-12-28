// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BASE_SIGNIN_SWITCHES_H_
#define COMPONENTS_SIGNIN_PUBLIC_BASE_SIGNIN_SWITCHES_H_

#include "base/component_export.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "extensions/buildflags/buildflags.h"

class PrefService;

namespace switches {

// The switches should be documented alongside the definition of their values in
// the .cc file.

// Symbols must be annotated with COMPONENT_EXPORT(SIGNIN_SWITCHES) so that they
// can be exported by the signin_switches component. This prevents issues with
// component layering.

// Command line switches, sorted by name.

COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kClearTokenService[];

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kDisableSigninPromoOnAvatarPillForTesting[];

COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kForceFreDefaultBrowserStep[];

COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const char kForceFreFeatureShowcaseSteps[];
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// Feature declarations, sorted by the name of the BASE_DECLARE_FEATURE in each
// block. Please keep all FeatureParam declarations, enum class definitions, and
// helper function declarations for a given feature in the same
// newline-separated block as the feature declaration.
//
// clang-format off
// keep-sorted start allow_yaml_lists=yes case=no group_prefixes=["#if", "#else", "#endif", "extern const", "enum class", "};", "//", "bool", "base::", "BASE_DECLARE_FEATURE", "BASE_DECLARE_FEATURE_PARAM", "COMPONENT_EXPORT(SIGNIN_SWITCHES)"] by_regex=["BASE_DECLARE_FEATURE\\(.*\\);"] skip_lines=2
// clang-format on

#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kAddSessionFallbackToPrimaryAccount);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kAddSessionReauthPrimaryAccountFirst);
#endif  // BUILDFLAG(IS_ANDROID)

// Extends the AI subscription avatar decorations to more surfaces. Has no
// effect unless `kEnableAiSubscriptionAvatarRing` is also enabled.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kAiSubscriptionAvatarRingFollowup);

#if BUILDFLAG(IS_ANDROID)
// When enabled, the accounts on the device reach each profile's identity stack
// through the browser-wide native AccountProfileMapper instead of each
// profile observing AccountManagerFacade directly.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kAndroidAccountProfileMapper);
#endif  // BUILDFLAG(IS_ANDROID)

COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kAvoidAutoTriggerListAccountsOnStale);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// A HaTS survey flag for the survey to gather user feedback before any changes
// to the FRE as part of Chrome Desktop FRE Refresh project.
//
// NOTE: Only signed-in (excluding enterprise) users are eligible for this
// survey.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kBeforeFirstRunDesktopRefreshSurvey);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kBoundSessionCredentialsKillSwitch);
#endif  // BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)

#if BUILDFLAG(IS_IOS)
// Feature flag to build the External Privacy Context, which is used to provide
// the capability service with device signals. The feature is fully launched and
// is no longer checked: it is only kept as the owner of the
// `AgeMismatchLearnMoreUrl` param below.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kBuildExternalPrivacyContext);
// URL of the help page opened from the age mismatch sign-out prompt.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<std::string>
    kBuildExternalPrivacyContextAgeMismatchLearnMoreUrl;
#endif

#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kCctSignInPrompt);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeAndroidIdentitySurveyBookmarkPromo);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(
    double,
    kChromeAndroidIdentitySurveyBookmarkPromoProbability);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeAndroidIdentitySurveyFirstRun);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(double,
                           kChromeAndroidIdentitySurveyFirstRunProbability);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeAndroidIdentitySurveyNtpAccountAvatarTap);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(
    double,
    kChromeAndroidIdentitySurveyNtpAccountAvatarTapProbability);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeAndroidIdentitySurveyNtpPromo);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(double,
                           kChromeAndroidIdentitySurveyNtpPromoProbability);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeAndroidIdentitySurveyNtpSigninButton);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(
    double,
    kChromeAndroidIdentitySurveyNtpSigninButtonProbability);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeAndroidIdentitySurveyWeb);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(double, kChromeAndroidIdentitySurveyWebProbability);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Enables surveys to measure the effectiveness of the identity model.
// These surveys would be displayed after interactions such as signin, profile
// switching, etc. Please keep sorted alphabetically.
// LINT.IfChange
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveyAddressBubbleSignin);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveyDiceWebSigninAccepted);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveyDiceWebSigninDeclined);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveyFirstRunSignin);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveyPasswordBubbleSignin);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveyProfileMenuDismissed);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveyProfileMenuSignin);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveyProfilePickerAddProfileSignin);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveySigninInterceptProfileSeparation);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveySigninPromoBubbleDismissed);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveySwitchProfileFromProfileMenu);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveySwitchProfileFromProfilePicker);
// LINT.ThenChange(//chrome/browser/signin/signin_hats_util.cc)
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Controls the duration for which the launch of an identity survey is delayed.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeIdentitySurveyLaunchWithDelay);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta,
                           kChromeIdentitySurveyLaunchWithDelayDuration);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_CHROMEOS)
// If enabled, the primary account consent level on ChromeOS is set to kSignin
// instead of kSync for new profiles.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kChromeOsUseConsentLevelSigninForNewUsers);
#endif  // BUILDFLAG(IS_CHROMEOS)

// Clears the prefs registered with
// `user_prefs::PrefRegistrySyncable::CLEAR_ON_SIGNOUT` when the primary account
// is removed or replaced. Enabled by default; kept as a kill switch.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kClearPrefsOnSignout);

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
// Feature flag to enable cross-device sign-in.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kCrossDeviceSignin);
// Parameter containing the base URL for cross device sign-in.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<std::string> kCrossDeviceSigninUrl;
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_IOS)
// Feature flag to dismiss modal dialogs before presenting the cross-device
// sign-in UI.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kCrossDeviceSigninDismissModals);
#endif  // BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Feature flag to enable cross-device sign-in promo.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kCrossDeviceSigninFromDesktop);
// Parameter containing the base URL for cross device sign-in from desktop.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<std::string> kCrossDeviceSigninFromDesktopUrl;
// Param to control if the "New" badge should be shown.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<bool> kCrossDeviceSigninFromDesktopNewBadge;
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Returns true if the cross-device sign-in from desktop feature is enabled.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
bool IsCrossDeviceSigninFromDesktopEnabled();

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Feature flag to enable follow-up entry points for the cross-device sign-in
// promo.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kCrossDeviceSigninFromDesktopFollowup);
// Param to control if the cross-device sign-in QR code bubble is enabled from
// the What's New page.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<bool> kCrossDeviceSigninFromDesktopWhatsNew;
// Param to control if the cross-device sign-in QR code promo is enabled after
// saving a bookmark.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<bool> kCrossDeviceSigninFromDesktopBookmarkSave;
// Param to control if the cross-device sign-in QR code promo is enabled after
// saving a password.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<bool> kCrossDeviceSigninFromDesktopPasswordSave;
// Param to control if the cross-device sign-in QR code promo is enabled after
// saving an address.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<bool> kCrossDeviceSigninFromDesktopAddressSave;
// Param to control if the cross-device sign-in QR code promo is enabled after
// saving a payment method.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<bool> kCrossDeviceSigninFromDesktopPaymentSave;

// Kill switch for recording the cross-device sign-in promo eligibility
// (`Signin.CrossDeviceSigninPromo.ShouldShowResult.*`) even when the entry
// point is disabled by its feature flags. Enabled by default; disabling it
// removes that logging and leaves the promo behavior unchanged.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kCrossDeviceSigninPromoEligibilityLogging);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Kill switch for processing Dice ENABLE_SYNC responses only for outermost
// main frame requests (including subresource requests initiated by an
// outermost main frame). 
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kDiceEnableSyncResponseHeaderOutermostMainFrameOnly);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Feature flag to send `version=2` in the `X-Chrome-ID-Consistency-Request`
// header. This signals to Gaia that Chrome supports semicolon-separated (`';'`)
// key=value pairs in the `X-Chrome-ID-Consistency-Response` header.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kDiceHeaderVersion2);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Killswitch for sanitizing the URL when moving an intercepted tab to the
// destination profile (new or existing). When enabled, navigates Gaia URLs to
// an HTTPS google.<TLD> or youtube.<TLD> continue URL on a standard port if
// present, or falls back to the New Tab Page (including for non-HTTP(S) URLs).
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kDiceInterceptSanitizeGaiaUrl);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Feature flag for the Linked Accounts request header support.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kDiceLinkedAccounts);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// When enabled, Dice sign-out response headers are only processed
// for outermost main frame requests (including subresource requests
// initiated by an outermost main frame).
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kDiceSignoutResponseHeaderOutermostMainFrameOnly);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
// When enabled, the "Add account to device" options are disabled if the device
// doesn't allow adding accounts (the DISALLOW_MODIFY_ACCOUNTS user restriction
// is set). If such a device also has no accounts, sign-in isn't supported, so
// the sign-in promos are hidden.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kDisableAddAccountWhenRestricted);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Controls whether the First Run animations are disabled or not. If the feature
// is enabled, animations in the First Run are disabled, otherwise they're
// enabled. It should be only used for the testing purposes (e.g. pixel tests)
// and always disabled by default.
//
// NOTE: The tests must setup this feature in advance before the First Run flow
// starts, otherwise the animations will start.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kDisableFirstRunAnimationsForTesting);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_ANDROID)
// Opens the desktop-like profile menu from the toolbar sign-in button on all
// form factors, not only on Desktop Android. Requires
// `kSigninButtonProfileMenu`. For testing purposes only (exposed as
// chrome://flags/#enable-account-menu).
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAccountMenu);
#endif  // BUILDFLAG(IS_ANDROID)

// Enables fetching and storing preview data for signed-in accounts.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAccountPreviewData);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<base::TimeDelta>
    kAccountPreviewDataPeriodicRefreshTiming;
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta,
                           kAccountPreviewData429RateLimitDuration);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<bool> kAccountPreviewDataPersistAccounts;

COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAccountPreviewDataFetchOptimizations);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kAccountPreviewDataReducedTypes);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kAccountPreviewDataPreconnect);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kAccountPreviewDataMediumPriority);

COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAccountPreviewEntityPreviews);

// Controls whether storing and exposing the preferred account when offering
// signed-out users to sign in is enabled. This flag has no effect if
// `kEnableAccountPreviewData` is not enabled.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAccountPreviewPreferredAccount);
// Feature parameters for quartile classification thresholds of sync data
// counts used in preferred account heuristics. Used with
// `kEnableAccountPreviewPreferredAccount`.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kPasswordsQ1Threshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kPasswordsMedianThreshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kPasswordsQ3Threshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kBookmarksQ1Threshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kBookmarksMedianThreshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kBookmarksQ3Threshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kAutofillQ1Threshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kAutofillMedianThreshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kAutofillQ3Threshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kAutofillWalletMetadataQ1Threshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kAutofillWalletMetadataMedianThreshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kAutofillWalletMetadataQ3Threshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kReadingListQ1Threshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kReadingListMedianThreshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kReadingListQ3Threshold);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kExtensionsQ1Threshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kExtensionsMedianThreshold);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(size_t, kExtensionsQ3Threshold);
#endif

// Controls followup features for preferred account preview (new promos, and
// updated strings). This flag has no effect if
// `kEnableAccountPreviewPreferredAccount` is not enabled.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAccountPreviewPreferredAccountFollowup);

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
// Controls whether preferred account selection is enabled in the First Run
// Experience (FRE).
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAccountPreviewPreferredAccountFRE);
// Maximum duration the FRE waits for an ongoing preferred account computation
// to update the selected account.
// TODO(crbug.com/580849527): Rename to more generic name.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta,
                           kAccountPreviewPreferredAccountFREFetchTimeout);
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Controls whether preferred account preview personalization is enabled for
// sign-in interceptions. This flag has no effect if
// `kEnableAccountPreviewPreferredAccount` is not enabled.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAccountPreviewPreferredAccountIntercept);
// Maximum duration the sign-in interception waits for an ongoing preferred
// account computation to personalize the interception bubble.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(
    base::TimeDelta,
    kAccountPreviewPreferredAccountInterceptFetchTimeout);
#endif

// Controls whether storing and exposing the preferred account when offering
// signed-in users to switch accounts is enabled. This flag has no effect if
// `kEnableAccountPreviewData` is not enabled.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAccountPreviewSwitchingAccount);
// When true, skips cooldowns and per-account-pair throttling limits for the
// account switching promo. Used for manual testing only.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool,
                           kEnableAccountPreviewSwitchingAccountSkipCooldown);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Experiment arm for Desktop Smart Account Switching, controlling the behavior
// when the user accepts the startup switching prompt.
enum class AccountPreviewSwitchingAccountDesktopArm {
  // Arm 1: Switch the current profile's primary account in place (with a 7-day
  // switch-back option in the Profile Menu).
  kInProfileSwitch,
  // Arm 2: Create a new Chrome profile signed into the target account.
  kNewProfile,
};
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(AccountPreviewSwitchingAccountDesktopArm,
                           kAccountPreviewSwitchingAccountDesktopArm);
// Returns whether the Desktop Smart Account Switching experiment is configured
// to create a new profile (Arm 2) rather than switch in place (Arm 1).
COMPONENT_EXPORT(SIGNIN_SWITCHES)
bool IsAccountPreviewSwitchingAccountNewProfileArm();
// Delay after refresh tokens finish loading for an eligible profile before
// `AccountSwitchingManager` attempts to show the cold-startup account switching
// promo.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta,
                           kAccountPreviewSwitchingAccountStartupDelay);
// Maximum number of times the user can switch back via the Arm 1 Profile Menu
// switch-back row during a switch-back window. Only applicable on
// `AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch` (no-op on
// `kNewProfile`). Negative values (the default) mean unlimited switch-backs
// within the 7-day window (while still counting completed switch-backs in
// `SigninPrefs`); 0 disables switch-back; positive values cap switch-backs to
// that count.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(int,
                           kAccountPreviewSwitchingAccountMaxSwitchBackCount);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
// Enables the use of 1P app account information on Android in preferred account
// computation.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAccountPreviewUseAppAccount);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta,
                           kAccountPreviewAppAccountExpirationDuration);
#endif

#if BUILDFLAG(IS_ANDROID)
// Whether activityless sign-in should be used for all entry points.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableActivitylessSigninAllEntryPoint);
#endif

#if BUILDFLAG(IS_ANDROID)
// After an account is added via the ADD_SESSION header it will be redirected to
// the specified URL.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAddSessionRedirect);
#endif

// Enables the AI subscription level decorative ring around the user's avatar.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableAiSubscriptionAvatarRing);

#if BUILDFLAG(IS_IOS)
// Features to enable using the ASWebAuthenticationSession to add accounts to
// device.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableASWebAuthenticationSession);
#endif

#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableBoundSessionCredentials);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<std::string>
    kEnableBoundSessionCredentialsExclusiveRegistrationPath;
COMPONENT_EXPORT(SIGNIN_SWITCHES)
bool IsBoundSessionCredentialsEnabled(const PrefService* profile_prefs);
#endif  // BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableChromeRefreshTokenBinding);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
bool IsChromeRefreshTokenBindingEnabled(const PrefService* profile_prefs);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableChromeRefreshTokenBindingEs384);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableChromeRefreshTokenBindingUpgrade);
enum class RefreshTokenBindingUpgradeType {
  kDarkLaunch,
  kLiveLaunch,
};
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(RefreshTokenBindingUpgradeType,
                           kRefreshTokenBindingUpgradeType);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableCookieBindingCookieUpgrade);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(std::string, kCookieBindingUpgradeSessionId);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableMtlsTokenBinding);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableOAuthMultiloginCookiesBinding);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableOAuthMultiloginCookiesBindingServerExperiment);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kOAuthMultiloginCookieBindingEnforced);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableOAuthMultiloginStandardCookiesBinding);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(
    kEnableOAuthMultiloginStandardCookiesBindingForSecondaryPartitions);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableOAuthMultiloginYoutubeCookiesBinding);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(bool, kOAuthMultiloginYoutubeCookieBindingEnforced);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableSearchAIModeSigninPromo);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<base::TimeDelta>
    kSearchAIModePromoPageLoadDelay;
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<base::TimeDelta> kSearchAIModePromoFrequency;
#endif

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnableWebSigninLoadingDialog);
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// This feature controls showing the visually refreshed enterprise signin
// dialogs, i.e. all the screens served by `ManagedUserProfileNoticeUI`
// (enterprise profile welcome/creation, OIDC and the device signals
// disclaimer). This feature is no-op if `kFirstRunDesktopRefresh` is disabled.
//
// This is a chained launch: these dialogs ship after the rest of the first run
// desktop refresh, and are held back in the search engine choice screen
// regions until `kFirstRunDesktopChoiceScreenRefresh` is enabled, so that
// users never see them refreshed next to a non-refreshed flow.
//
// Clients should never use this feature directly to determine if the
// refresh is enabled, they should use
// `IsEnterpriseSigninDialogsRefreshEnabled()` instead.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kEnterpriseSigninDialogsRefresh);
// A helper function to determine if the enterprise signin dialogs refresh is
// enabled (see `kEnterpriseSigninDialogsRefresh`, `kFirstRunDesktopRefresh` and
// `kFirstRunDesktopChoiceScreenRefresh` flags).
COMPONENT_EXPORT(SIGNIN_SWITCHES)
bool IsEnterpriseSigninDialogsRefreshEnabled(
    bool is_in_search_engine_choice_region);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
// Controls whether the navigation performed by
// `chrome.identity.launchWebAuthFlow` is attributed with the extesion's origin.
// Introduced as a kill switch.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kExtensionWebAuthFlowInitiatorOrigin);
#endif

// Feature flag to fetch Account Capabilities on restart. UserInfo is not
// affected and keeps being refreshed only when invalid or stale.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kFetchAccountCapabilitiesOnRestart);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// This feature controls running visually refreshed first run and profile
// creation flows, including the choice screen, for users in search engine
// choice screen regions. This feature is no-op if `kFirstRunDesktopRefresh` is
// disabled.
//
// Clients should never use this feature directly to determine if the
// refresh is enabled, they should use `IsFirstRunDesktopRefreshEnabled()`
// instead.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kFirstRunDesktopChoiceScreenRefresh);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// This feature controls running visually refreshed first run and profile
// creation flows for users outside of the search engine choice regions. To
// enable the refresh in search engine choice screen regions,
// `kFirstRunDesktopChoiceScreenRefresh` needs to be enabled as well.
//
// Clients should never use this feature directly to determine if the
// refresh is enabled, they should use `IsFirstRunDesktopRefreshEnabled()`
// instead.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kFirstRunDesktopRefresh);
// A helper function to determine if the first run desktop refresh is enabled
// (see `kFirstRunDesktopRefresh` and `kFirstRunDesktopChoiceScreenRefresh`
// flags).
COMPONENT_EXPORT(SIGNIN_SWITCHES)
bool IsFirstRunDesktopRefreshEnabled(bool is_in_search_engine_choice_region);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// A HaTS survey flag for the survey to gather user feedback after the changes
// introduced with `kFirstRunDesktopRefresh`.
//
// NOTE: Only signed-in (excluding enterprise) users are eligible for this
// survey.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kFirstRunDesktopRefreshSurvey);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// It enables the first run revamp (introduce new UIs and additional effects).
// This feature is no-op if `kFirstRunDesktopRefresh` is disabled.
//
// Clients should never use this feature directly to determine if the
// revamp is enabled, they should use `IsFirstRunDesktopRevampEnabled`
// instead.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kFirstRunDesktopRevamp);
// A helper function to determine if the first run desktop revamp is enabled
// (see `kFirstRunDesktopRevamp`, `kFirstRunDesktopRefresh` and
// `kFirstRunDesktopChoiceScreenRefresh` flags).
COMPONENT_EXPORT(SIGNIN_SWITCHES)
bool IsFirstRunDesktopRevampEnabled(bool is_in_search_engine_choice_region);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// A HaTS survey flag for the survey to gather user feedback after the changes
// introduced with `kFirstRunDesktopRevamp` for users who are not eligible for
// the Feature Showcase.
//
// NOTE: Only signed-in (excluding enterprise) users are eligible for this
// survey.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kFirstRunDesktopRevampNoFeatureShowcaseSurvey);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Killswitch for the sound experience in the first run desktop revamp.
// This feature is no-op if `kFirstRunDesktopRevamp` is disabled.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kFirstRunDesktopRevampSound);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// A HaTS survey flag for the survey to gather user feedback after the changes
// introduced with `kFirstRunDesktopRevamp` for users who are eligible for the
// Feature Showcase.
//
// NOTE: Only signed-in (excluding enterprise) users are eligible for this
// survey.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kFirstRunDesktopRevampSurvey);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kForceHistoryOptInScreen);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kForceShowWebSigninLoadingDialog);
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kForceStartupSigninPromo);
#endif

#if BUILDFLAG(IS_ANDROID)
// Enables the state-machine implementation of FullscreenSigninMediator.
// Exposed to Java as a CachedFlag because FullscreenSigninCoordinator may be
// created before native initialization.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kFullscreenSigninMediatorStateMachine);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
// TODO(crbug.com/408962000): This feature is going to be used after clients
// have the required information in local storage.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kFullscreenSignInPromoUseDate);
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE_PARAM(int, kFullscreenSignInPromoUseDateInterval);
#endif

// When enabled, AccountInfo is required to have a CoreAccountId which is also
// guaranteed to be a Gaia Id.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kGaiaAccountIdEnforcement);

// Lets signed-in users change their account profile picture using the Google
// Account profile picture picker. On Android, the avatar in account settings
// gets an edit badge and opens the picker.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kGaiaAndAvatarCustomization);

#if BUILDFLAG(IS_IOS)
// Feature to handle mdm errors on Enterprise and EDU accounts
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kHandleMdmErrorsForDasherAccounts);
#endif  // BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_ANDROID)
// Feature to handle MDM errors on managed accounts on Android.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kHandleMdmErrorsForDasherAccountsOnAndroid);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Controls the MagiChrome passkey sign-in experiment. The active flow is
// selected by the `flow_type` param below.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kMagiChromePasskeySignIn);
// Controls which client flow is active. The client only acts on "autofill";
// any other value means no client passkey UI.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<std::string> kMagiChromePasskeySignInFlowType;
// Numeric Gaia experiment arm, forwarded to Gaia as the
// `magichrome_fre_exp_branch` URL query parameter. Arms start at 1; the
// default 0 (also used for unset or non-integer values) forwards nothing.
// Each Finch arm must set this consistently with `flow_type`.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
extern const base::FeatureParam<int> kMagiChromePasskeySignInGaiaExpBranch;
// Returns true if the MagiChrome passkey sign-in Autofill flow is active.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
bool IsMagiChromePasskeyAutofillEnabled();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
// Allow to switch the source of truth for accounts from AccountManagerFacade to
// IdentityManager.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kMakeIdentityManagerSourceOfAccounts);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kMakeIdentityManagerSourceOfAccountsPart2);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kMakeIdentityManagerSourceOfAccountsPart3);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Measures alignment between Chrome's signed-in primary account and Google web
// account usage on Desktop profiles to inform account switching decisions,
// emitting daily aggregate UMA metrics. Enabled by default; kept as a kill
// switch.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kMeasureGoogleWebAccountAlignment);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kMigrateAccountManagerDelegate);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_IOS)
// Migrates primary account reauthentication flows from `SigninCoordinator` to
// `SigninReauthCoordinator`.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kMigrateToSigninReauthCoordinator);
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// It enables the pre first run desktop refresh (changes to the onboarding flow
// prior to the core first run).
//
// No-op if previous milestone flags are disabled (see
// `kFirstRunDesktopRefresh`, `kFirstRunDesktopChoiceScreenRefresh`,
// `kFirstRunDesktopRevamp`).
//
// Clients should never use this feature directly to determine if the
// refresh is enabled, they should use `IsPreFirstRunDesktopRefreshEnabled`
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kPreFirstRunDesktopRefresh);
// A helper function to determine if the pre first run desktop refresh is
// enabled (see `kPreFirstRunDesktopRefresh`, `kFirstRunDesktopRevamp`,
// `kFirstRunDesktopRefresh` and `kFirstRunDesktopChoiceScreenRefresh` flags).
COMPONENT_EXPORT(SIGNIN_SWITCHES)
bool IsPreFirstRunDesktopRefreshEnabled();
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// A HaTS survey flag for the survey to gather user feedback after the changes
// introduced with `kPreFirstRunDesktopRefresh` for users who are not eligible
// for the Feature Showcase.
//
// NOTE: Only signed-in (excluding enterprise) users are eligible for this
// survey.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kPreFirstRunDesktopRefreshNoFeatureShowcaseSurvey);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// A HaTS survey flag for the survey to gather user feedback after the changes
// introduced with `kPreFirstRunDesktopRefresh` for users who are eligible for
// the Feature Showcase.
//
// NOTE: Only signed-in (excluding enterprise) users are eligible for this
// survey.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kPreFirstRunDesktopRefreshSurvey);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Experimenting with changing the secondary CTA for FRE and new profile
// creation.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kProfileCreationDeclineSigninCTAExperiment);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kProfilesReordering);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Re-authentication (mainly in the sign-in pending state) opens Gaia's
// `/AccountChooser` with `ptc=1` instead of `/AddSession`, skipping the email
// page.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kReauthSkipIdentifierPage);

// Follow-up to `kReauthSkipIdentifierPage` covering supervised user
// pending-state re-authentication (`ptc=1`) and split fallback metrics.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kReauthSkipIdentifierPageFollowup);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Kill switch for recording and migrating the primary account last sign-in
// timestamp in `SigninPrefs`.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kRecordChromeLastSigninTime);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Replaces the chrome://settings/manageProfile page with the profile
// customization dialog. Do not check this feature directly, use
// `IsManageProfileDialogEnabled()`.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kReplaceManageProfileWithDialog);
// Returns whether the profile customization dialog replaces the
// chrome://settings/manageProfile page.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
bool IsManageProfileDialogEnabled();
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if !BUILDFLAG(IS_ANDROID)
// Kill switch for Device Management Service OAuth scope.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kRestrictDeviceManagementServiceOAuthScope);
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSearchAIModeSignInPromoSelfDismissal);
#endif

#if BUILDFLAG(IS_ANDROID)
// When enabled, the SecondaryGoogleAccountSigninAllowed policy is honored on
// Android: if the policy is set to false, Chrome asks Google web properties
// (via the X-Chrome-Connected header) not to offer adding another account.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSecondaryGoogleAccountsSigninAllowedOnAndroid);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
// Opens a desktop-like profile menu from the toolbar sign-in button on Desktop
// Android.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSigninButtonProfileMenu);

// Shows an error card in the profile menu on Desktop Android.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSigninButtonProfileMenuErrorCard);

// Enables fast-follow enhancements and visual adjustments for the desktop-like
// profile menu on Desktop Android.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSigninButtonProfileMenuRefinements);
#endif  // BUILDFLAG(IS_ANDROID)

// Enables the new visual design for the profile switch interception bubble,
// aligning it with the V2 style used for new profiles. Used in
// dice_web_signin_intercept_handler.cc.
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSigninInterceptGraphicUpdate);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Uses the Material Next theme for the signin promo.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSignInPromoMaterialNextUI);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Killswitch for restricting the signin::URLLoaderThrottle to navigation
// requests on Dice platforms. When disabled, the throttle is also attached to
// browser-initiated non-navigation requests.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSigninURLLoaderThrottleNavigationOnly);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

// Feature flag used for testing purposes only:
//
// Set this flag to force the flow off on Windows 10 (a lot of bots run on
// Windows 10) - to avoid having generic tests having a per platform
// expectations.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSigninWindows10DepreciationStateBypassForTesting);
// Set this flag to force the flow on any platform.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSigninWindows10DepreciationStateForTesting);
COMPONENT_EXPORT(SIGNIN_SWITCHES) bool IsSigninWindows10DepreciationState();

#if BUILDFLAG(IS_ANDROID)
// Kill-switch for signing out the primary account on Android when
// `prefs::kSigninAllowed` is false (e.g., `BrowserSignin=0`).
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSignOutWhenSigninNotAllowed);
#endif  // BUILDFLAG(IS_ANDROID)

// When enabled, /ListAccounts is not sent if there are no cookies for the Gaia
// origin, as the response would contain no accounts.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSkipListAccountsWithoutGaiaCookies);

#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSmartEmailLineBreaking);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kStableDeviceId);
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Killswitch for stripping the Dice response header
// (X-Chrome-ID-Consistency-Response) from Gaia responses delivered to
// extensions.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kStripDiceResponseHeaderForExtensions);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Kill switch for displaying sign-in errors in the profile picker.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSupportErrorsInProfilePicker);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_ANDROID)
// When enabled, Chrome on Android enforces the RestrictSigninToPattern
// enterprise policy. Accounts that don't match the pattern can't become the
// primary account, and a primary account that stops matching is signed out.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSupportRestrictSigninToPatternPolicy);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Enables signin interception for web sign-in in popup windows.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSupportSigninInterceptionInPopups);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSupportWebSigninAddSession);
#endif  // BUILDFLAG(IS_ANDROID)

// This gates the new single-model approach where account bookmarks are stored
// in separate permanent folders in BookmarkModel. The flag controls whether
// BOOKMARKS datatype is enabled in the transport mode.
// TODO(crbug.com/40943550): Remove this.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kSyncEnableBookmarksInTransportMode);

#if BUILDFLAG(IS_IOS)
// When enabled, `AccountTrackerService` tracks all accounts on the device
// rather than only accounts assigned to the current profile. Requires
// `kUseAccountInfoFetcherIos` to be enabled as well.
// Do not check this feature directly; use
// `IsTrackAllDeviceAccountsIosEnabled()` instead.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kTrackAllDeviceAccountsIos);
// Returns whether both `kUseAccountInfoFetcherIos` and
// `kTrackAllDeviceAccountsIos` are enabled.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
bool IsTrackAllDeviceAccountsIosEnabled();
#endif  // BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_CHROMEOS)
// If enabled, undoes the effect of kChromeOsUseConsentLevelSigninForNewUsers
// by reverting the consent level to kSync.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kUndoChromeOsUseConsentLevelSignin);
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_IOS)
// Feature flag to use the AccountInfoFetcherIos.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kUseAccountInfoFetcherIos);
#endif

#if BUILDFLAG(IS_ANDROID)
// Additional gate for user policy registration and download based on user
// accepting account management.
COMPONENT_EXPORT(SIGNIN_SWITCHES)
BASE_DECLARE_FEATURE(kUserPolicyFetchRequiresAcceptance);
#endif  // BUILDFLAG(IS_ANDROID)

// keep-sorted end

}  // namespace switches

#endif  // COMPONENTS_SIGNIN_PUBLIC_BASE_SIGNIN_SWITCHES_H_
