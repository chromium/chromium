// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIRST_RUN_MODEL_FIRST_RUN_METRICS_H_
#define IOS_CHROME_BROWSER_FIRST_RUN_MODEL_FIRST_RUN_METRICS_H_

@protocol FirstRunMetricsDelegate
// A callback function to whichever object is keeping track of whether
// a user has attempted to sign in during First Run Sign-in flow.
- (void)setSignInAttempted;
@end

namespace first_run {

// Histogram for first run stage. Related to `enum FirstRunStage`.
extern const char kFirstRunStageHistogram[];

// Histograms for the post-First Run deferred screen sequence (`kFREAblation`).
extern const char kDeferredFirstRunStageHistogram[];
extern const char kDeferredFirstRunDaysSinceFirstRunWhenShownHistogram[];
extern const char kDeferredFirstRunScreenRemovedHistogram[];

// Reason a deferred First Run screen was pruned from
// `prefs::kFirstRunDeferredScreens` without being shown. Logged to
// `IOS.DeferredFirstRun.ScreenRemoved` as
// `IOSDeferredFirstRunScreenRemovedReason`.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(IOSDeferredFirstRunScreenRemovedReason)
enum class DeferredFirstRunScreenRemovedReason {
  // `ScreenType::kHistorySync` removed because no primary account is signed in.
  kHistorySyncNotSignedIn = 0,
  // `ScreenType::kHistorySync` removed because History & Tabs sync is already
  // enabled.
  kHistorySyncAlreadyOptedIn = 1,
  // `ScreenType::kHistorySync` removed because sync, or the History or Tabs
  // sync type, is disabled by enterprise policy.
  kHistorySyncForbiddenByPolicies = 2,
  // `ScreenType::kHistorySync` removed because optional History Sync prompts
  // were declined too recently or too often.
  kHistorySyncDeclinedTooOften = 3,
  // `ScreenType::kDefaultBrowserPromo` removed because Chrome is likely already
  // the default browser.
  kDefaultBrowserAlreadyDefault = 4,
  // Lens promo removed because its feature variation is no longer enabled.
  kLensPromoFeatureDisabled = 5,
  // Lens promo removed because Lens or Lens Overlay was already opened.
  kLensAlreadyOpened = 6,
  kMaxValue = kLensAlreadyOpened,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ios/enums.xml:IOSDeferredFirstRunScreenRemovedReason)

// Histograms for the Default Browser promo device switcher segmentation result
// and latency during First Run.
extern const char kDefaultBrowserPromoSegmentationResultHistogram[];
extern const char kDefaultBrowserPromoSegmentationLatencySuccessHistogram[];
extern const char kDefaultBrowserPromoSegmentationLatencyFailureHistogram[];

// Result of the device switcher segmentation classification when evaluating the
// Default Browser promo during the First Run Experience.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(IOSFirstRunDefaultBrowserPromoSegmentationResult)
enum class DefaultBrowserPromoSegmentationResult {
  // The segmentation result was not ready (e.g. timed out).
  kNotReady = 0,
  // The user was classified as not an Android switcher.
  kNotAndroidSwitcher = 1,
  // The user was classified as an Android switcher.
  kAndroidSwitcher = 2,
  // The segmentation classification failed.
  kFailed = 3,
  kMaxValue = kFailed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ios/enums.xml:IOSFirstRunDefaultBrowserPromoSegmentationResult)

// The different ways to interact with the sign-in flow during First Run.
enum SignInAttemptStatus {
  // The user did not attempt to sign in.
  NOT_ATTEMPTED,
  // The user attempted to sign in.
  ATTEMPTED,
  // Sign-in was not shown because it was disabled by policy.
  SKIPPED_BY_POLICY,
  // Sign-in is not supported (Chromium).
  NOT_SUPPORTED,
};

// The different First Run Chrome Login outcomes for users. This is mapped to
// the FirstRunSignInResult enum in enums.xml for metrics.
enum SignInStatus {
  // User skipped sign in by clicking on Skip at the first opportunity.
  SIGNIN_SKIPPED_QUICK,
  // User signed in to Chrome successfully at First Run.
  SIGNIN_SUCCESSFUL,
  // User attempted to sign in, but gave up by clicking on Skip after trying.
  SIGNIN_SKIPPED_GIVEUP,
  // SSO account exists and user skipped sign in by clicking on Skip at the
  // first opportunity.
  HAS_SSO_ACCOUNT_SIGNIN_SKIPPED_QUICK,
  // SSO account exists and user signed in to Chrome successfully at First Run.
  HAS_SSO_ACCOUNT_SIGNIN_SUCCESSFUL,
  // SSO account exists and user attempted to sign in, but gave up by clicking
  // on Skip after trying.
  HAS_SSO_ACCOUNT_SIGNIN_SKIPPED_GIVEUP,
  // Sentinel file marks the successful completion of First Run. This records
  // the cases where sentinel creation failed. In most likelihood, user will
  // go through First Run again at the next launch - deprecated.
  SENTINEL_CREATION_FAILED,
  // Sign-in was skipped because it is disabled by policy.
  SIGNIN_SKIPPED_POLICY,
  // Sign-in is not supported (Chromium).
  SIGNIN_NOT_SUPPORTED,
  // Number of First Run states.
  SIGNIN_SIZE
};

// Starting with iOS 6, Mobile Safari supports Smart App Banners which
// can direct users into AppStore to download another app and then launches
// the freshly installed app. This UMA histogram tracks the number of
// Chrome application launched for the first time (First Run) as the
// result of -openURL: call by another application. Note that there is no
// 100%-sure way of telling if a launch is due to Smart App Banners.
enum ExternalLaunch {
  // Chrome was launched for the first time from Mobile Safari and there is
  // sufficient evidence (e.g. via URL parameters) that it was the result of
  // a Smart App Banner.
  LAUNCH_BY_SMARTAPPBANNER,
  // Chrome was launched for the first time from Mobile Safari, but there is
  // not sufficient indicator to show that it was launched as a result of a
  // click on Smart App Banner.
  LAUNCH_BY_MOBILESAFARI,
  // Chrome was launch for the first time by some other applications.
  LAUNCH_BY_OTHERS,
  // Number of ways that Chrome was launched for the first time.
  LAUNCH_SIZE
};

// The different stages of the first run experience. This is mapped to the
// FirstRunStageResult enum in enums.xml for metrics.
enum FirstRunStage {
  // The first run experience has started.
  kStart = 0,
  // The first run experience has completed.
  kComplete = 1,
  // Sync screen is shown.
  // kSyncScreenStart_DEPRECATED = 2,
  // Sync screen is closed with sync.
  // kSyncScreenCompletionWithSync_DEPRECATED = 3,
  // Sync screen is closed without sync.
  // kSyncScreenCompletionWithoutSync_DEPRECATED = 4,
  // Sync screen is closed when user taps on advance sync settings button.
  // kSyncScreenCompletionWithSyncSettings_DEPRECATED = 5,
  // SignIn screen is shown.
  // kSignInScreenStart_DEPRECATED = 6,
  // SignIn screen is closed with sign in.
  // kSignInScreenCompletionWithSignIn_DEPRECATED = 7,
  // SignIn screen is closed without sign in.
  // kSignInScreenCompletionWithoutSignIn_DEPRECATED = 8,
  // Default browser screen is shown.
  kDefaultBrowserScreenStart = 9,
  // Default browser screen is closed with opening Settings.app.
  kDefaultBrowserScreenCompletionWithSettings = 10,
  // Default browser screen is closed without opening Settings.app.
  kDefaultBrowserScreenCompletionWithoutSettings = 11,
  // Welcome+SignIn screen is shown.
  kWelcomeAndSigninScreenStart = 12,
  // Welcome+SignIn screen is closed with sign in.
  kWelcomeAndSigninScreenCompletionWithSignIn = 13,
  // Welcome+SignIn screen is closed without sign in.
  kWelcomeAndSigninScreenCompletionWithoutSignIn = 14,
  // Sync screen is shown.
  // kTangibleSyncScreenStart_DEPRECATED = 15,
  // Sync screen is closed with sync.
  // kTangibleSyncScreenCompletionWithSync_DEPRECATED = 16,
  // Sync screen is closed without sync.
  // kTangibleSyncScreenCompletionWithoutSync_DEPRECATED = 17,
  // History Sync screen is shown.
  kHistorySyncScreenStart = 18,
  // History Sync screen is closed with history sync enabled.
  kHistorySyncScreenCompletionWithSync = 19,
  // History Sync screen is closed without history sync enabled.
  kHistorySyncScreenCompletionWithoutSync = 20,
  // The Search Engine Choice screen is shown.
  kSearchEngineChoiceScreenStart = 21,
  // The Search Engine Choice screen is closed with a Search Engine Choice
  // selected.
  kSearchEngineChoiceScreenCompletionWithSelection = 22,
  // The Search Engine Choice screen is closed without a Search Engine Choice
  // selected.
  // DEPRECATED: It is not possible to complete the search engine choice screen
  // without a selection.
  // kSearchEngineChoiceScreenCompletionWithoutSelection = 23,
  // The FRE is interrupted due to a Chrome shutdown.
  kFirstRunInterrupted = 24,
  // The Best Features screens are shown.
  kBestFeaturesExperienceStart = 25,
  // The Best Features screens are completed by exiting through the main screen.
  kBestFeaturesExperienceCompletionThroughMainScreen = 26,
  // The Best Features screens are completed by exiting through a detail screen.
  kBestFeaturesExperienceCompletionThroughDetailScreen = 27,
  // Interactive Lens screen shown.
  kInteractiveLensStart = 28,
  // Interactive Lens screen completed after interaction with Lens.
  kInteractiveLensCompletionWithInteraction = 29,
  // Interactive Lens screen completed without interaction with Lens.
  kInteractiveLensCompletionWithoutInteraction = 30,
  // Lens animated promo screen shown.
  kAnimatedLensPromoStart = 31,
  // Lens animated promo screen completed by tapping primary action.
  kAnimatedLensPromoCompletionWithAction = 32,
  // Max value of the first run experience stages.
  // kMaxValue should share the value of the highest enumerator.
  kMaxValue = kAnimatedLensPromoCompletionWithAction,
};

}  // namespace first_run

#endif  // IOS_CHROME_BROWSER_FIRST_RUN_MODEL_FIRST_RUN_METRICS_H_
