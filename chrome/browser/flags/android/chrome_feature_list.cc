// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/flags/android/chrome_feature_list.h"

#include <stddef.h>

#include <array>
#include <string>

#include "base/android/feature_map.h"
#include "base/feature_list.h"
#include "base/features.h"
#include "base/no_destructor.h"
#include "build/android_buildflags.h"
#include "cc/base/features.h"
#include "chrome/browser/android/webapk/webapk_features.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/finds/core/finds_features.h"
#include "chrome/browser/flags/android/chrome_session_state.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/notifications/chime/android/features.h"
#include "chrome/browser/predictors/predictors_features.h"
#include "chrome/browser/task_manager/common/task_manager_features.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome_feature_list.h"
#include "components/android_autofill/browser/android_autofill_features.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/browser_sync/browser_sync_switches.h"
#include "components/browsing_data/core/features.h"
#include "components/collaboration/public/features.h"
#include "components/commerce/core/commerce_feature_list.h"
#include "components/content_capture/common/content_capture_features.h"
#include "components/content_settings/core/common/features.h"
#include "components/contextual_tasks/public/features.h"
#include "components/credential_management/android/features.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/data_sharing/public/features.h"
#include "components/download/public/common/download_features.h"
#include "components/embedder_support/android/util/cdn_utils.h"
#include "components/enterprise/data_controls/core/browser/features.h"
#include "components/facilitated_payments/core/features/features.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/feature_engagement/public/feature_list.h"
#include "components/feed/feed_feature_list.h"
#include "components/history/core/browser/features.h"
#include "components/history_clusters/core/features.h"
#include "components/language/core/common/language_experiments.h"
#include "components/lens/lens_features.h"
#include "components/ntp_tiles/features.h"
#include "components/offline_pages/core/offline_page_feature.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/page_info/core/features.h"
#include "components/paint_preview/features/features.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/permissions/features.h"
#include "components/policy/core/common/features.h"
#include "components/privacy_sandbox/privacy_sandbox_features.h"
#include "components/push_messaging/push_messaging_features.h"
#include "components/regional_capabilities/regional_capabilities_switches.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safety_check/features.h"
#include "components/saved_tab_groups/public/features.h"
#include "components/search/ntp_features.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/security_interstitials/core/features.h"
#include "components/segmentation_platform/public/features.h"
#include "components/send_tab_to_self/features.h"
#include "components/sensitive_content/features.h"
#include "components/shared_highlighting/core/common/shared_highlighting_features.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/site_isolation/features.h"
#include "components/subresource_filter/core/browser/subresource_filter_features.h"
#include "components/supervised_user/core/common/features.h"
#include "components/sync/base/features.h"
#include "components/sync_preferences/features.h"
#include "components/sync_sessions/features.h"
#include "components/tab_groups/features.h"
#include "components/themes/cross_device/features.h"
#include "components/touch_to_search/core/browser/contextual_search_field_trial.h"
#include "components/trusted_vault/features.h"
#include "components/ttc/features.h"
#include "components/universal_optout/features.h"
#include "components/visited_url_ranking/public/features.h"
#include "components/viz/common/features.h"
#include "components/webapps/browser/features.h"
#include "content/public/common/content_features.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_features.h"
#include "gpu/config/gpu_finch_features.h"
#include "media/base/media_switches.h"
#include "services/device/public/cpp/device_features.h"
#include "services/network/public/cpp/features.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/ui_base_features.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/flags/jni_headers/ChromeFeatureMap_jni.h"

namespace chrome {
namespace android {

namespace {

// Array of features exposed through the Java ChromeFeatureList API. Entries in
// this array may either refer to features defined in the header of this file or
// in other locations in the code base (e.g. chrome/, components/, etc). Clang
// formatting is turned off so that long names don't extend to two lines, which
// makes it easier to have scripts that automatically add new flags correctly.

// clang-format off

// Files defining features below whose definition isn't in the .cc file of an
// included header. Read by //base/android/java_flag_generator.
// FEATURE_DEFINITION_FILE: //base/android/background_thread_pool_field_trial.cc
// FEATURE_DEFINITION_FILE: //third_party/blink/common/features.cc
// FEATURE_DEFINITION_FILE: //third_party/blink/common/features_generated.cc

// Alphabetical:
// LINT.IfChange(FeaturesExposedToJava)
const base::Feature* const kFeaturesExposedToJava[] = {
// FEATURE_EXPORT_LIST_START
// go/keep-sorted start
    &autofill::features::kAutofillAiAvailableByDefault,
    &autofill::features::kAutofillAiLimitSuggestionWidth,
    &autofill::features::kAutofillAiOnlineModelToggleNewTitle,
    &autofill::features::kAutofillAiReauthRequired,
    &autofill::features::kAutofillAiShowWalletDisabledBanner,
    &autofill::features::kAutofillAiUseMaterialDatePickerInEntityEditor,
    &autofill::features::kAutofillAiUsePrivateAi,
    &autofill::features::kAutofillAiWalletPassBranding2026,
    &autofill::features::kAutofillAiWalletShopping,
    &autofill::features::kAutofillAiWithDataSchema,
    &autofill::features::kAutofillAmbientAutofill,
    &autofill::features::kAutofillAmbientAutofillSuppression,
    &autofill::features::kAutofillAndroidDesktopKeyboardAccessoryRevamp,
    &autofill::features::kAutofillAndroidDesktopSuppressAccessoryOnEmpty,
    &autofill::features::kAutofillAndroidKeyboardAccessoryDynamicPositioning,
    &autofill::features::kAutofillAndroidKeyboardAccessoryHoverPreview,
    &autofill::features::kAutofillCardScanningBugfixes,
    &autofill::features::kAutofillEnableAiBasedAmountExtraction,
    &autofill::features::kAutofillEnableBuyNowPayLater,
    &autofill::features::kAutofillEnableGradientGoogleLogos,
    &autofill::features::kAutofillEnableNewCardBenefitsToggleText,
    &autofill::features::kAutofillEnablePayNowPayLaterTabs,
    &autofill::features::kAutofillEnableRemoveBillingAddressEditFromPaymentsSettings,
    &autofill::features::kAutofillEnableScanCardOptionWhenNoCardsSaved,
    &autofill::features::kAutofillEnableSecurityTouchEventFilteringAndroid,
    &autofill::features::kAutofillEnableWalletBrandingV2,
    &autofill::features::kAutofillEnableWalletDisclosureNoticePublicPass,
    &autofill::features::kAutofillEnableWalletReminderNotice,
    &autofill::features::kAutofillEnableWalletReminderNoticePublicPass,
    &autofill::features::kAutofillSyncEwalletAccounts,
    &autofill::features::kResetNativePointerInCreditCardAuthDialog,
    &base::features::kBackgroundThreadPoolFieldTrial,
    &base::features::kLowEndMemoryExperiment,
    &base::features::kShutdownPreNativeThreadPoolAfterStartup,
    &blink::features::kAndroidHandlePdfInIframe,
    &blink::features::kDocumentPictureInPictureAPI,
    &blink::features::kForceWebContentsDarkMode,
    &blink::features::kPrerender2,
    &browsing_data::features::kBrowsingDataModel,
    &browsing_data::features::kDbdPasswordRemovalOnAndroid,
    &commerce::kCommerceMerchantViewer,
    &commerce::kEnableDiscountInfoApi,
    &commerce::kPriceAnnotations,
    &commerce::kPriceInsights,
    &commerce::kShoppingList,
    &commerce::kShoppingPDPMetrics,
    &content_capture::features::kContentCaptureSendMetadataForDataShare,
    &content_settings::kDarkenWebsitesCheckboxInThemesSetting,
    &contextual_tasks::kContextualTasks,
    &contextual_tasks::kContextualTasksEntryPoints,
    &contextual_tasks::kContextualTasksSidePanel,
    &credential_management::features::kCredentialManagementThirdPartyWebApiRequestForwarding,
    &critical_actions::features::kCriticalActionHistory,
    &data_controls::kDataControlsSearchWith,
    &data_sharing::features::kDataSharingEnableUpdateChromeUI,
    &data_sharing::features::kDataSharingFeature,
    &data_sharing::features::kDataSharingJoinOnly,
    &download::features::kDownloadNotificationServiceUnifiedAPI,
    &download::features::kEnableDownloadSaveAsContextMenu,
    &download::features::kEnableDownloadSaveAsSystemFileDialog,
    &download::features::kEnableSavePackageForOffTheRecord,
    &download::features::kOpenDownloadInFilesAppIfNoHandlerFound,
    &download::features::kOpenDownloadInNewTab,
    &download::features::kShowBlockedSensitiveDownload,
    &download::features::kShowDownloadScanningState,
    &download::features::kSmartSuggestionForLargeDownloads,
    &feature_engagement::kIPHBookmarkBarVisibilityFeature,
    &feature_engagement::kIPHNtpFuseboxAnimationFeature,
    &feature_engagement::kIPHTabSwitcherButtonFeature,
    &features::kAAPMBlocksWebGPU,
    &features::kAiOverlayDialog,
    &features::kAndroidAnimatedProgressBarInBrowser,
    &features::kBackForwardCache,
    &features::kBrowserControlsExtraHideGestures,
    &features::kBrowserControlsScrollSnapAnimation,
    &features::kControlsInBrowser,
    &features::kDisplayEdgeToEdgeFullscreen,
    &features::kElasticOverscroll,
    &features::kEmailVerificationProtocol,
    &features::kEnableFullscreenToAnyScreenAndroid,
    &features::kFedCmIdpLinks,
    &features::kFedCmPermissionUiWithContainer,
    &features::kGenericSensorExtraClasses,
    &features::kGlic,
    &features::kGlicActivityHub,
    &features::kGlicActor,
    &features::kGlicAndroidTablet,
    &features::kGlicBackgroundActuation,
    &features::kGlicBackgroundTriggering,
    &features::kGlicCameraSetting,
    &features::kGlicNativeFreAndroid,
    &features::kHttpsFirstBalancedMode,
    &features::kHttpsUpgradesExplicitHttpOptOut,
    &features::kLoadingPredictorLimitPreconnectSocketCount,
    &features::kMigrateManagementPageToWebUIOnMobile,
    &features::kNetworkServiceInProcess,
    &features::kPushMessagingDisallowSenderIDs,
    &features::kQuietNotificationPrompts,
    &features::kRFHHiddenWhenHiddenButPainting,
    &features::kSafetyHubDisruptiveNotificationRevocation,
    &features::kSafetyHubLocalPasswordsModule,
    &features::kSafetyHubUnifiedPasswordsModule,
    &features::kSafetyHubWeakAndReusedPasswords,
    &features::kSuppressOverscrollGlow,
    &features::kTabCopyLinks,
    &features::kTaskManagerClank,
    &features::kTaskManagerToolbar,
    &feed::kAndroidOpenIncognitoAsWindow,
    &feed::kFeedAudioOverviews,
    &feed::kFeedContainment,
    &feed::kFeedContainmentClipFirstCard,
    &feed::kFeedImageMemoryCacheSizePercentage,
    &feed::kFeedLoadingPlaceholder,
    &feed::kFeedNoViewCache,
    &feed::kFeedNullItemAnimatorOnScrollRestore,
    &feed::kFeedPerformanceStudy,
    &feed::kFeedRecyclerBinderUnmountOnDetach,
    &feed::kFeedSignedOutViewDemotion,
    &feed::kInterestFeedV2,
    &feed::kWideScreenFeedForFoldables,
    &feed::kXsurfaceMetricsReporting,
    &finds::features::kChromeFinds,
    &history::kBrowsingHistoryFilterByActor,
    &history::kBrowsingHistoryFilterByDevice,
    &history::kBrowsingHistoryFilterByDomainV2,
    &history::kBrowsingHistoryFilterByTime,
    &history::kOrganicRepeatableQueries,
    &kAccountForSuppressedKeyboardInsets,
    &kAccountPickerDialog,
    &kActorLiveNotification,
    &kActorNotificationIntentRouting,
    &kActorNotificationOptInMessage,
    &kActorSilenceNotificationsAfterFirstWorking,
    &kActorStepProgressNotification,
    &kAllocInstanceIdIncreasedDefaultRange,
    &kAllowMultipleMediaNotifications,
    &kAlwaysDrawCompositedToolbarHairline,
    &kAndroidActorTaskTimeout,
    &kAndroidAdaptiveUiTransitions,
    &kAndroidAppIntegrationMultiDataSource,
    &kAndroidAppRatingPrompt,
    &kAndroidAutoProjected,
    &kAndroidAutofillPrefObserver,
    &kAndroidBeforeUnloadSupport,
    &kAndroidBookmarkBarDragDrop,
    &kAndroidBookmarkBarUiController,
    &kAndroidBottomBar,
    &kAndroidBricksNativePage,
    &kAndroidCloseAllTabsRetainsPinnedTabs,
    &kAndroidContextMenuDisabledMenuItems,
    &kAndroidDesktopBookmarkDialog,
    &kAndroidDesktopBookmarkLayout,
    &kAndroidDesktopBookmarkPopup,
    &kAndroidDesktopHistoryLayout,
    &kAndroidDesktopWebUiDownloads,
    &kAndroidDesktopWebUiHistory,
    &kAndroidDevToolsDocking,
    &kAndroidDeviceSignalsDisclaimer,
    &kAndroidElegantTextHeight,
    &kAndroidFirstRunLaunchBounds,
    &kAndroidFreLayoutUpdate,
    &kAndroidHistoryClustering,
    &kAndroidKeyboardShortcutHints,
    &kAndroidKeyboardShortcutOpenFile,
    &kAndroidMultiprofile,
    &kAndroidNewManagementNotice,
    &kAndroidNewTabButtonTabstripWebUI,
    &kAndroidOmniboxFocusedNewTabPage,
    &kAndroidOpenIncognitoAsWindowRestrictions,
    &kAndroidPageInfoAsAppMenuItem,
    &kAndroidPrewarmAccessibilityState,
    &kAndroidPrewarmPluralRules,
    &kAndroidProgressBarCancelOnWindowInvisible,
    &kAndroidProgressBarVisualUpdate,
    &kAndroidRestoreOnStartupPolicy,
    &kAndroidSaveCardNonBlockingDialog,
    &kAndroidSetGoogleAccountInHelp,
    &kAndroidSettingsUrl,
    &kAndroidTabDeclutterArchiveOnDesktop,
    &kAndroidTabDeclutterDedupeTabIdsKillSwitch,
    &kAndroidTabPersistentStoreActiveTabPrefs,
    &kAndroidTabSkipSaveTabsKillswitch,
    &kAndroidTabUiRefactor,
    &kAndroidTabstripStartupCaptureBugFix,
    &kAndroidThemeResourceProvider,
    &kAndroidToolbarCaptureOnDesktop,
    &kAndroidToolbarScrollAblation,
    &kAndroidVerticalTabs,
    &kAndroidWebUiTabGroupsPane,
    &kAndroidXRUsesSurfaceControl,
    &kAndroidXrImmersivePlayer,
    &kAndroidZoomImmersive,
    &kAnimatedImageDragShadow,
    &kAnnotatedPageContentsVirtualStructure,
    &kApb144Patch1,
    &kApb144Patch2,
    &kApb144Patch3,
    &kApb144Patch4,
    &kApb144Patch6,
    &kApb144Patch7,
    &kApb144Patch8,
    &kAppSpecificHistory,
    &kAppSpecificHistoryViewIntent,
    &kArchivedTabsTeardown,
    &kAsyncFirstFrameDrawn,
    &kAsyncNotificationManager,
    &kAsyncNotificationManagerForDownload,
    &kAutomotiveBackButtonBarStreamline,
    &kAuxiliarySearchHistoryDonation,
    &kAvoidRecreateOnTouchscreenOrColorModeChange,
    &kBackGestureReflectsDesktopBehavior,
    &kBlockIntentsWhileLocked,
    &kBookmarkHtmlImportExport,
    &kBookmarkPaneAndroid,
    &kBookmarkWidgetV2,
    &kBookmarksBarContextMenu,
    &kBookmarksBarCutCopyPaste,
    &kBookmarksBarNTP,
    &kBottomControlsJankImprovement,
    &kBottomSheetAsBrowserControls,
    &kBottomSheetOnDesktopWindowing,
    &kBrowserControlsEarlyResize,
    &kBrowserControlsHidingToken,
    &kBrowserControlsLockoutDuration,
    &kBrowserControlsSnapOnHeightChange,
    &kCCTAlwaysOpenInBrowser,
    &kCCTBlockTouchesDuringEnterAnimation,
    &kCCTClientDataHeader,
    &kCCTCloseLogging,
    &kCCTDestroyTabWhenModelIsEmpty,
    &kCCTDontOverrideIntentMimeType,
    &kCCTEarlyInitPowerManager,
    &kCCTExtendTrustedCdnPublisher,
    &kCCTFreInSameTask,
    &kCCTGoogleBottomBar,
    &kCCTGoogleBottomBarVariantLayouts,
    &kCCTIncognitoAvailableToThirdParty,
    &kCCTMinimizedEnabledByDefault,
    &kCCTNavigationInfoScreenshot,
    &kCCTNavigationMetrics,
    &kCCTNavigationalPrefetch,
    &kCCTOpenInBrowserButtonIfAllowedByEmbedder,
    &kCCTOpenInBrowserButtonIfEnabledByEmbedder,
    &kCCTPageContentRequestAllowed,
    &kCCTPageContentRequestEnabled,
    &kCCTRealtimeEngagementEventsInBackground,
    &kCCTReportParallelRequestStatus,
    &kCCTReportPrerenderEvents,
    &kCCTResetTimeoutAllowed,
    &kCCTResetTimeoutSkipConfigurationChanges,
    &kCCTResizableForThirdParties,
    &kCCTTabModalDialog,
    &kCCTVerifySessionCallerUid,
    &kCacheIsGoogleSigned,
    &kCacheIsMultiInstanceApi31Enabled,
    &kCctTabResumption,
    &kChangeUnfocusedPriority,
    &kChromeNativeUrlOverriding,
    &kChromeSurveyNextAndroid,
    &kClampAutomotiveScaling,
    &kClankBubbles,
    &kClankGlicContextMenu,
    &kClankOmniboxMinimization,
    &kClankStartupLatencyInjection,
    &kClankStartupTabOptimizations,
    &kClearIntentWhenRecreated,
    &kCommandLineOnNonRooted,
    &kCompositorViewRemeasureFix,
    &kContextualPanelCloseButton,
    &kContextualSearchDisableOnlineDetection,
    &kContextualSearchSuppressShortView,
    &kCopyLinkToHighlight,
    &kCrossDeviceTabPaneAndroid,
    &kCrossDeviceTaskHandoff,
    &kCrossDeviceTaskHandoffPropagateFormFields,
    &kCrossWindowTabGroupOperations,
    &kDebugToolbarPositioning,
    &kDedupeMediaRouterSessionRegistration,
    &kDeferArchivedTabModelCreation,
    &kDeferDetachedNativePageFreeze,
    &kDeferNavigationStateChanged,
    &kDensityChangeRecreationRaceFix,
    &kDesktopAndroidLinkCapturing,
    &kDesktopAndroidTWADeleteBrowserData,
    &kDesktopAndroidTWADisclosures,
    &kDesktopAndroidTWADisclosuresHelpLink,
    &kDesktopAndroidWebAppHeaderAppName,
    &kDestroyOrphanedReparentingTabs,
    &kDestroyOtrProfileOnWindowClose,
    &kDisableGridTabSwitcher,
    &kDisablePartnerHomepageAndroid,
    &kDisableScrollbarOfFadingEdgeScrollView,
    &kDownloadToolbarButtonForDesktop,
    &kEdgeToEdgeAutomotive,
    &kEdgeToEdgeCustomTabs,
    &kEdgeToEdgeEverywhereFullRollout,
    &kEdgeToEdgeExtraLogs,
    &kEdgeToEdgeMonitorConfigurations,
    &kEdgeToEdgeTopInset,
    &kEdgeToEdgeTopPageColorSampling,
    &kEdgeToEdgeUseBackupNavbarInsets,
    &kEnableAndroidSidePanel,
    &kEnableAndroidSidePanelDevFeature,
    &kEnableAndroidSidePanelLogs,
    &kEnableAndroidSidePanelManualResizing,
    &kEnableAndroidSplitView,
    &kEnableBrowserWindowInterfaceForCustomTabActivity,
    &kEnableSwipeToSwitchPane,
    &kEnableToolbarPositioningInResizeMode,
    &kEnableXAxisActivityTransition,
    &kEnforceIncognitoIsolation,
    &kExcludeChromeInIncognitoShareSheet,
    &kFREStringChanges,
    &kFixToolbarHairlineRegression,
    &kFloatingPillLayer,
    &kFlyoutInBookmarksBar,
    &kForceTranslucentNotificationTrampoline,
    &kFullscreenInsetsApiMigration,
    &kFullscreenInsetsApiMigrationOnAutomotive,
    &kGestureUserEducationBackSwipe,
    &kGlicBackgroundActuationTabGroupSync,
    &kGmsCoreBindServiceOptimization,
    &kHighPrioritySiteNotifications,
    &kHistoryPaneAndroid,
    &kHomeButtonRemoval,
    &kIgnoreNewIntentsDuringStartup,
    &kInAppUpdateFlow,
    &kInAppWindowManagerDeprecation,
    &kIncognitoAsWindowFullScreen,
    &kIncognitoModeForcedAndroid,
    &kIncognitoScreenshot,
    &kInlinePdfV2,
    &kInlinePdfV2Download,
    &kInlinePdfV2Incognito,
    &kKeyboardEscBackNavigation,
    &kLinkHoverStatusBar,
    &kLoadAllTabsAtStartup,
    &kLockTopControlsOnLargeTabletsV2,
    &kLongScreenshotsLenientMemoryCheck,
    &kLongScreenshotsNoMemoryCheck,
    &kLongScreenshotsNumViewports,
    &kMatchSideNavbarToBrowserControls,
    &kMayLaunchUrlUsesSeparateStoragePartition,
    &kMediaCaptureDeferBringTabToFront,
    &kMediaCaptureNotificationRefreshMediaTypes,
    &kMostVisitedTilesReselect,
    &kMoveToFrontInLaunchIntentDispatcher,
    &kNavigationListMenu,
    &kNewTabPageCustomizationThemeDebug,
    &kNotificationPermissionVariant,
    &kNotificationTrampoline,
    &kNotificationTrampolineNoNewTask,
    &kNtpAurora,
    &kNtpAuroraV2,
    &kOffloadStartupSettingsObservers,
    &kOmahaMinSdkVersionAndroid,
    &kOmniboxFuseboxUserEdTabPickerHeader,
    &kOnDemandBackgroundTabContextCaptureOptimization,
    &kOnStartupSettingsUiDesktop,
    &kOneStepAimAccess,
    &kOpenDownloadInPreferredApp,
    &kPageAnnotationsService,
    &kPageContentProvider,
    &kPartnerCustomizationsUma,
    &kPdfLauncherActivity,
    &kPdfReuseFragment,
    &kPersistAcrossReboots,
    &kPersistAcrossRebootsDebugLogs,
    &kPictureInPictureMovesToolbarAndroid,
    &kPreconnectOnTabCreation,
    &kPrintFallbackToPrimaryMainFrame,
    &kPrintSelectionMenu,
    &kProtectRecentlyVisibleTab,
    &kQueuedCompositorWebContentsUpdates,
    &kReadAloudAudioOverviews,
    &kReadAloudIPHMenuButtonHighlightCCT,
    &kReaderModeCpaReentry,
    &kReaderModeCpaSnoozePolicy,
    &kReaderModeDelayBottomSheetPeek,
    &kReaderModeToggleLinks,
    &kRecoverFromUncreatableNativePage,
    &kReengagementNotification,
    &kRemoveExtraHeadersOnCrossOriginRedirect,
    &kRestoreTabGroupsOnFre,
    &kSafetyFrePromo,
    &kScheduleWindowCleaning,
    &kSessionRestoreAfterCrash,
    &kSettingsIaReorganization,
    &kSettingsInTab,
    &kSettingsInTabDesktop,
    &kSettingsInTabUrlNav,
    &kSettingsNavRail,
    &kSettingsSearchCollapsibleSearchBox,
    &kShareCustomActionsInCCT,
    &kShowBottomChinOnSmallTablets,
    &kShowTabListAnimations,
    &kSidePanelTopHairlineRefactorAndroid,
    &kSkipDetachedTabResizeOnSizeChanged,
    &kSkipDuplicateOnUrlUpdated,
    &kSkipOverscrollGlowPreload,
    &kStartSurfaceReturnTime,
    &kSubmenusInAppMenu,
    &kSubmenusInAppMenuLff,
    &kSuppressAccessibilityOnDeferredContentView,
    &kTabBottomSheet,
    &kTabBottomSheetEdgeToEdge,
    &kTabBottomSheetFullHeight,
    &kTabBottomSheetHalfHeight,
    &kTabBottomSheetResizeWebview,
    &kTabBottomSheetSmoothKeyboardResize,
    &kTabClosureCommittedMethodRefactor,
    &kTabGroupActionsSubmenus,
    &kTabGroupContextMenuLiveTitleUpdate,
    &kTabSearchForDesktop,
    &kTabSharingToolbarAndroid,
    &kTabStateAttributesMarkDirtyEagerly,
    &kTabStorageSqlitePrototype,
    &kTabStripLinkDragDrop,
    &kTabStripStopSpinnerOnLoadStop,
    &kTabStripSwitchTabOnMouseDown,
    &kTabSwitcherDragDropAndroid,
    &kTabSwitcherGroupSuggestionsAndroid,
    &kTabSwitcherGroupSuggestionsTestModeAndroid,
    &kTabSwitcherMessagesOnDesktopWindowingKillSwitch,
    &kTabUiDataVirtualization,
    &kTabWindowManagerReportIndicesMismatch,
    &kTabbedCctIfAllowedByEmbedder,
    &kTabbedCctIfEnabledByEmbedder,
    &kTestDefaultDisabled,
    &kTestDefaultEnabled,
    &kTextHighlightFullLink,
    &kThreeDotMenuBackButton,
    &kTipsSelfService,
    &kToolbarCaptureFixForSPAs,
    &kToolbarPhoneAnimationRefactor,
    &kToolbarProgressBarRefactor,
    &kToolbarSnapshotRefactor,
    &kTopToolbarSceneLayerSkipUpdateOnProgress,
    &kTouchToSearchCallout,
    &kTrimMemoryBackgroundIsSevere,
    &kTrustedWebActivityContactsDelegation,
    &kUmaBackgroundSessions,
    &kUmaSessionCorrectnessFixes,
    &kUndoableTabClosureRework,
    &kUniversalKeyboardHandling,
    &kUseActivityManagerForTabActivation,
    &kUseAppTaskForCustomTabActivation,
    &kUsePLinkInHelp,
    &kUseWebUiBookmarksAndroid,
    &kUseWebUiNtp3PDSE,
    &kUseWebUiNtpAndroid,
    &kUserEducationAggressivelyCooldownIphs,
    &kUserEducationBlueBubbleCooldownGroup,
    &kUserEducationEnterprisePolicy,
    &kUserEducationFramework,
    &kUserEducationInterruptiveCooldownGroup,
    &kVerifyStartupSigninState,
    &kVirtualKeyboardLiveHeightOnceSettled,
    &kVirtualKeyboardTransientInnerHeightFix,
    &kWebApkMinShellVersion,
    &kWebAppNavigationBarThemeColor,
    &kWebAppShortEdgesCutoutMode,
    &kWebOtpCrossDeviceSimpleString,
    &kXplatSyncedSetupThemes,
    &language::kCctAutoTranslate,
    &language::kDetailedLanguageSettings,
    &language::kGmsCoreUlp,
    &lens::features::kLensBypassCompressionForC2pa,
    &lens::features::kLensOverlayAndroid,
    &lens::features::kLensSendRawFileMediaTypes,
    &media::kAutoPictureInPictureAndroid,
    &media::kContextMenuPictureInPictureAndroid,
    &media::kFullscreenVideoPictureInPicture,
    &network::features::kLocalNetworkAccessChecks,
    &notifications::features::kUseChimeAndroidSdk,
    &ntp_features::kNtpCustomizeWebUiAndroid,
    &page_info::kPageInfoAboutThisSiteMoreLangs,
    &paint_preview::kPaintPreviewDemo,
    &password_manager::features::kActorLoginPermissionsUi,
    &password_manager::features::kBiometricTouchToFill,
    &password_manager::features::kDeviceReauthRefactor,
    &password_manager::features::kPasswordSaveInContextErrorResolution,
    &password_manager::features::kPasswordStoreAndroidBackendPagedReads,
    &password_manager::features::kTouchToFillPasswordInputProtection,
    &payments::facilitated::kEnablePixAccountLinkingNative,
    &permissions::features::kAndroidWindowManagementWebApi,
    &permissions::features::kPermissionDedicatedCpssSettingAndroid,
    &permissions::features::kPermissionsPromptSurvey,
    &privacy_sandbox::kPrivacySandboxAdPrivacyUxDeprecation,
    &safe_browsing::kAutoRevokeSuspiciousNotification,
    &safe_browsing::kHashPrefixRealTimeLookups,
    &safe_browsing::kReportNotificationContentDetectionData,
    &safe_browsing::kShowWarningsForSuspiciousNotifications,
    &safety_check::features::kSafetyHub,
    &security_interstitials::features::kHttpsFirstDialogUi,
    &segmentation_platform::features::kAndroidAppIntegrationModule,
    &segmentation_platform::features::kAndroidTipsNotifications,
    &segmentation_platform::features::kAndroidTipsNotificationsV2,
    &segmentation_platform::features::kContextualPageActionTabGrouping,
    &segmentation_platform::features::kContextualPageActions,
    &segmentation_platform::features::kSegmentationPlatformAndroidHomeModuleRanker,
    &segmentation_platform::features::kSegmentationPlatformAndroidHomeModuleRankerV2,
    &segmentation_platform::features::kSegmentationPlatformEphemeralCardRanker,
    &send_tab_to_self::kSendTabToSelfDynamicShortcuts,
    &send_tab_to_self::kSendTabToSelfMultiTabShare,
    &send_tab_to_self::kSendTabToSelfOpenNativeApp,
    &send_tab_to_self::kSendTabToSelfSupportAutoOpenInTabGrid,
    &send_tab_to_self::kSendTabToSelfSwitchToParentOnBack,
    &sensitive_content::features::kSensitiveContent,
    &sensitive_content::features::kSensitiveContentWhileSwitchingTabs,
    &site_isolation::features::kSiteIsolationEnableMemoryThresholdAndroid,
    &switches::kChoiceEngineDseActuation,
    &switches::kChoiceEngineStatusReporting,
    &switches::kChromeSearchOnlyClayScope,
    &switches::kClankDefaultSearchApi,
    &switches::kPrepopulatedEnginesShadowVariants,
    &switches::kSearchSettingsUpdateV2,
    &sync_preferences::features::kCrossDevicePrefTrackerExtraLogs,
    &sync_sessions::kOptimizeAssociateWindowsAndroid,
    &syncer::kNewTabPageCustomizationThemeSync,
    &syncer::kSyncCrossDevice14DayExpiry,
    &syncer::kSyncTrustedVaultErrorMessageDuration,
    &tab_groups::kUpdateTabGroupColors,
    &tab_groups::kUseAlternateHistorySyncIllustration,
    &themes::kCrossDeviceThemeTracker,
    &trusted_vault::kTrustedVaultRefreshStalePreEnrollmentKey,
    &ttc::kTtc,
    &ttc::kTtcFre,
    &universal_optout::features::kUniversalOptOut,
    &universal_optout::features::kUniversalOptOutSettings,
    &visited_url_ranking::features::kGroupSuggestionService,
    &webapps::features::kAndroidAutoMintedTWA,
    &webapps::features::kWebApkInstallFailureNotification,
// go/keep-sorted end
// FEATURE_EXPORT_LIST_END
};
// LINT.ThenChange(//chrome/browser/flags/android/java/src/org/chromium/chrome/browser/flags/ChromeFeatureList.java:FeaturesExposedToJava)

// Arrays of params exposed through the Java ChromeFeatureList API, one array
// per param type. Params in these arrays are queried through
// ChromeFeatureList.getParamValueAs*().

// Alphabetical:
const base::FeatureParam<bool>* const kBooleanParamsExposedToJava[] = {
// go/keep-sorted start
    &features::kAndroidApbJumpToCompletionNoFade,
    &features::kAndroidApbJumpToCompletionWithFade,
    &features::kGlicNativeFreAndroidUseTrainEnterpriseCopy,
    &features::kGlicShowTaskInProgressSnackbar,
    &kAndroidAppIntegrationMultiDataSourceSkipDeviceCheck,
    &kAndroidAppIntegrationMultiDataSourceSkipSchemaCheck,
    &kAndroidAppRatingPromptBypassChecks,
    &kAndroidDeviceSignalsDisclaimerClearConsent,
    &kAndroidThemeResourceProviderForceLight,
    &kAndroidVerticalTabsBlockDrawOnColdStart,
    &kAndroidVerticalTabsEnableByDefault,
    &kCCTGoogleBottomBarVariantLayoutsGoogleDseCheckEnabled,
    &kDisablePartnerHomepageAndroidApplyToAllCountries,
    &kDisablePartnerHomepageAndroidForZeroTabs,
    &kEnableAndroidSidePanelDisableAnimations,
    &kFREStringChangesPersonalized,
    &kFREStringChangesSafety,
    &kFREStringChangesSeamlessness,
    &kHomeButtonRemovalApplyToAllCountries,
    &kHomeButtonRemovalEverywhere,
    &kHomeButtonRemovalKeepOnNtp,
    &kHomeButtonRemovalSetDefaultToFalseOnHomepageOnDesktop,
    &kInlinePdfV2EnableFormFilling,
    &kLockTopControlsForceAdjustHeightOnStartup,
    &kMostVisitedTilesReselectLaxPath,
    &kMostVisitedTilesReselectLaxQuery,
    &kMostVisitedTilesReselectLaxRef,
    &kMostVisitedTilesReselectLaxSchemeHost,
    &kNtpAuroraChangeButtonColor,
    &kShouldConsiderLanguageInOverviewReadability,
    &kSwipeToSwitchPaneAnimateSearchBox,
    &kTabBottomSheetSuppressBottomToolbarWhileOpen,
    &kTipsSelfServiceAlwaysShowOptInPromo,
    &kTipsSelfServiceResetFeatureTipShown,
    &kTouchToSearchCalloutIph,
    &kWebAppShortEdgesCutoutModeStandalone,
    &kWebAppShortEdgesCutoutModeTwa,
    &kXplatSyncedSetupThemesObservationOnly,
    &language::kCctAutoTranslateAllowAllFirstParties,
    &segmentation_platform::features::kAndroidAppIntegrationModuleShowThirdPartyCard,
// go/keep-sorted end
};

// Alphabetical:
const base::FeatureParam<int>* const kIntParamsExposedToJava[] = {
// go/keep-sorted start
    &base::features::kLowMemoryDeviceThresholdMB,
    &features::kAndroidAnimatedProgressBarFpsCap,
    &features::kGlicNativeFreAndroidSkeletonTimeoutMs,
    &kCCTGoogleBottomBarNoVariantHeightDp,
    &kCCTGoogleBottomBarVariantLayoutsSingleDeckerHeightDp,
    &kCCTGoogleBottomBarVariantLayoutsVariantLayout,
    &kCCTResetMinimumTimeoutMinutesAllowed,
    &kCCTResetTimeoutMinutesOverride,
    &kClampAutomotiveScalingMaxScalingPercentage,
    &kClankStartupLatencyInjectionAmountMs,
    &kGestureUserEducationPageDelay,
    &kNotificationTrampolineImmediateJobDurationMs,
    &kNotificationTrampolineLongJobDurationMs,
    &kNotificationTrampolineNormalJobDurationMs,
    &kNotificationTrampolineTimeoutPriorNativeInitMs,
    &kNtpAuroraPaddingStyle,
    &kNtpAuroraV2ActionChips,
    &kNtpAuroraV2LayoutType,
    &kOmahaMinSdkVersionMinSdkVersion,
    &kReadAloudAudioOverviewsSpeedAdditionPercentage,
    &kStartSurfaceReturnTimeTabletSecs,
    &kTabWindowManagerReportIndicesMismatchTimeDiffThresholdMs,
    &kWebApkMinShellApkVersionValue,
    &segmentation_platform::features::kAndroidTipsNotificationsV2CooldownDays,
    &segmentation_platform::features::kAndroidTipsNotificationsV2MaxShowCount,
// go/keep-sorted end
};

const std::array<const base::FeatureParam<double>*, 0> kDoubleParamsExposedToJava = {};

// Alphabetical:
const base::FeatureParam<std::string>* const kStringParamsExposedToJava[] = {
// go/keep-sorted start
    &kCCTGoogleBottomBarButtonList,
    &kCCTMinimizedEnabledByDefaultManufacturerExcludeList,
    &kCCTResizableForThirdPartiesAllowlistEntries,
    &kCCTResizableForThirdPartiesDefaultPolicy,
    &kCCTResizableForThirdPartiesDenylistEntries,
    &kReadAloudAudioOverviewsSupportedLanguages,
    &kSettingsIaReorganizationArm,
    &kTabStorageSqlitePrototypePhase,
    &kUsePLinkInHelpHomepageContexts,
    &language::kCctAutoTranslatePackageNamesAllowlist,
// go/keep-sorted end
};

// static
base::android::FeatureMap* GetFeatureMap() {
  static base::NoDestructor<base::android::FeatureMap> kFeatureMap(
      kFeaturesExposedToJava, kBooleanParamsExposedToJava,
      kIntParamsExposedToJava, kDoubleParamsExposedToJava,
      kStringParamsExposedToJava);
  return kFeatureMap.get();
}

}  // namespace

static int64_t JNI_ChromeFeatureMap_GetNativeMap() {
  return reinterpret_cast<int64_t>(GetFeatureMap());
}

// Alphabetical:
// BASE_FEATURE_START
// go/keep-sorted start sticky_comments=yes
BASE_FEATURE(kAccountForSuppressedKeyboardInsets, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAccountPickerDialog, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kActorLiveNotification, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kActorNotificationIntentRouting, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kActorNotificationOptInMessage, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kActorSilenceNotificationsAfterFirstWorking, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kActorStepProgressNotification, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAllocInstanceIdIncreasedDefaultRange, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAllowMultipleMediaNotifications, base::FEATURE_ENABLED_BY_DEFAULT);
// Don't clean up this flag yet, BCIV is launched, so this needs to be enabled by
// default, but some render tests need to disable this so that the hairline isn't
// included in the screenshot. See crbug.com/394842006 for more details.
BASE_FEATURE(kAlwaysDrawCompositedToolbarHairline, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidActorTaskTimeout, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidAdaptiveUiTransitions, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidAppIntegrationMultiDataSource, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidAppRatingPrompt, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidAtomsLogging, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidAutoProjected, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidAutofillPrefObserver, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidBeforeUnloadSupport, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidBookmarkBarDragDrop, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidBookmarkBarUiController, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidBottomBar, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidBricksNativePage, base::FEATURE_DISABLED_BY_DEFAULT);
// When enabled, the "Close all tabs" action in the tab switcher (GTS/Hub) leaves
// pinned tabs open, and the confirmation dialog offers an opt-in checkbox to close
// them as well.
BASE_FEATURE(kAndroidCloseAllTabsRetainsPinnedTabs, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidContextMenuDisabledMenuItems, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidDesktopBookmarkDialog, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidDesktopBookmarkLayout, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidDesktopBookmarkPopup, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidDesktopHistoryLayout, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidDesktopWebUiDownloads, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidDesktopWebUiHistory, base::FEATURE_DISABLED_BY_DEFAULT);
// Enables docking DevTools inside normal tabbed Chrome windows on Android.
BASE_FEATURE(kAndroidDevToolsDocking, base::FEATURE_DISABLED_BY_DEFAULT);
// Enables additional text shown during profile creation for managed users,
// informing them about device signal collection for security purposes.
BASE_FEATURE(kAndroidDeviceSignalsDisclaimer, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidElegantTextHeight, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidFirstRunLaunchBounds, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidFreLayoutUpdate, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidHistoryClustering, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidKeyboardShortcutHints, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidKeyboardShortcutOpenFile, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidMultiprofile, base::FEATURE_DISABLED_BY_DEFAULT);
// When enabled, the existing enterprise management notice shown during the
// sign-in flow on Android is replaced with the new management notice.
BASE_FEATURE(kAndroidNewManagementNotice, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidNewTabButtonTabstripWebUI, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidOmniboxFocusedNewTabPage, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidOpenIncognitoAsWindowRestrictions, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidPageInfoAsAppMenuItem, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidPrewarmAccessibilityState, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidPrewarmPluralRules, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidProgressBarCancelOnWindowInvisible, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidProgressBarVisualUpdate, base::FEATURE_DISABLED_BY_DEFAULT);
// Enables enforcing RestoreOnStartup and RestoreOnStartupURLs enterprise
// policies across all Android form factors.
BASE_FEATURE(kAndroidRestoreOnStartupPolicy, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidSaveCardNonBlockingDialog, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidSetGoogleAccountInHelp, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidSettingsUrl, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidSwapPressureTabDiscard, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidTabDeclutterArchiveOnDesktop, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidTabDeclutterDedupeTabIdsKillSwitch, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidTabPersistentStoreActiveTabPrefs, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidTabSkipSaveTabsKillswitch,"AndroidTabSkipSaveTabsTaskKillswitch", base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidTabUiRefactor, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidTabstripStartupCaptureBugFix, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidThemeResourceProvider, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidToolbarCaptureOnDesktop, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidToolbarScrollAblation, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidVerticalTabs, BUILDFLAG(IS_DESKTOP_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT : base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidWebUiTabGroupsPane, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidXRUsesSurfaceControl, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidXrImmersivePlayer, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAndroidZoomImmersive, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAnimatedImageDragShadow, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAnnotatedPageContentsVirtualStructure, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kApb144Patch1, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kApb144Patch2, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kApb144Patch3, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kApb144Patch4, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kApb144Patch6, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kApb144Patch7, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kApb144Patch8, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAppSpecificHistory, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAppSpecificHistoryViewIntent, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kArchivedTabsTeardown, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAsyncFirstFrameDrawn, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAsyncNotificationManager, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAsyncNotificationManagerForDownload, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAutomotiveBackButtonBarStreamline, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAuxiliarySearchHistoryDonation, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAvoidRecreateOnTouchscreenOrColorModeChange, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kBackGestureReflectsDesktopBehavior, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kBlockIntentsWhileLocked, base::FEATURE_DISABLED_BY_DEFAULT);
// Adds bookmarks HTML file import and export to the bookmarks manager. The
// "import" and "export" params turn each half on or off.
BASE_FEATURE(kBookmarkHtmlImportExport, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBookmarkPaneAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
// Splits the bookmark widget into separate implementations: API 29/30 keep the
// RemoteViewsService-backed collection, while API 31+ uses
// RemoteViews.RemoteCollectionItems instead of RemoteViewsService.
BASE_FEATURE(kBookmarkWidgetV2, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBookmarksBarContextMenu, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBookmarksBarCutCopyPaste, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kBookmarksBarNTP, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBottomControlsJankImprovement, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBottomSheetAsBrowserControls, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kBottomSheetOnDesktopWindowing, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kBrowserControlsEarlyResize, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBrowserControlsHidingToken, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kBrowserControlsLockoutDuration, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kBrowserControlsSnapOnHeightChange, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTAlwaysOpenInBrowser, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTBlockTouchesDuringEnterAnimation, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTClientDataHeader, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTCloseLogging, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTDestroyTabWhenModelIsEmpty, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTDontOverrideIntentMimeType, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTEarlyInitPowerManager, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTExtendTrustedCdnPublisher, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTFreInSameTask, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTGoogleBottomBar, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTGoogleBottomBarVariantLayouts, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTIncognitoAvailableToThirdParty, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTMinimizedEnabledByDefault, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTNavigationInfoScreenshot, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTNavigationMetrics, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTNavigationalPrefetch, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTOpenInBrowserButtonIfAllowedByEmbedder, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTOpenInBrowserButtonIfEnabledByEmbedder, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTPageContentRequestAllowed, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTPageContentRequestEnabled, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTRealtimeEngagementEventsInBackground, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTReportParallelRequestStatus, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTReportPrerenderEvents, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTResetTimeoutAllowed, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTResetTimeoutSkipConfigurationChanges, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCCTResizableForThirdParties, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTTabModalDialog, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCCTVerifySessionCallerUid, base::FEATURE_ENABLED_BY_DEFAULT);
// Used in downstream code.
BASE_FEATURE(kCacheIsGoogleSigned, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCacheIsMultiInstanceApi31Enabled, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCctTabResumption, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kChangeUnfocusedPriority, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kChromeNativeUrlOverriding, BUILDFLAG(IS_DESKTOP_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT : base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kChromeSurveyNextAndroid, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kClampAutomotiveScaling, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kClankBubbles, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kClankGlicContextMenu, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kClankOmniboxMinimization, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kClankStartupLatencyInjection, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kClankStartupTabOptimizations, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kClearIntentWhenRecreated, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCommandLineOnNonRooted, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCompositorViewRemeasureFix, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kContextualPanelCloseButton, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kContextualSearchDisableOnlineDetection, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kContextualSearchSuppressShortView, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCopyLinkToHighlight, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCrossDeviceTabPaneAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kCrossDeviceTaskHandoff, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCrossDeviceTaskHandoffPropagateFormFields, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kCrossWindowTabGroupOperations, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDebugToolbarPositioning, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kDedupeMediaRouterSessionRegistration, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDeferArchivedTabModelCreation, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kDeferDetachedNativePageFreeze, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDeferNavigationStateChanged, base::FEATURE_ENABLED_BY_DEFAULT);
// Killswitch for recreating the activity after a configuration change (e.g.
// a density change) that arrived before native initialization.
BASE_FEATURE(kDensityChangeRecreationRaceFix, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDesktopAndroidBackgroundTabLoading, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kDesktopAndroidLinkCapturing, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDesktopAndroidTWADeleteBrowserData, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kDesktopAndroidTWADisclosures, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDesktopAndroidTWADisclosuresHelpLink, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDesktopAndroidWebAppHeaderAppName, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDestroyOrphanedReparentingTabs, base::FEATURE_ENABLED_BY_DEFAULT);
// Kill switch for destroying the primary OTR profile and persisted cookies
// when closing a finishing non-regular window. See crbug.com/571500377.
BASE_FEATURE(kDestroyOtrProfileOnWindowClose, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDisableGridTabSwitcher, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kDisablePartnerHomepageAndroid, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDisableScrollbarOfFadingEdgeScrollView, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDiscardPageWithCrashedSubframePolicy, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kDownloadToolbarButtonForDesktop, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEdgeToEdgeAutomotive, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kEdgeToEdgeCustomTabs, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEdgeToEdgeEverywhereFullRollout, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kEdgeToEdgeExtraLogs, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEdgeToEdgeMonitorConfigurations, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kEdgeToEdgeTopInset, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEdgeToEdgeTopPageColorSampling, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEdgeToEdgeUseBackupNavbarInsets, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kEnableAndroidSidePanel, BUILDFLAG(IS_DESKTOP_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT : base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEnableAndroidSidePanelDevFeature, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEnableAndroidSidePanelLogs, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEnableAndroidSidePanelManualResizing, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kEnableAndroidSplitView, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEnableBrowserWindowInterfaceForCustomTabActivity, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kEnableSwipeToSwitchPane, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEnableToolbarPositioningInResizeMode, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kEnableXAxisActivityTransition, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kEnforceIncognitoIsolation, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kExcludeChromeInIncognitoShareSheet, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kFREStringChanges, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kFixToolbarHairlineRegression, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kFloatingPillLayer, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kFlyoutInBookmarksBar, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kForceTranslucentNotificationTrampoline, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kFullscreenInsetsApiMigration, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kFullscreenInsetsApiMigrationOnAutomotive, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kGestureUserEducationBackSwipe, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGlicBackgroundActuationTabGroupSync, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kGmsCoreBindServiceOptimization, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kHighPrioritySiteNotifications, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kHistoryPaneAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kHomeButtonRemoval, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kHungRendererDialogAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kInAppUpdateFlow, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kInAppWindowManagerDeprecation, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kIncognitoAsWindowFullScreen, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kIncognitoModeForcedAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kIncognitoScreenshot, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kInlinePdfV2, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kInlinePdfV2Download, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kInlinePdfV2Incognito, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kKeyboardEscBackNavigation, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kLinkHoverStatusBar, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kLoadAllTabsAtStartup, BUILDFLAG(IS_DESKTOP_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT : base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kLockTopControlsOnLargeTabletsV2, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kLongScreenshotsLenientMemoryCheck, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kLongScreenshotsNoMemoryCheck, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kLongScreenshotsNumViewports, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kMatchSideNavbarToBrowserControls, base::FEATURE_DISABLED_BY_DEFAULT);
// Enables an experimental feature which forces mayLaunchUrl to use a different
// storage partition. This may reduce performance. This should not be enabled by
// default.
BASE_FEATURE(kMayLaunchUrlUsesSeparateStoragePartition, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kMediaCaptureDeferBringTabToFront, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kMediaCaptureNotificationRefreshMediaTypes, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kMostVisitedTilesReselect, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kMoveToFrontInLaunchIntentDispatcher, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kNavigationListMenu, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kNewTabPageCustomizationThemeDebug, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kNotificationPermissionVariant, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kNotificationTrampoline, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kNotificationTrampolineNoNewTask, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kNtpAurora, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kNtpAuroraV2, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kOctoberTestUXR, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kOffloadStartupSettingsObservers, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kOmahaMinSdkVersionAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kOmniboxFuseboxUserEdTabPickerHeader, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kOnDemandBackgroundTabContextCaptureOptimization, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kOnStartupSettingsUiDesktop, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kOneStepAimAccess, base::FEATURE_DISABLED_BY_DEFAULT);
// TODO(crbug.com/521890621): Enable on all form factors once the non-desktop
// rollout is complete.
BASE_FEATURE(kOpenDownloadInPreferredApp, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kPageAnnotationsService, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kPageContentProvider, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kPartnerCustomizationsUma, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kPdfLauncherActivity, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kPdfReuseFragment, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kPersistAcrossReboots, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kPersistAcrossRebootsDebugLogs, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kPictureInPictureMovesToolbarAndroid, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kPreconnectOnTabCreation, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kPrintFallbackToPrimaryMainFrame, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kPrintSelectionMenu, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kProtectRecentlyVisibleTab, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kQueuedCompositorWebContentsUpdates, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kReadAloudAudioOverviews, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kReadAloudIPHMenuButtonHighlightCCT, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kReadAloudServerExperiments, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kReaderModeBlurTransitionAnimation, base::FEATURE_DISABLED_BY_DEFAULT);
// Kill switch for letting permanently suppressed users see the Reading Mode CPA
// again. Remove once it has shipped. See crbug.com/585792505.
BASE_FEATURE(kReaderModeCpaReentry, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kReaderModeCpaSnoozePolicy, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kReaderModeDelayBottomSheetPeek, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kReaderModeToggleLinks, base::FEATURE_DISABLED_BY_DEFAULT);
// Kill switch for recovering from wedged NativePages during tab unfreezing.
BASE_FEATURE(kRecoverFromUncreatableNativePage, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kReengagementNotification, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kRemoveExtraHeadersOnCrossOriginRedirect, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kRestoreTabGroupsOnFre, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSafetyFrePromo, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kScheduleWindowCleaning, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSessionRestoreAfterCrash, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsIaReorganization, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsInTab, base::FEATURE_ENABLED_BY_DEFAULT);
// SettingsInTab kill switch for desktop Android. https://crbug.com/556881398
BASE_FEATURE(kSettingsInTabDesktop, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsInTabUrlNav, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsNavRail, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSettingsSearchCollapsibleSearchBox, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kShareCustomActionsInCCT, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kShowBottomChinOnSmallTablets, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kShowTabListAnimations, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSidePanelTopHairlineRefactorAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSkipDetachedTabResizeOnSizeChanged, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSkipDuplicateOnUrlUpdated, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSkipOverscrollGlowPreload, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kStartSurfaceReturnTime, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSubmenusInAppMenu, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSubmenusInAppMenuLff, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSuppressAccessibilityOnDeferredContentView, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabBottomSheet, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabBottomSheetEdgeToEdge, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabBottomSheetFullHeight, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabBottomSheetHalfHeight, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabBottomSheetResizeWebview, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabBottomSheetSmoothKeyboardResize, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabClosureCommittedMethodRefactor, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabGroupActionsSubmenus, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabGroupContextMenuLiveTitleUpdate, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabSearchForDesktop, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabSharingToolbarAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabStateAttributesMarkDirtyEagerly, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabStorageSqlitePrototype, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabStripLinkDragDrop, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabStripStopSpinnerOnLoadStop, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabStripSwitchTabOnMouseDown, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabSwitcherDragDropAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabSwitcherGroupSuggestionsAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabSwitcherGroupSuggestionsTestModeAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabSwitcherMessagesOnDesktopWindowingKillSwitch, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabUiDataVirtualization, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabWindowManagerReportIndicesMismatch, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTabbedCctIfAllowedByEmbedder, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTabbedCctIfEnabledByEmbedder, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTestDefaultDisabled, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTestDefaultEnabled, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTextHighlightFullLink, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kThreeDotMenuBackButton, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTipsSelfService, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kToolbarCaptureFixForSPAs, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kToolbarPhoneAnimationRefactor, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kToolbarProgressBarRefactor, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kToolbarSnapshotRefactor, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTopToolbarSceneLayerSkipUpdateOnProgress, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTouchToSearchCallout, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTrimMemoryBackgroundIsSevere, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTrustedWebActivityContactsDelegation, base::FEATURE_DISABLED_BY_DEFAULT);
// If enabled, keep logging and reporting UMA while chrome is backgrounded.
BASE_FEATURE(kUmaBackgroundSessions,"UMABackgroundSessions", base::FEATURE_ENABLED_BY_DEFAULT);
// Correctness fixes to Activity tagging for UMA sessions.
BASE_FEATURE(kUmaSessionCorrectnessFixes, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kUndoableTabClosureRework, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kUniversalKeyboardHandling, base::FEATURE_ENABLED_BY_DEFAULT);
// Activate tab with moveTaskToFront() which works in multi-window mode.
BASE_FEATURE(kUseActivityManagerForTabActivation, base::FEATURE_ENABLED_BY_DEFAULT);
// Use AppTask.startActivity to bypass Background Activity Launch (BAL) restrictions.
BASE_FEATURE(kUseAppTaskForCustomTabActivation, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kUsePLinkInHelp, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kUseWebUiBookmarksAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kUseWebUiNtp3PDSE, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kUseWebUiNtpAndroid, BUILDFLAG(IS_DESKTOP_ANDROID) ? base::FEATURE_ENABLED_BY_DEFAULT : base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kUserEducationAggressivelyCooldownIphs, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kUserEducationBlueBubbleCooldownGroup, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kUserEducationEnterprisePolicy, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kUserEducationFramework, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kUserEducationInterruptiveCooldownGroup, base::FEATURE_DISABLED_BY_DEFAULT);
// Verify sign-in state on startup.
BASE_FEATURE(kVerifyStartupSigninState, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kVirtualKeyboardLiveHeightOnceSettled, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kVirtualKeyboardTransientInnerHeightFix, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kWebAppNavigationBarThemeColor, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kWebAppShortEdgesCutoutMode, base::FEATURE_DISABLED_BY_DEFAULT);
// Shows only the remote device name on the Android notification instead of
// a descriptive text.
BASE_FEATURE(kWebOtpCrossDeviceSimpleString, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kXplatSyncedSetupThemes, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_RUNTIME_MUTABLE_FEATURE(kIgnoreNewIntentsDuringStartup, base::FEATURE_ENABLED_BY_DEFAULT);
// go/keep-sorted end
// BASE_FEATURE_END

// FeatureParams exposed to Java through the k*ParamsExposedToJava arrays.
// Alphabetical:
// go/keep-sorted start sticky_comments=yes
// Whether to skip the device check when donating multiple data sources to
// auxiliary search.
BASE_FEATURE_PARAM(bool,
                   kAndroidAppIntegrationMultiDataSourceSkipDeviceCheck,
                   &kAndroidAppIntegrationMultiDataSource,
                   "multi_data_source_skip_device_check",
                   false);
// Whether to skip the schema check when donating multiple data sources to
// auxiliary search.
BASE_FEATURE_PARAM(bool,
                   kAndroidAppIntegrationMultiDataSourceSkipSchemaCheck,
                   &kAndroidAppIntegrationMultiDataSource,
                   "multi_data_source_skip_schema_check",
                   false);
// Whether to skip all the eligibility checks of the app rating prompt, for
// manual testing.
BASE_FEATURE_PARAM(bool,
                   kAndroidAppRatingPromptBypassChecks,
                   &kAndroidAppRatingPrompt,
                   "bypass_checks",
                   false);
BASE_FEATURE_PARAM(bool,
                   kAndroidDeviceSignalsDisclaimerClearConsent,
                   &kAndroidDeviceSignalsDisclaimer,
                   "clear_device_signals_permission_on_startup",
                   false);
BASE_FEATURE_PARAM(bool,
                   kAndroidThemeResourceProviderForceLight,
                   &kAndroidThemeResourceProvider,
                   "force_light_theme",
                   false);
// Whether to block drawing on cold start until the vertical tabs layout is
// ready.
BASE_FEATURE_PARAM(bool,
                   kAndroidVerticalTabsBlockDrawOnColdStart,
                   &kAndroidVerticalTabs,
                   "block_draw_on_cold_start",
                   true);
// Whether vertical tabs are enabled by default for eligible users who have
// not set a preference.
BASE_FEATURE_PARAM(bool,
                   kAndroidVerticalTabsEnableByDefault,
                   &kAndroidVerticalTabs,
                   "enable_by_default",
                   false);
// Whether to check that Google is Chrome's default search engine before
// showing a Google Bottom Bar variant layout.
BASE_FEATURE_PARAM(bool,
                   kCCTGoogleBottomBarVariantLayoutsGoogleDseCheckEnabled,
                   &kCCTGoogleBottomBarVariantLayouts,
                   "google_bottom_bar_variant_is_google_default_search_engine_check_enabled",
                   false);
// Whether to disable the partner homepage in all countries, instead of only
// in the US.
BASE_FEATURE_PARAM(bool,
                   kDisablePartnerHomepageAndroidApplyToAllCountries,
                   &kDisablePartnerHomepageAndroid,
                   "apply_to_all_countries",
                   false);
// Whether to also disable the partner homepage when deciding what to do when
// there are no tabs left.
BASE_FEATURE_PARAM(bool,
                   kDisablePartnerHomepageAndroidForZeroTabs,
                   &kDisablePartnerHomepageAndroid,
                   "disable_partner_homepage_android_for_zero_tabs",
                   true);
// Whether to disable the animations of the side panel.
BASE_FEATURE_PARAM(bool,
                   kEnableAndroidSidePanelDisableAnimations,
                   &kEnableAndroidSidePanel,
                   "disable_animations",
                   false);
BASE_FEATURE_PARAM(bool,
                   kFREStringChangesPersonalized,
                   &kFREStringChanges,
                   "personalized",
                   false);
BASE_FEATURE_PARAM(bool,
                   kFREStringChangesSafety,
                   &kFREStringChanges,
                   "safety",
                   false);
BASE_FEATURE_PARAM(bool,
                   kFREStringChangesSeamlessness,
                   &kFREStringChanges,
                   "seamlessness",
                   false);
// Whether the home button removal applies to all countries, instead of only
// to the US.
BASE_FEATURE_PARAM(bool,
                   kHomeButtonRemovalApplyToAllCountries,
                   &kHomeButtonRemoval,
                   "apply_to_all_countries",
                   false);
// Whether to remove the home button on all pages.
BASE_FEATURE_PARAM(bool,
                   kHomeButtonRemovalEverywhere,
                   &kHomeButtonRemoval,
                   "remove_home_button_everywhere",
                   false);
// Whether to remove the home button on all pages except the NTP.
BASE_FEATURE_PARAM(bool,
                   kHomeButtonRemovalKeepOnNtp,
                   &kHomeButtonRemoval,
                   "keep_home_button_on_ntp",
                   false);
// Whether desktop devices are exempt from the home button removal, with the
// homepage disabled by default instead.
BASE_FEATURE_PARAM(bool,
                   kHomeButtonRemovalSetDefaultToFalseOnHomepageOnDesktop,
                   &kHomeButtonRemoval,
                   "set_default_to_false_on_homepage_on_desktop",
                   true);
// Whether filling in forms is enabled for inline PDFs.
BASE_FEATURE_PARAM(bool,
                   kInlinePdfV2EnableFormFilling,
                   &kInlinePdfV2,
                   "enable_form_filling",
                   false);
// Whether to adjust the height of the top controls for the tab strip at
// startup, before native is initialized.
BASE_FEATURE_PARAM(bool,
                   kLockTopControlsForceAdjustHeightOnStartup,
                   &kLockTopControlsOnLargeTabletsV2,
                   "adjust_tab_strip_on_startup",
                   true);
BASE_FEATURE_PARAM(bool,
                   kMostVisitedTilesReselectLaxPath,
                   &kMostVisitedTilesReselect,
                   "lax_path",
                   false);
BASE_FEATURE_PARAM(bool,
                   kMostVisitedTilesReselectLaxQuery,
                   &kMostVisitedTilesReselect,
                   "lax_query",
                   false);
BASE_FEATURE_PARAM(bool,
                   kMostVisitedTilesReselectLaxRef,
                   &kMostVisitedTilesReselect,
                   "lax_ref",
                   false);
BASE_FEATURE_PARAM(bool,
                   kMostVisitedTilesReselectLaxSchemeHost,
                   &kMostVisitedTilesReselect,
                   "lax_scheme_host",
                   false);
BASE_FEATURE_PARAM(bool,
                   kNtpAuroraChangeButtonColor,
                   &kNtpAurora,
                   "change_button_color",
                   false);
// Whether to take the language of a page into account when checking whether
// the page is readable.
BASE_FEATURE_PARAM(bool,
                   kShouldConsiderLanguageInOverviewReadability,
                   &kReadAloudAudioOverviews,
                   "read_aloud_audio_overviews_should_consider_language_in_overview_readability",
                   true);
// Whether to animate the search box when swiping between panes of the hub.
BASE_FEATURE_PARAM(bool,
                   kSwipeToSwitchPaneAnimateSearchBox,
                   &kEnableSwipeToSwitchPane,
                   "animate_search_box",
                   false);
// Whether to suppress the bottom toolbar while the tab bottom sheet is open.
BASE_FEATURE_PARAM(bool,
                   kTabBottomSheetSuppressBottomToolbarWhileOpen,
                   &kTabBottomSheet,
                   "suppress_bottom_toolbar_while_open",
                   false);
// Whether to always show the Tips opt-in promo, for testing.
BASE_FEATURE_PARAM(bool,
                   kTipsSelfServiceAlwaysShowOptInPromo,
                   &kTipsSelfService,
                   "always_show_opt_in_promo",
                   false);
// Whether to clear the prefs that record which feature tips were shown, for
// testing.
BASE_FEATURE_PARAM(bool,
                   kTipsSelfServiceResetFeatureTipShown,
                   &kTipsSelfService,
                   "reset_feature_tip_shown",
                   false);
BASE_FEATURE_PARAM(bool,
                   kTouchToSearchCalloutIph,
                   &kTouchToSearchCallout,
                   "iph",
                   false);
// Whether web apps with the standalone display mode use the short-edges
// cutout mode.
BASE_FEATURE_PARAM(bool,
                   kWebAppShortEdgesCutoutModeStandalone,
                   &kWebAppShortEdgesCutoutMode,
                   "enable_standalone",
                   false);
// Whether trusted web activities use the short-edges cutout mode.
BASE_FEATURE_PARAM(bool,
                   kWebAppShortEdgesCutoutModeTwa,
                   &kWebAppShortEdgesCutoutMode,
                   "enable_twa",
                   false);
BASE_FEATURE_PARAM(bool,
                   kXplatSyncedSetupThemesObservationOnly,
                   &kXplatSyncedSetupThemes,
                   "observation_only",
                   false);
// The height of the Google Bottom Bar in DP, when its variant is NO_VARIANT.
BASE_FEATURE_PARAM(int,
                   kCCTGoogleBottomBarNoVariantHeightDp,
                   &kCCTGoogleBottomBar,
                   "google_bottom_bar_no_variant_height_dp",
                   64);
// The height of the Google Bottom Bar in DP, when its variant is SINGLE_DECKER.
BASE_FEATURE_PARAM(int,
                   kCCTGoogleBottomBarVariantLayoutsSingleDeckerHeightDp,
                   &kCCTGoogleBottomBarVariantLayouts,
                   "google_bottom_bar_single_decker_height_dp",
                   62);
// The variant layout of the Google Bottom Bar, as a
// GoogleBottomBarVariantLayoutType. Defaults to DOUBLE_DECKER.
BASE_FEATURE_PARAM(int,
                   kCCTGoogleBottomBarVariantLayoutsVariantLayout,
                   &kCCTGoogleBottomBarVariantLayouts,
                   "google_bottom_bar_variant_layout",
                   1);
// The minimum timeout in minutes that a Custom Tab can request for resetting
// itself.
BASE_FEATURE_PARAM(int,
                   kCCTResetMinimumTimeoutMinutesAllowed,
                   &kCCTResetTimeoutAllowed,
                   "minimum_reset_timeout_mins_allowed",
                   30);
// If positive, the timeout in minutes used for resetting Custom Tabs instead
// of the one requested by the embedder. Only for overrides and testing.
BASE_FEATURE_PARAM(int,
                   kCCTResetTimeoutMinutesOverride,
                   &kCCTResetTimeoutAllowed,
                   "reset_timeout_mins_override",
                   0);
BASE_FEATURE_PARAM(int,
                   kClampAutomotiveScalingMaxScalingPercentage,
                   &kClampAutomotiveScaling,
                   "max_automotive_scaling_percentage",
                   150);
// The amount of latency to inject during Clank startup, in milliseconds.
BASE_FEATURE_PARAM(int,
                   kClankStartupLatencyInjectionAmountMs,
                   &kClankStartupLatencyInjection,
                   "latency_injection_amount_millis",
                   0);
// The delay in milliseconds after a page finishes loading before showing the
// in-product help for the back gesture.
BASE_FEATURE_PARAM(int,
                   kGestureUserEducationPageDelay,
                   &kGestureUserEducationBackSwipe,
                   "gesture-user-education-page-delay",
                   4000);
BASE_FEATURE_PARAM(int,
                   kNotificationTrampolineImmediateJobDurationMs,
                   &kNotificationTrampoline,
                   "minimum_job_duration_millis",
                   10);
BASE_FEATURE_PARAM(int,
                   kNotificationTrampolineLongJobDurationMs,
                   &kNotificationTrampoline,
                   "long_job_duration_millis",
                   8000);
BASE_FEATURE_PARAM(int,
                   kNotificationTrampolineNormalJobDurationMs,
                   &kNotificationTrampoline,
                   "normal_job_duration_millis",
                   1000);
BASE_FEATURE_PARAM(int,
                   kNotificationTrampolineTimeoutPriorNativeInitMs,
                   &kNotificationTrampoline,
                   "timeout_in_millis_prior_native_init",
                   5000);
BASE_FEATURE_PARAM(int,
                   kNtpAuroraPaddingStyle,
                   &kNtpAurora,
                   "padding_style",
                   0);
BASE_FEATURE_PARAM(int,
                   kNtpAuroraV2ActionChips,
                   &kNtpAuroraV2,
                   "action_chips",
                   0);
BASE_FEATURE_PARAM(int,
                   kNtpAuroraV2LayoutType,
                   &kNtpAuroraV2,
                   "layout_type",
                   0);
// The minimum Android SDK version that Chrome updates support, or -1 for the
// minimum SDK version of the APK.
BASE_FEATURE_PARAM(int,
                   kOmahaMinSdkVersionMinSdkVersion,
                   &kOmahaMinSdkVersionAndroid,
                   "min_sdk_version",
                   -1);
// The percentage points to add to the playback speed of audio overviews.
BASE_FEATURE_PARAM(int,
                   kReadAloudAudioOverviewsSpeedAdditionPercentage,
                   &kReadAloudAudioOverviews,
                   "read_aloud_audio_overviews_speed_addition_percentage",
                   10);
BASE_FEATURE_PARAM(int,
                   kStartSurfaceReturnTimeTabletSecs,
                   &kStartSurfaceReturnTime,
                   "start_surface_return_time_on_tablet_seconds",
                   14400);
BASE_FEATURE_PARAM(int,
                   kTabWindowManagerReportIndicesMismatchTimeDiffThresholdMs,
                   &kTabWindowManagerReportIndicesMismatch,
                   "activity_creation_timestamp_diff_threshold_ms",
                   1000);
// The order of the Google Bottom Bar buttons.
BASE_FEATURE_PARAM(std::string,
                   kCCTGoogleBottomBarButtonList,
                   &kCCTGoogleBottomBar,
                   "google_bottom_bar_button_list",
                   "");
// Comma-separated list of the manufacturers and brands of the devices on which
// minimized Custom Tabs are disabled on Android R, because some of them crash
// when entering picture-in-picture mode. See: https://crbug.com/41492145.
BASE_FEATURE_PARAM(std::string,
                   kCCTMinimizedEnabledByDefaultManufacturerExcludeList,
                   &kCCTMinimizedEnabledByDefault,
                   "manufacturer_exclude_list",
                   "xiaomi");
BASE_FEATURE_PARAM(std::string,
                   kCCTResizableForThirdPartiesAllowlistEntries,
                   &kCCTResizableForThirdParties,
                   "allowlist_entries",
                   "");
BASE_FEATURE_PARAM(std::string,
                   kCCTResizableForThirdPartiesDefaultPolicy,
                   &kCCTResizableForThirdParties,
                   "default_policy",
                   "use-denylist");
BASE_FEATURE_PARAM(std::string,
                   kCCTResizableForThirdPartiesDenylistEntries,
                   &kCCTResizableForThirdParties,
                   "denylist_entries",
                   "");
// Comma-separated list of the languages supported by audio overviews.
BASE_FEATURE_PARAM(std::string,
                   kReadAloudAudioOverviewsSupportedLanguages,
                   &kReadAloudAudioOverviews,
                   "read_aloud_audio_overviews_supported_languages",
                   "en");
BASE_FEATURE_PARAM(std::string,
                   kSettingsIaReorganizationArm,
                   &kSettingsIaReorganization,
                   "arm",
                   "direction_1");
// The phase of the migration from the legacy tab persistence store to the tab
// state store, as one of the TabStateStorageFlagHelper.PHASE_* values.
BASE_FEATURE_PARAM(std::string,
                   kTabStorageSqlitePrototypePhase,
                   &kTabStorageSqlitePrototype,
                   "phase",
                   "");
BASE_FEATURE_PARAM(std::string,
                   kUsePLinkInHelpHomepageContexts,
                   &kUsePLinkInHelp,
                   "extra_homepage_help_contexts",
                   "");
// go/keep-sorted end

// clang-format on

}  // namespace android
}  // namespace chrome

DEFINE_JNI(ChromeFeatureMap)
