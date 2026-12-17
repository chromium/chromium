// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Feature flags, experiment arm enums, field-trial parameters, and helper
// functions for querying New Tab Page (NTP) and Discover feed feature state on
// iOS. Non-NTP feature flags belong in their own feature directory or in
// `ios/chrome/browser/shared/public/features/`.

#ifndef IOS_CHROME_BROWSER_NTP_PUBLIC_NEW_TAB_PAGE_FEATURE_H_
#define IOS_CHROME_BROWSER_NTP_PUBLIC_NEW_TAB_PAGE_FEATURE_H_

#import <Foundation/Foundation.h>

#import <string>

#import "base/feature_list.h"
#import "base/metrics/field_trial_params.h"

class PrefService;

// Enum to represent arms of feature kFeedSwipeInProductHelp.
enum class FeedSwipeIPHVariation {
  kDisabled,
  kStaticAfterFRE,
  kStaticInSecondRun,
  kAnimated,
};

// Enum to represent arms of feature kNewTabPageUICleanup.
enum class NTPUICleanupVariation {
  kDisabled,
  kTightPadding,
  kMediumPadding,
  kPreferredPadding,
  kFakeboxBackgroundAndShadow,
  kControlPadding,
};

// Defines the arms for the AIM Refactor Experiment.
enum class AimButtonRefactorArm {
  kDisabled = 0,
  // Focuses the composebox with AI Mode enabled when the AIM Quick Action
  // button is tapped.
  kFocusComposeboxAimQuickAction = 1,
  // Present AIM button in the Quick Actions row alongside an image generation
  // mode chip.
  kImageGenerationQuickAction = 2,
  // Present AIM button in the Quick Actions row alongside an attach images
  // chip.
  kAttachImageQuickAction = 3,
  // Present the AIM button as a standalone module beside the Most Visited
  // Tiles. Remove the Quick Actions row from the NTP.
  kAimAsModule = 4,
  // Present the AIM button as a Most Visited Tile. Remove the Quick Actions row
  // from the NTP.
  kAimAsMvt = 5,
  // Remove the AIM button and the Quick Actions row from the NTP.
  kNoChips = 6,
  // Present the AIM button in the Quick Actions row alongside both image
  // generation and attach images chips.
  kGenerateAndAttachQuickActions = 7,
};

#pragma mark - Feature declarations

// Flag to modify the feed header through the server. Enabling this feature on
// its own does nothing; relies on feature parameters.
BASE_DECLARE_FEATURE(kFeedHeaderSettings);

// Flag to override feed settings through the server. Enabling this feature on
// its own does nothing; relies on feature parameters.
BASE_DECLARE_FEATURE(kOverrideFeedSettings);

// Feature flag to enable in-product help for swipe action on the Feed.
BASE_DECLARE_FEATURE(kFeedSwipeInProductHelp);

// Feature flag to handle feed eligibility and state in the new Discover
// eligibility service instead of the new tab page mediator.
BASE_DECLARE_FEATURE(kUseFeedEligibilityService);

// Feature flag to make the height of the NTP Logo and Doodle consistent.
BASE_DECLARE_FEATURE(kConsistentLogoDoodleHeight);

// Feature flag to enable the New Tab Page UI cleanup. The refresh includes
// padding and styling updates.
BASE_DECLARE_FEATURE(kNewTabPageUICleanup);

// Feature flag to place the Most Visited Tiles in the bottom sheet.
BASE_DECLARE_FEATURE(kMVTInBottomSheet);

// Checks if the Most Visited Tiles should be placed in the bottom sheet.
bool IsMVTInBottomSheetEnabled();

// Feature flag to enable custom ephemeral themes on the New Tab Page.
BASE_DECLARE_FEATURE(kNewTabPageEphemeralTheme);

// Checks if the New Tab Page ephemeral theme feature is enabled.
bool IsNTPEphemeralThemeEnabled();

// Enables the AimButtonRefactor feature.
BASE_DECLARE_FEATURE(kAimButtonRefactor);

// Debug flag to add a button in the Add Pinned Site form to reactivate an
// unpinned AIM tile when `AimButtonRefactorArm::kAimAsMvt` is enabled.
BASE_DECLARE_FEATURE(kAimAsMvtDebugReactivate);

#pragma mark - Feature parameters

// A parameter value for the feed's refresh threshold when the feed has already
// been seen by the user.
extern const char kFeedSettingRefreshThresholdInSeconds[];

// A parameter value for the feed's refresh threshold when the feed has not been
// seen by the user.
extern const char kFeedSettingUnseenRefreshThresholdInSeconds[];

// A parameter value for the feed's maximum data cache age.
extern const char kFeedSettingMaximumDataCacheAgeInSeconds[];

// A parameter value for the timeout threshold after clearing browsing data.
extern const char kFeedSettingTimeoutThresholdAfterClearBrowsingData[];

// A parameter value for the feed referrer.
extern const char kFeedSettingDiscoverReferrerParameter[];

// Parameter to indicate which arm of feature kFeedSwipeInProductHelp is
// enabled.
extern const char kFeedSwipeInProductHelpArmParam[];

// Parameter to indicate which arm of the feature kNewTabPageUICleanup is
// enabled.
extern const char kNewTabPageUICleanupArmParam[];

// Parameter to indicate which arm of the feature kAimButtonRefactor is enabled.
extern const char kAimButtonRefactorArmParam[];

// URL parameter for the ephemeral theme Lottie animation.
BASE_DECLARE_FEATURE_PARAM(std::string,
                           kNewTabPageEphemeralThemeAnimationUrlParam);

// JSON string parameter for the ephemeral theme light/dark color mapping.
BASE_DECLARE_FEATURE_PARAM(std::string,
                           kNewTabPageEphemeralThemeAnimationColorMappingParam);

// Seed color parameter for the ephemeral theme.
BASE_DECLARE_FEATURE_PARAM(std::string,
                           kNewTabPageEphemeralThemeSeedColorParam);

// Version parameter for the ephemeral theme configuration.
BASE_DECLARE_FEATURE_PARAM(int, kNewTabPageEphemeralThemeVersionParam);

#pragma mark - Helpers

// Whether the sync promo should be shown on top of the feed.
bool IsDiscoverFeedTopSyncPromoEnabled();

// Whether content suggestions are enabled for supervised users.
bool IsContentSuggestionsForSupervisedUserEnabled(PrefService* pref_service);

// Returns the enabled variation of feature kFeedSwipeInProductHelp.
FeedSwipeIPHVariation GetFeedSwipeIPHVariation();

// YES if the feed visibility is handled by the eligibility service instead of
// the new tab page mediator.
bool UseFeedEligibilityService();

// Whether the AIM button is allowed in NTP.
bool IsAimEnabledInNtp();

// Returns the active arm for the AimButtonRefactor feature.
AimButtonRefactorArm GetAimButtonRefactorArm();

// Whether the NTP quick actions row is enabled.
bool AreNTPQuickActionsEnabled();

// Whether the debug button to reactivate an unpinned AIM MVT tile is enabled.
// Always returns false unless `AimButtonRefactorArm::kAimAsMvt` is active.
bool IsAimAsMvtDebugReactivateEnabled();

// Whether the current AimButtonRefactor arm surfaces the image generation quick
// action chip.
bool IsImageGenerationQuickActionEnabled();

// Whether the current AimButtonRefactor arm surfaces any AIM merchandising
// quick action chips (image generation or attach image).
bool AreAimMerchandisingQuickActionsEnabled();

// Whether the NTP Logo and Doodle should have a consistent height.
bool IsConsistentLogoDoodleHeightEnabled();

// Feature flag to enable the New Tab Page Redesign.
BASE_DECLARE_FEATURE(kNewTabPageRedesign);

// Whether the New Tab Page Redesign is enabled.
bool IsNTPRedesignEnabled();

// Whether the New Tab Page UI cleanup is enabled. Controls the UI updates
// (colors and sizing), while `ShouldApplyNewTabPageUICleanupPadding()` controls
// the padding updates.
bool IsNewTabPageUICleanupEnabled();

// Returns whether the New Tab Page UI cleanup padding updates should be
// applied.
bool ShouldApplyNewTabPageUICleanupPadding();

// Returns whether the updated fakebox background color and shadow should be
// applied.
bool ShouldApplyFakeboxBackgroundAndShadow();

// Returns the enabled variation of feature kNewTabPageUICleanup.
NTPUICleanupVariation GetNewTabPageUICleanupVariation();

#endif  // IOS_CHROME_BROWSER_NTP_PUBLIC_NEW_TAB_PAGE_FEATURE_H_
