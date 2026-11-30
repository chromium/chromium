// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_PUBLIC_FEATURES_FEATURES_H_
#define IOS_CHROME_BROWSER_SHARED_PUBLIC_FEATURES_FEATURES_H_

#import <Foundation/Foundation.h>

#import "base/feature_list.h"
#import "base/metrics/field_trial_params.h"
#import "ios/chrome/browser/ntp/ui_bundled/feed_top_section/notifications_promo_view_constants.h"

enum class FeedActivityBucket;

namespace base {
class TimeDelta;
}  // namespace base

// Test-only: Feature flag used to verify that EG2 can trigger flags. Must be
// always disabled by default, because it is used to verify that enabling
// features in tests works.
BASE_DECLARE_FEATURE(kTestFeature);

// Killswitch to control how Safety Checks are automatically triggered.
// If enabled, the Safety Check Manager can independently initiate Safety
// Checks. If disabled, automatic Safety Check runs must be triggered through
// the Safety Check module in the Magic Stack.
BASE_DECLARE_FEATURE(kSafetyCheckAutorunByManagerKillswitch);

// Killswitch for conditionally hiding the Safety Check module in the Magic
// Stack if no issues are found.
BASE_DECLARE_FEATURE(kSafetyCheckModuleHiddenIfNoIssuesKillswitch);

// Feature flag to enable Shared Highlighting (Link to Text).
BASE_DECLARE_FEATURE(kSharedHighlightingIOS);

// Feature flag to log metrics for the edit menu.
BASE_DECLARE_FEATURE(kIOSBrowserEditMenuMetrics);

// Feature flag to enable the "Level Up" feature.
BASE_DECLARE_FEATURE(kIOSLevelUp);

// Helper function to check if `kIOSLevelUp` is enabled.
bool IsLevelUpEnabled();

// Feature flag to use direct upload for Lens searches.
BASE_DECLARE_FEATURE(kIOSLensUseDirectUpload);

// Feature flag to enable the Lens entrypoint in the home screen widget.
BASE_DECLARE_FEATURE(kEnableLensInHomeScreenWidget);

// Feature flag to enable the Lens entrypoint in the keyboard.
BASE_DECLARE_FEATURE(kEnableLensInKeyboard);

// Feature flag to enable the Lens entrypoint in the new tab page.
BASE_DECLARE_FEATURE(kEnableLensInNTP);

// Feature flag to enable the Lens "Search copied image" omnibox entrypoint.
BASE_DECLARE_FEATURE(kEnableLensInOmniboxCopiedImage);

// Feature flag to enable the Lens View Finder Unified experience
BASE_DECLARE_FEATURE(kEnableLensViewFinderUnifiedExperience);

// Whether to enable loading AIM in the lens result page.
BASE_DECLARE_FEATURE(kLensLoadAIMInLensResultPage);

// Feature to allow landscape support of lens overlay.
BASE_DECLARE_FEATURE(kLensOverlayEnableLandscapeCompatibility);

// Feature flag to add lens overlay navigation to history.
BASE_DECLARE_FEATURE(kLensOverlayNavigationHistory);

// Feature flag to add a custom bottom sheet presentation Lens results.
BASE_DECLARE_FEATURE(kLensOverlayCustomBottomSheet);

// Variations of Composebox.
extern const char kComposeboxParam[];
extern const char kComposeboxParamAllOmniboxEntrypoints[];
// Feature flag to enable UITraitCollection workaround for fixing incorrect
// trait propagation.
BASE_DECLARE_FEATURE(kEnableTraitCollectionWorkAround);

// Feature flag to enable duplicate NTP cleanup.
BASE_DECLARE_FEATURE(kRemoveExcessNTPs);

// Feature flag / Kill Switch for TCRex.
BASE_DECLARE_FEATURE(kTCRexKillSwitch);

// Feature to enable force showing the Contextual Panel entrypoint.
BASE_DECLARE_FEATURE(kContextualPanelForceShowEntrypoint);

bool IsContextualPanelForceShowEntrypointEnabled();

// Feature flag to control the maximum amount of non-modal DB promo impressions
// server-side. Enabled by default to always have a default impression limit
// value.
BASE_DECLARE_FEATURE(kNonModalDefaultBrowserPromoImpressionLimit);

// The default param value for the non-modal DB promo impression limit,
// overridable through Finch. The associated histogram supports a maximum of 10
// impressions.
extern const base::FeatureParam<int>
    kNonModalDefaultBrowserPromoImpressionLimitParam;

// Feature flag for the "Hide Toolbar" button.
BASE_DECLARE_FEATURE(kHideToolbar);

// Returns true if the "Hide Toolbar" button is enabled.
bool IsHideToolbarEnabled();

// Whether the Safety Check Manager can automatically trigger Safety Checks.
bool IsSafetyCheckAutorunByManagerEnabled();

// Whether the Safety Check module is hidden when no issues are found.
bool ShouldHideSafetyCheckModuleIfNoIssues();

// Feature flag enabling Choose from Drive for signed out users.
BASE_DECLARE_FEATURE(kIOSChooseFromDriveSignedOut);

// Feature flag enabling dates long press to enter the Create Calendar event
// ExperienceKit for signed out users.
BASE_DECLARE_FEATURE(kIOSDateToCalendarSignedOut);

// Feature flag enabling the save to photos feature for signed out users.
BASE_DECLARE_FEATURE(kIOSSaveToPhotosSignedOut);

// Feature flag to enable feed background refresh.
// Use IsFeedBackgroundRefreshEnabled() instead of this constant directly.
BASE_DECLARE_FEATURE(kEnableFeedBackgroundRefresh);

// Feature flag to disable the feed.
BASE_DECLARE_FEATURE(kEnableFeedAblation);

// Content Push Notifications Variations.
extern const char kContentPushNotificationsExperimentType[];

// Feature flag to enable the content notifications.
BASE_DECLARE_FEATURE(kContentPushNotifications);

// Feature flag to enable Content Notification Provisional without any
// conditions.
BASE_DECLARE_FEATURE(kContentNotificationProvisionalIgnoreConditions);

// True if Content Notification Provisional is enabled without any conditions.
bool IsContentNotificationProvisionalIgnoreConditions();

// Flag to override delivered NAUs.
BASE_DECLARE_FEATURE(kContentNotificationDeliveredNAU);

// Parameter value for the max number of delivered NAUs to be sent per session.
extern const char kDeliveredNAUMaxPerSession[];

// Feature flag to enable a new illustration in the sync opt-in promotion view.
BASE_DECLARE_FEATURE(kNewSyncOptInIllustration);

// Whether the kNewSyncOptInIllustration feature is enabled.
bool IsNewSyncOptInIllustration();

// Feature flag to disable Lens LVF features.
BASE_DECLARE_FEATURE(kDisableLensCamera);

// Feature flag to enable Lens on iPad.
BASE_DECLARE_FEATURE(kEnableLensOnIPad);

// Feature flag that allows the Auto-deletion feature to clear all downloaded
// files scheduled for deletion on every application startup, regardless of when
// the file was downloaded. This feature is intended for testing-only.
BASE_DECLARE_FEATURE(kDownloadAutoDeletionClearFilesOnEveryStartup);

bool isDownloadAutoDeletionTestingFeatureEnabled();

// YES when the Downloads Auto Deletion feature is enabled.
BASE_DECLARE_FEATURE(kDownloadAutoDeletionFeatureEnabled);

// Whether the kDownloadAutoDeletion feature is enabled.
bool IsDownloadAutoDeletionFeatureEnabled();

// Download List UI feature constants and types.
extern const char kDownloadListUITypeParam[];

// Enum defining the available Download List UI types.
// IMPORTANT: These values must match the parameter strings in about_flags.mm
enum class DownloadListUIType {
  kDefaultUI = 0,  // Use the default iOS download list UI
  kCustomUI = 1,   // Use a custom download list UI implementation
};

// Returns the currently configured Download List UI type based on feature
// parameters.
DownloadListUIType CurrentDownloadListUIType();

// Returns true if the Download List feature is enabled.
bool IsDownloadListEnabled();

// Feature flag to control the download list UI type.
BASE_DECLARE_FEATURE(kDownloadList);

// Feature flag to switch the iOS download list service layer to the new
// paginated, keyset-cursor-backed reader path with an active-records-only
// cache. When disabled, the service falls back to the legacy full-table
// cache + bulk load behavior.
BASE_DECLARE_FEATURE(kDownloadListPagination);

// Returns true if the iOS download list pagination feature is enabled.
bool IsDownloadListPaginationEnabled();

// Feature param under `kEnableFeedBackgroundRefresh` to enable server driven
// background refresh schedule.
extern const char kEnableServerDrivenBackgroundRefreshSchedule[];

// Feature param under `kEnableFeedBackgroundRefresh` to enable recurring
// background refresh schedule.
extern const char kEnableRecurringBackgroundRefreshSchedule[];

// Feature param under `kEnableFeedBackgroundRefresh` for the max age that the
// cache is still considered fresh.
extern const char kMaxCacheAgeInSeconds[];

// Feature param under `kEnableFeedBackgroundRefresh` for the background refresh
// interval in seconds.
extern const char kBackgroundRefreshIntervalInSeconds[];

// Feature param under `kEnableFeedBackgroundRefresh` for the background refresh
// max age in seconds. This value is compared against the age of the feed when
// performing a background refresh. A zero value means the age check is ignored.
extern const char kBackgroundRefreshMaxAgeInSeconds[];

// Whether the Following Feed is enabled on NTP.
bool IsWebChannelsEnabled();

// Whether feed background refresh is enabled.
bool IsFeedBackgroundRefreshEnabled();

// Saves whether any background refresh experiment is enabled. This call
// DCHECKs on the availability of `base::FeatureList`.
void SaveFeedBackgroundRefreshCapabilityEnabledForNextColdStart();

// Sets `timestamp` for key `NSUserDefaultsKey` to be displayed in Experimental
// Settings in the Settings App. This is not available in stable.
void SetFeedRefreshTimestamp(NSDate* timestamp, NSString* NSUserDefaultsKey);

// Returns the override value from Experimental Settings in the Settings App. If
// enabled, all values in Experimental Settings will override all corresponding
// defaults.
bool IsFeedOverrideDefaultsEnabled();

// Whether the background refresh schedule should be driven by server values.
bool IsServerDrivenBackgroundRefreshScheduleEnabled();

// Whether a new refresh should be scheduled after completion of a previous
// background refresh. Not currently used in code.
bool IsRecurringBackgroundRefreshScheduleEnabled();

// Returns the max age that the cache is still considered fresh. In other words,
// the feed freshness threshold.
double GetFeedMaxCacheAgeInSeconds();

// The earliest interval to refresh if server value is not used. This value is
// an input into the DiscoverFeedService.
double GetBackgroundRefreshIntervalInSeconds();

// Returns the background refresh max age in seconds.
double GetBackgroundRefreshMaxAgeInSeconds();

// Whether the feed is disabled.
bool IsFeedAblationEnabled();

// YES when any of the content push notification variations are enabled.
bool IsContentPushNotificationsEnabled();

// Returns the Experiment type from the content push notifications flag.
NotificationsExperimentType ContentNotificationsExperimentTypeEnabled();

// YES when the Content Push Notifications Promo is enabled.
bool IsContentPushNotificationsPromoEnabled();

// YES when the Content Push Notifications Setup List is enabled.
bool IsContentPushNotificationsSetUpListEnabled();

// YES when the Content Provisional Push Notifications are enabled.
bool IsContentPushNotificationsProvisionalEnabled();

// YES when the Content Push Notifications Promo is registered with no UI
// change.
bool IsContentPushNotificationsPromoRegistrationOnly();

// YES when the Content Push Notifications Provisional is registered with no UI
// change.
bool IsContentPushNotificationsProvisionalRegistrationOnly();

// YES when the Content Push Notifications Set Up List is registered with no UI
// change.
bool IsContentPushNotificationsSetUpListRegistrationOnly();

// Whether the liquid glass effect is enabled. Returns true on iOS 26+ if the
// Keyboard Accessory Upgrade feature is enabled (pre KA upgrade code is about
// to be deprecated, so we're not adding liquid glass support to it). Returns
// false otherwise.
bool IsLiquidGlassEffectEnabled();

// Kill switch for disabling the navigations when the application is in
// foreground inactive state after opening an external app.
BASE_DECLARE_FEATURE(kInactiveNavigationAfterAppLaunchKillSwitch);

// Returns whether the current device is an iPhone Duo device.
bool IsDuoDevice();

// Convenience method for determining if Pinned Tabs is enabled.
// The Pinned Tabs feature is fully enabled on standard iPhone and disabled
// on iPad and iPhone Duo.
bool IsPinnedTabsEnabled();

// Feature flag for caching the ios module ranker.

// Feature flag to enable app background refresh.
// Use IsAppBackgroundRefreshEnabled() instead of this constant directly.
BASE_DECLARE_FEATURE(kEnableAppBackgroundRefresh);

// Whether app background refresh is enabled.
bool IsAppBackgroundRefreshEnabled();

// Feature flag to enable the registration of customized UITrait arrays. This
// feature flag is related to the effort to remove invocations of
// 'traitCollectionDidChange' which was deprecated in iOS 17.
BASE_DECLARE_FEATURE(kEnableTraitCollectionRegistration);

// Feature flag to enable displaying blue dot on tools menu button on toolbar.
BASE_DECLARE_FEATURE(kBlueDotOnToolsMenuButton);

// Returns whether `kBlueDotOnToolsMenuButton` is enabled.
bool IsBlueDotOnToolsMenuButtoneEnabled();

// Killswitch for the reauth-first step in AuthenticationFlowInProfile.
BASE_DECLARE_FEATURE(kAuthenticationFlowReauthFirstKillswitch);

// Feature flag to enable Reactivation Notifications.
BASE_DECLARE_FEATURE(kIOSReactivationNotifications);

// Feature param to specify how much time should elapse before a Reactivation
// notification should trigger.
extern const char kIOSReactivationNotificationsTriggerTimeParam[];

// Feature param containing a comma separated list of integers that represent
// cases of the `TipsNotificationType` enum.
extern const char kIOSReactivationNotificationsOrderParam[];

// Returns whether `kIOSReactivationNotifications` is enabled.
bool IsIOSReactivationNotificationsEnabled();

// Variations of expanded Setup List.
extern const char kIOSExpandedSetupListVariationParam[];
extern const char kIOSExpandedSetupListVariationParamSafariImport[];
extern const char kIOSExpandedSetupListVariationParamBackgroundCustomization[];
extern const char kIOSExpandedSetupListVariationParamAllExceptCPE[];
extern const char kIOSExpandedSetupListVariationParamAll[];

// Feature flag to add new items in the Setup List.
BASE_DECLARE_FEATURE(kIOSExpandedSetupList);

bool IsIOSExpandedSetupListEnabled();

// Feature flag to enable Expanded Tips.
BASE_DECLARE_FEATURE(kIOSExpandedTips);

// Feature param containing a comma separated list of integers that represent
// cases of the `TipsNotificationType` enum.
extern const char kIOSExpandedTipsOrderParam[];

// Returns whether `kIOSExpandTips` is enabled.
bool IsIOSExpandedTipsEnabled();

// Feature flag to show an alert to the user when only provisiona notifications
// are allowed.

// Returns whether `kIOSReactivationNotifications` is enabled.

extern const char kFullscreenTransitionSlower[];
extern const char kFullscreenTransitionDefaultSpeed[];
extern const char kFullscreenTransitionFaster[];
extern const char kFullscreenTransitionSpeedParam[];

enum class FullscreenTransitionSpeed {
  kSlower = 0,
  kFaster = 1,
};

FullscreenTransitionSpeed FullscreenTransitionSpeedParam();

bool IsFullscreenTransitionSpeedSet();

// Feature flag to changes the speed of the transition to fullscreen.
BASE_DECLARE_FEATURE(kFullscreenTransitionSpeed);

// Feature flag for switching the toolbar UI to an observer-based architecture.
BASE_DECLARE_FEATURE(kRefactorToolbarsSize);

bool IsRefactorToolbarsSize();

// Feature that disables all IPH messages.
BASE_DECLARE_FEATURE(kIPHAblation);

// Returns true if IPH ablation is enabled.
bool IsIPHAblationEnabled();

// Feature that prevents certain gesture recognition for IPHs.
BASE_DECLARE_FEATURE(kIPHGestureRecognitionAblation);

// Returns true if taps inside the IPH bubble should be ignored.
bool IsIPHGestureRecognitionInsideTapAblationEnabled();

// Returns true if taps outside the IPH bubble should be ignored.
bool IsIPHGestureRecognitionOutsideTapAblationEnabled();

// Returns true if pans outside the IPH bubble should be ignored.
bool IsIPHGestureRecognitionPanAblationEnabled();

// Returns true if swipes during an IPH presentation should be ignored.
bool IsIPHGestureRecognitionSwipeAblationEnabled();

// Returns true if IPH gesture recognizers should set the `cancelsTouchesInView`
// property to YES.
bool ShouldCancelTouchesInViewForIPH();

// Returns true if the IPH gesture recognition improvements are enabled.
bool IsIPHGestureRecognitionImprovementEnabled();

// Feature flags for enhanced One Tap Minimap experiment
// The main feature that controls of these restrictions. Different parameters
// control the different available restrictions.
BASE_DECLARE_FEATURE(kIOSOneTapMiniMapRestrictions);
// A parameter that requires revalidating the address using NSDataDetector.
extern const char kIOSOneTapMiniMapRestrictionCrossValidateParamName[];
extern const base::FeatureParam<bool>
    kIOSOneTapMiniMapRestrictionCrossValidateParam;
// A parameter that requires a higher confidence.
extern const char kIOSOneTapMiniMapRestrictionThreshholdParamName[];
extern const base::FeatureParam<double>
    kIOSOneTapMiniMapRestrictionThreshholdParam;
// A parameter that requires a minimum length for the address.
extern const char kIOSOneTapMiniMapRestrictionMinCharsParamName[];
extern const base::FeatureParam<int> kIOSOneTapMiniMapRestrictionMinCharsParam;
// A parameter that requires a maximum number of sections for the address.
extern const char kIOSOneTapMiniMapRestrictionMaxSectionsParamName[];
extern const base::FeatureParam<int>
    kIOSOneTapMiniMapRestrictionMaxSectionsParam;
// A parameter that the address contains a word (separated by spaces) of at
// least that number of characters.
extern const char kIOSOneTapMiniMapRestrictionLongestWordMinCharsParamName[];
extern const base::FeatureParam<int>
    kIOSOneTapMiniMapRestrictionLongestWordMinCharsParam;
// A parameter that requires having a higher proportion of alphanumerical
// characters.
extern const char kIOSOneTapMiniMapRestrictionMinAlphanumProportionParamName[];
extern const base::FeatureParam<double>
    kIOSOneTapMiniMapRestrictionMinAlphanumProportionParam;

// Returns true if Maps Universal links are enabled (i.e. the current country
// is not in the excluded list).
bool IsMiniMapUniversalLinkEnabled();

// Feature flag to open linkified address in Maps native preview.
BASE_DECLARE_FEATURE(kIOSMiniMapLinkifiedAddress);

// Returns whether notification collision management is enabled.
bool IsNotificationCollisionManagementEnabled();

// Feature flag for enabling notification collision management.
BASE_DECLARE_FEATURE(kNotificationCollisionManagement);

// Feature flag to enable integration with iOS's
// providesAppNotificationSettings.
BASE_DECLARE_FEATURE(kIOSProvidesAppNotificationSettings);

// Feature flag to control whether default status API check and reporting are
// enabled.
BASE_DECLARE_FEATURE(kRunDefaultStatusCheck);

// Feature flag to enable downsampling user-uploaded NTP background images to
// screen size. When disabled (default), images are loaded at full resolution.
BASE_DECLARE_FEATURE(kNTPBackgroundDownsampleImage);

// Returns whether `kRunDefaultStatusCheck` is enabled.
bool IsRunDefaultStatusCheckEnabled();

// Feature flag to highlight the app's features during the FRE.
BASE_DECLARE_FEATURE(kBestOfAppFRE);

extern const base::FeatureParam<std::string> kBestOfAppFREVariantParam;

// Whether the feature to highlight the app's features during the FRE is
// enabled.
bool IsBestOfAppFREEnabled();

// All currently enabled `KBestOfAppFRE` feature variants.
std::vector<std::string> GetBestOfAppFREActiveVariants();

// Whether the Guided Tour variant of `kBestOfAppFRE` is enabled.
bool IsBestOfAppGuidedTourEnabled();

// Whether manual UMA uploads are enabled for the Best Of App feature.
bool IsManualUploadForBestOfAppEnabled();

// Whether the Lens Interactive Promo variant of `kBestOfAppFRE` is enabled.
bool IsBestOfAppLensInteractivePromoEnabled();

// Whether the Lens Animated Promo variant of `kBestOfAppFRE` is enabled.
bool IsBestOfAppLensAnimatedPromoEnabled();

// Whether the Best Features variant of `kBestOfAppFRE` is enabled.
bool IsBestOfAppBestFeaturesEnabled();

// Whether the `kDefaultBrowserPromoPropensityModel` feature is enabled.
bool IsDefaultBrowserPromoPropensityModelEnabled();

// Whether `kDefaultBrowserPromoPropensityModel` is configured to log the model
// result without suppressing promo display.
bool IsLogDefaultBrowserPromoPropensityModelResultAndShowPromoEnabled();

// Returns the propensity score threshold for default browser promo.
double GetDefaultBrowserPromoPropensityScoreCutoff();

// Feature flag to enable the trusted vault provisional notification.
BASE_DECLARE_FEATURE(kIOSTrustedVaultNotification);

// Returns whether `kIOSTrustedVaultNotification` is enabled.
bool IsIOSTrustedVaultNotificationEnabled();

// Feature flag for the Default Browser off-cycle promo.
BASE_DECLARE_FEATURE(kIOSDefaultBrowserOffCyclePromo);

bool IsDefaultBrowserOffCyclePromoEnabled();

// Feature flag for logging the app install attribution.
BASE_DECLARE_FEATURE(kIOSLogInstallAttribution);

bool IsInstallAttributionLoggingEnabled();

// Feature flag for logging the app install attribution from App Preview.
BASE_DECLARE_FEATURE(kIOSLogAppPreviewInstallAttribution);

bool IsAppPreviewInstallAttributionLoggingEnabled();

// Feature flag for migrating all default browser promos to use the new Default
// Apps iOS settings page.
BASE_DECLARE_FEATURE(kIOSUseDefaultAppsDestinationForPromos);

bool IsDefaultAppsDestinationAvailable();
bool IsUseDefaultAppsDestinationForPromosEnabled();

// Feature flag for a workaround on iOS26 to show edit menu items synchronously.
// Enabled by default. Can be disabled if the bug is fixed on iOS 26.
BASE_DECLARE_FEATURE(kSynchronousEditMenuItems);
bool ShouldShowEditMenuItemsSynchronously();

// Feature flag for tips notifications alternative string experiment.
BASE_DECLARE_FEATURE(kIOSTipsNotificationsAlternativeStrings);
bool IsTipsNotificationsAlternativeStringsEnabled();

// Enables the DisableKeyboardAccessory feature.
BASE_DECLARE_FEATURE(kDisableKeyboardAccessory);

// Variations for DisableKeyboardAccessory feature.
extern const char kDisableKeyboardAccessoryParam[];
extern const char kDisableKeyboardAccessoryOnlySymbols[];
extern const char kDisableKeyboardAccessoryOnlyFeatures[];
extern const char kDisableKeyboardAccessoryCompletely[];

// Enables the keyboard accessory in the Fusebox.
BASE_DECLARE_FEATURE(kEnableFuseboxKeyboardAccessory);
extern const char kEnableFuseboxKeyboardAccessoryParam[];
extern const char kEnableFuseboxKeyboardAccessoryOnlySymbols[];
extern const char kEnableFuseboxKeyboardAccessoryOnlyFeatures[];
extern const char kEnableFuseboxKeyboardAccessoryBoth[];

// Enables the placeholder text to be "Ask..." instead of "Search..." when
// AI Omnibox is available.
BASE_DECLARE_FEATURE(kAIOmniboxAskPlaceholder);

// Returns true if the AIOmniboxAskPlaceholder feature is enabled.
bool IsAIOmniboxAskPlaceholderEnabled();

// Returns true if keyboard accessory is enabled.
bool ShouldShowKeyboardAccessory();
// Returns true if the symbols :/- and .com in the keyboard accessory are
// enabled.
bool ShouldShowKeyboardAccessorySymbols();
// Returns true if lens and voice search can be shown in the keyboard accessory.
bool ShouldShowKeyboardAccessoryFeatures();

// Enables the LocationBarBadgeMigration feature.
BASE_DECLARE_FEATURE(kLocationBarBadgeMigration);

// Returns true if the LocationBarBadgeMigration feature is enabled.
bool IsLocationBarBadgeMigrationEnabled();

// Returns true if the Composebox feature is enabled.
bool IsComposeboxIOSEnabled();

// Feature flag to enable downsampling images in context menu preview to reduce
// memory. When disabled, images are decoded at full resolution.
BASE_DECLARE_FEATURE(kContextMenuPreviewDownsampleImage);

// Enables the OmniboxCrashFixKillSwitch feature.
BASE_DECLARE_FEATURE(kOmniboxCrashFixKillSwitch);

// Returns true if the OmniboxCrashFixKillSwitch feature is enabled.
bool IsOmniboxCrashFixKillSwitchEnabled();

// Enables the AIMEligibilityServiceStartWithProfile feature.
BASE_DECLARE_FEATURE(kAIMEligibilityServiceStartWithProfile);

// Returns true if the AIMEligibilityServiceStartWithProfile feature is enabled.
bool IsAIMEligibilityServiceStartWithProfileEnabled();

// Enables the AIMNTPEntrypointTablet feature.
BASE_DECLARE_FEATURE(kAIMNTPEntrypointTablet);

// Returns true if the AIMNTPEntrypointTablet feature is enabled.
bool IsAIMNTPEntrypointTabletEnabled();

// Enables the AIMEligibilityRefreshNTPModules feature.
BASE_DECLARE_FEATURE(kAIMEligibilityRefreshNTPModules);

// Returns true if the AIMEligibilityRefreshNTPModules feature is enabled.
bool IsAIMEligibilityRefreshNTPModulesEnabled();

// Feature flag to enable the Assistant Container.
BASE_DECLARE_FEATURE(kAssistantContainer);

// Variations for the Assistant Container feature.
extern const char kAssistantContainerParam[];
extern const char kAssistantContainerParamDebug[];
extern const char kAssistantContainerMediumDetentPercentParam[];

// Returns true if the Assistant Container is enabled.
bool IsAssistantContainerEnabled();

// Returns true if the Assistant Container debug mode is enabled.
bool IsAssistantContainerDebugEnabled();

// Returns the experimental percentage for the Assistant medium detent height.
// Returns 0 if no experimental percentage is selected.
NSInteger GetAssistantMediumDetentPercentage();

// Enables the ComposeboxPlusButtonBottomSheet feature.
BASE_DECLARE_FEATURE(kComposeboxPlusButtonBottomSheet);

// Returns true if the ComposeboxPlusButtonBottomSheet feature is enabled.
bool IsComposeboxPlusButtonBottomSheet();

// Enables the ComposeboxPlusButtonLargeCarousel feature.
BASE_DECLARE_FEATURE(kComposeboxPlusButtonLargeCarousel);

// Returns true if the ComposeboxPlusButtonLargeCarousel feature is enabled.
bool IsComposeboxPlusButtonLargeCarousel();

// Enables the ChromeNextIa feature.
BASE_DECLARE_FEATURE(kChromeNextIa);

// Returns true if the ChromeNextIa feature is enabled.
bool IsChromeNextIaEnabled();

// Enables the EnableNewStartupFlow feature.
BASE_DECLARE_FEATURE(kEnableNewStartupFlow);

// Returns true if the EnableNewStartupFlow feature is enabled.
bool IsEnableNewStartupFlowEnabled();

// Updates EnableNewStartupFlow NSUserDefaults key if the value was changed.
void SaveEnableNewStartupFlowForNextStart();

// Resets the cached value for IsEnableNewStartupFlowEnabled, needed for tests.
void ResetEnableNewStartupFlowEnabledForTesting();

BASE_DECLARE_FEATURE(kUseSceneViewController);

// Returns true if the UseSceneViewController feature is enabled.
bool IsUseSceneViewControllerEnabled();

BASE_DECLARE_FEATURE(kDisplayTracing);

// Returns true if the DisplayTracing feature is enabled.
bool IsDisplayTracingEnabled();

// Enables the DisableComposeboxFromAIMNTP feature.
BASE_DECLARE_FEATURE(kDisableComposeboxFromAIMNTP);

// Returns true if the DisableComposeboxFromAIMNTP feature is enabled.
bool IsDisableComposeboxFromAIMNTPEnabled();

// Enables recording the number of recent days with active sessions.
BASE_DECLARE_FEATURE(kRecordRecentActiveDays);

// Returns true if kRecordRecentActiveDays is enabled.
bool IsRecordRecentActiveDaysEnabled();

// Feature for the Soft Lock.
BASE_DECLARE_FEATURE(kIOSSoftLock);
// Parameter for the kIOSSoftLock feature. The time delay needed
// for Soft Lock to trigger.
extern const char kIOSSoftLockBackgroundThresholdParam[];
extern const base::FeatureParam<base::TimeDelta>
    kIOSSoftLockBackgroundThreshold;

// Whether the Soft Lock feature is enabled.
bool IsIOSSoftLockEnabled();

// Enables the AimCobrowse feature. Intended to be used with the Add Tab
// entrypoint in Composebox enabled by default; see
// `kAimCobrowseAddTabEntrypoint` to disable that entrypoint while keeping other
// Cobrowse entrypoints (such as `kAimCobrowseWebSelectionSearch`) enabled.
BASE_DECLARE_FEATURE(kAimCobrowse);

// Parameter to enable or disable the Add Tab entrypoint for AimCobrowse
// (defaults to true).
inline constexpr char kAimCobrowseAddTabEntrypointParam[] =
    "add_tab_entrypoint_enabled";
BASE_DECLARE_FEATURE_PARAM(bool, kAimCobrowseAddTabEntrypoint);

// Returns true if the AimCobrowse feature is enabled.
bool IsAimCobrowseEnabled();

// Returns true if the Add Tab entrypoint for AimCobrowse is enabled.
bool IsAimCobrowseAddTabEntrypointEnabled();

// Enables Cobrowse automatically opening when the user taps on an AIM SRP link.
BASE_DECLARE_FEATURE(kEnableCobrowseOnAimSrpTap);

// Removes or disables feedback entry points from Chrome UI for signed in users
// who do not have the `can_submit_feedback` Account Capability.
BASE_DECLARE_FEATURE(kFeedbackEntryPointsRequireCanSubmitFeedbackCapability);

// Returns true if the kFeedbackEntryPointsRequireCanSubmitFeedbackCapability
// feature is enabled.
bool IsFeedbackEntryPointsRequireCanSubmitFeedbackCapabilityEnabled();

// When enabled, the feedback is disabled for ineligible users based on
// can_submit_feedback capability.
// Provides the primary identity of the user to FeedbackKit and enables the
// check for `can_submit_feedback` capability for the account.
// The identity is not included in feedback reports.
// This should only be enabled with the newer version of FeedbackKit, which
// enables this functionality.
// This feature is irrelevant if
// kFeedbackEntryPointsRequireCanSubmitFeedbackCapability feature is enabled.
BASE_DECLARE_FEATURE(kDisableFeedbackForIneligibleUsers);

// Returns true if the DisableFeedbackForIneligibleUsers feature is enabled.
bool IsDisableFeedbackForIneligibleUsersEnabled();

// Feature flag to include system log in user feedback reports.
BASE_DECLARE_FEATURE(kIncludeSystemLogInFeedback);

// Returns true if system log should be included in user feedback reports.
bool IsIncludeSystemLogInFeedbackEnabled();

// Enables the FullscreenRefactoring feature.
BASE_DECLARE_FEATURE(kFullscreenRefactoring);

// Returns true if the FullscreenRefactoring feature or ChromeNext is enabled.
bool IsFullscreenRefactoringEnabled();

// Enables the FullscreenEasedTransitions feature.
BASE_DECLARE_FEATURE(kFullscreenEasedTransitions);

// Returns true if the FullscreenEasedTransitions feature is enabled.
bool IsFullscreenEasedTransitionsEnabled();

// Enables the AskAboutThisPage feature.
BASE_DECLARE_FEATURE(kAskAboutThisPage);

// Returns true if the AskAboutThisPage feature is enabled.
bool IsAskAboutThisPageEnabled();

// Enables the PageToolsFeatureUnavailability feature.
BASE_DECLARE_FEATURE(kPageToolsFeatureUnavailability);

// Returns true if the PageToolsFeatureUnavailability feature is enabled.
bool IsPageToolsFeatureUnavailabilityEnabled();

// Feature flag to guard against snapshot updates in the grid mediator during
// batch operations.
BASE_DECLARE_FEATURE(kGridMediatorSnapshotUpdateBatchGuard);

// Whether the grid mediator snapshot update batch guard is enabled.
bool IsGridMediatorSnapshotUpdateBatchGuardEnabled();

// Enables the AssistantSidePanel feature.
BASE_DECLARE_FEATURE(kAssistantSidePanel);

// Returns true if the AssistantSidePanel feature is enabled.
bool IsAssistantSidePanelEnabled();

// Returns true if the UpdateTabGroupColors feature is enabled.
bool IsUpdateTabGroupColorsEnabled();

// Enables the plus button in NTP fakebox.
BASE_DECLARE_FEATURE(kPlusButtonInFakebox);

// Enables the plus button contextual menu in NTP fakebox.
BASE_DECLARE_FEATURE(kPlusButtonMenuInFakebox);

// Returns true if the plus button in NTP fakebox is enabled
bool IsPlusButtonInFakeboxEnabled();

// Returns true if the plus button contextual menu in NTP fakebox is enabled
bool IsPlusButtonMenuInFakeboxEnabled();

// Enables the submenu with more options in the plus menu.
BASE_DECLARE_FEATURE(kPlusButtonMenuMoreOptionsSubmenu);

// Returns true if the submenu groupping is enabled in the plus menu.
bool IsPlusButtonMenuMoreOptionsSubmenu();

// Enables the string updates in the plus button menu.
BASE_DECLARE_FEATURE(kPlusButtonMenuStringUpdates);

// Returns true if the string updates in the plus button menu.
bool IsPlusButtonMenuStringUpdatesEnabled();

// Enables the string updates in the plus button menu.
BASE_DECLARE_FEATURE(kPlusButtonMenuVerticalListView);

// Returns true if the vertical list view is enabled in the plus button menu.
bool IsPlusButtonMenuVerticalListView();

// Enables the `AssistantAimMinimizedState` feature.
BASE_DECLARE_FEATURE(kAssistantAimMinimizedState);

// Returns true if the `AssistantAimMinimizedState` feature is enabled.
bool IsAssistantAimMinimizedStateEnabled();

// Feature flag to enable Backend Promo Service integration.
BASE_DECLARE_FEATURE(kIOSBackendPromoServiceIntegration);

// Returns true if kIOSBackendPromoServiceIntegration is enabled.
bool IsIOSBackendPromoServiceIntegrationEnabled();

// Feature flag to enable Backend Promo Custom UI presentation.
BASE_DECLARE_FEATURE(kIOSBackendPromoCustomUI);

// Returns true if kIOSBackendPromoCustomUI is enabled.
bool IsIOSBackendPromoCustomUIEnabled();

// Feature flag to enable the use of UIGraphicsImageRenderer for fallback icons.
BASE_DECLARE_FEATURE(kUseUIGraphicsImageRendererForFallbackIcons);

// Enables the Native Dark Mode Detection feature.
BASE_DECLARE_FEATURE(kIOSDarkModeDetection);

// Returns true if the Native Dark Mode Detection feature is enabled.
bool IsIOSDarkModeDetectionEnabled();

// Finch experiment flag to display a ring around the avatar in the NTP and
// account menu for users with an AI subscription.
BASE_DECLARE_FEATURE(kAiSubscriptionAvatarRingIOS);

// Finch experiment flag to display a ring around the avatar in the overflow
// menu, settings and manage accounts for users with an AI subscription.
BASE_DECLARE_FEATURE(kAiSubscriptionAvatarRingFollowupIOS);

// Returns true if the AiSubscriptionAvatarRingIOS feature is enabled.
bool IsAiSubscriptionAvatarRingIOSEnabled();

// Returns true if both `kAiSubscriptionAvatarRingIOS` and
// `kAiSubscriptionAvatarRingFollowupIOS` features are enabled. This way, the
// follow-up enabled group is a subset of the original group.
bool IsAiSubscriptionAvatarRingFollowupIOSEnabled();

// Feature flag to enable the Infobar Banner Revamp (UI Refactor of the
// Infobar/Banner Component).
BASE_DECLARE_FEATURE(kInfobarBannerRevamp);

// Returns true if the InfobarBannerRevamp feature is enabled.
bool IsInfobarBannerRevampEnabled();

// Feature flag to enable shortcut paste bypass detection for PhishGuard.
BASE_DECLARE_FEATURE(kIOSPhishGuardPasteShortcutDetection);

// Returns true if kIOSPhishGuardPasteShortcutDetection is enabled.
bool IsIOSPhishGuardPasteShortcutDetectionEnabled();

// Enables Google One deep link support on startup.
BASE_DECLARE_FEATURE(kSupportGoogleOneDeepLink);

// Returns true if SupportGoogleOneDeepLink is enabled.
bool IsGoogleOneDeepLinkEnabled();

// Feature to enable Discover feed background refresh.
BASE_DECLARE_FEATURE(kEnableDiscoverBackgroundRefresh);

// Whether Discover feed background refresh is enabled.
bool IsDiscoverBackgroundRefreshEnabled();

// Interval when the Discover feed service is missing.
extern const base::FeatureParam<base::TimeDelta>
    kDiscoverFeedBackgroundRefreshNoServiceInterval;

// Interval when the Discover feed service exists but provides no refresh date.
extern const base::FeatureParam<base::TimeDelta>
    kDiscoverFeedBackgroundRefreshNoDateInterval;

// Delay when the scheduled Discover feed refresh time has already passed.
extern const base::FeatureParam<base::TimeDelta>
    kDiscoverFeedBackgroundRefreshMinBuffer;

// Enables the DefaultBottomOmniboxOnIOS feature.
BASE_DECLARE_FEATURE(kDefaultBottomOmniboxOnIOS);

// Returns true if the DefaultBottomOmniboxOnIOS feature is enabled.
bool IsDefaultBottomOmniboxOnIOSEnabled();

// Enables the GlassToolbar feature.
BASE_DECLARE_FEATURE(kGlassToolbar);

// Returns true if the GlassToolbar feature is enabled.
bool IsGlassToolbarEnabled();

// Enables the NextOldDesign feature.
BASE_DECLARE_FEATURE(kNextOldDesign);

// Returns true if the NextOldDesign feature is enabled.
bool IsNextOldDesignEnabled();

// Feature to control whether the application should try to restore the tabs
// of the last closed window on startup when possible.
BASE_DECLARE_FEATURE(kRecoverTabsOfLastClosedWindow);

// Feature to enable domain level site permissions.
BASE_DECLARE_FEATURE(kDomainLevelSitePermissions);

// Returns true if DomainLevelSitePermissions is enabled.
bool IsDomainLevelSitePermissionsEnabled();

// Enables the AimHistoryThreadsManagement feature.
BASE_DECLARE_FEATURE(kAimHistoryThreadsManagement);

// Returns true if the AimHistoryThreadsManagement feature is enabled.
bool IsAimHistoryThreadsManagementEnabled();

// Enables the TTC prototype.
BASE_DECLARE_FEATURE(kTTCEnabled);

// Returns true if the TTCEnabled feature is enabled.
bool IsTTCEnabled();

// Feature to enable importing and exporting flags in chrome://flags.
BASE_DECLARE_FEATURE(kImportExportFlags);

// Enables the AimCobrowseWebSelectionSearch feature.
BASE_DECLARE_FEATURE(kAimCobrowseWebSelectionSearch);

// Returns true if the AimCobrowseWebSelectionSearch feature is enabled.
bool IsAimCobrowseWebSelectionSearchEnabled();

// Enables a long-press menu on the AppBar assistant button letting the user
// choose which entry point the button shows.
BASE_DECLARE_FEATURE(kAppBarAssistantCustomization);

// Returns true if the AppBarAssistantCustomization feature is enabled.
bool IsAppBarAssistantCustomizationEnabled();

// Feature flag to enable using CIFilter for grayscale image rendering.
BASE_DECLARE_FEATURE(kGreyImageCIFilter);

// Returns true if the `kGreyImageCIFilter` feature flag is enabled.
bool IsGreyImageCIFilterEnabled();

// Enables the LightAppBar feature.
BASE_DECLARE_FEATURE(kLightAppBar);

// Returns true if the LightAppBar feature is enabled.
bool IsLightAppBarEnabled();

// Enables the AssistantAimThreads feature.
BASE_DECLARE_FEATURE(kAssistantAimThreads);

// Returns true if the AssistantAimThreads feature is enabled.
bool IsAssistantAimThreadsEnabled();

// Enables the `kVoiceSearchEvolutionPhase1` feature.
BASE_DECLARE_FEATURE(kVoiceSearchEvolutionPhase1);

// Returns true if the `kVoiceSearchEvolutionPhase1` feature is enabled.
bool IsVoiceSearchEvolutionPhase1Enabled();

// Enables the FiveButtonAppBarLayout feature.
BASE_DECLARE_FEATURE(kFiveButtonAppBarLayout);

// Returns true if the FiveButtonAppBarLayout feature is enabled.
bool IsFiveButtonAppBarLayoutEnabled();

// Feature flag (acting as kill switch) to clear window rootViewController after
// disconnecting scene state to avoid UIKit focus system exceptions.
BASE_DECLARE_FEATURE(kClearRootViewControllerAfterSceneDisconnect);

// Returns true if the ClearRootViewControllerAfterSceneDisconnect feature is
// enabled.
bool IsClearRootViewControllerAfterSceneDisconnectEnabled();

// Enables the `kLocationBarPerformanceImprovements` feature.
BASE_DECLARE_FEATURE(kLocationBarPerformanceImprovements);

// Returns true if the `kLocationBarPerformanceImprovements` feature is enabled.
bool IsLocationBarPerformanceImprovementsEnabled();

// Skips the animated symbol content transition of the App Bar tab grid button
// while the App Bar is not visible. On iOS 26, the content transition backs the
// image view with a RenderBox layer that is rendered synchronously on the main
// thread during the next `CATransactionCommit`.
BASE_DECLARE_FEATURE(kAppBarStaticSymbolWhenHidden);

// Returns true if the AppBarStaticSymbolWhenHidden feature is enabled.
bool IsAppBarStaticSymbolWhenHiddenEnabled();

// Disables long-press context menus on the App Bar buttons.
BASE_DECLARE_FEATURE(kAppBarDisableLongPress);

// Returns true if the AppBarDisableLongPress feature is enabled.
bool IsAppBarDisableLongPressEnabled();

// Enables startup cleanup of corrupted multi-profile account mappings caused by
// crbug.com/577577623.
BASE_DECLARE_FEATURE(kCleanupCorruptedAccountProfileMappings);

// Enables the EphemeralBottomSheet feature.
BASE_DECLARE_FEATURE(kEphemeralBottomSheet);

// Returns true if the EphemeralBottomSheet feature is enabled.
bool IsEphemeralBottomSheetEnabled();

// Enables a built-in WKWebExtension that attaches the variations header (as
// `x-temp-tablet`) to web-initiated requests to Google-associated domains.
BASE_DECLARE_FEATURE(kVariationsHeaderWebExtension);

// Returns true if the VariationsHeaderWebExtension feature is enabled.
bool IsVariationsHeaderWebExtensionEnabled();

// Enables the IOSSupportMediaCapturePolicies feature.
BASE_DECLARE_FEATURE(kIOSSupportMediaCapturePolicies);

// Returns true if the IOSSupportMediaCapturePolicies feature is enabled.
bool IsIOSSupportMediaCapturePoliciesEnabled();

// Enables the AssistantAimLargeState feature.
BASE_DECLARE_FEATURE(kAssistantAimLargeState);

// Returns true if the AssistantAimLargeState feature is enabled.
bool IsAssistantAimLargeStateEnabled();

// Enables site-level geolocation permissions and Site Settings on iOS 27+.
BASE_DECLARE_FEATURE(kIOSGeolocationSitePermissions);

// Returns true if running on iOS 27.0+ and both
// `kIOSGeolocationSitePermissions` and
// `web::features::kNewGeolocationPermissionDelegate` are enabled.
bool IsIOSGeolocationSitePermissionsEnabled();

// Enables client-side surface-aware score adjustments for Magic Stack permanent
// cards (Start surface vs. NTP). Offsets are additive (rather than
// multiplicative) on `IosModuleRanker`'s unnormalized linear score scale, where
// raw scores can be strongly negative.
BASE_DECLARE_FEATURE(kMagicStackSurfaceAwareRanking);

// Additive score boost applied to Resume-intent cards (`TabResumption`) on the
// Start surface.
BASE_DECLARE_FEATURE_PARAM(double, kMagicStackStartSurfaceResumeBoost);

// Optional extra additive score boost applied to cross-device synced
// `TabResumption` cards (`kLastSyncedTab`) on the Start surface, added on top
// of `kMagicStackStartSurfaceResumeBoost`.
BASE_DECLARE_FEATURE_PARAM(double, kMagicStackStartSurfaceCrossDeviceBoost);

// Additive score boost applied to Accelerate-intent cards (`Shortcuts`) on the
// mid-session NTP surface (non-Start).
BASE_DECLARE_FEATURE_PARAM(double, kMagicStackNTPAccelerateBoost);

// Returns true if `kMagicStackSurfaceAwareRanking` is enabled.
bool IsMagicStackSurfaceAwareRankingEnabled();

#endif  // IOS_CHROME_BROWSER_SHARED_PUBLIC_FEATURES_FEATURES_H_
