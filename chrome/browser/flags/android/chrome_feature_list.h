// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FLAGS_ANDROID_CHROME_FEATURE_LIST_H_
#define CHROME_BROWSER_FLAGS_ANDROID_CHROME_FEATURE_LIST_H_

#include <jni.h>

#include <string>

#include "base/feature.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "extensions/buildflags/buildflags.h"

namespace chrome::android {

// Clang formatting is turned off so that long names don't extend to two lines,
// which makes it easier to have scripts that automatically add new flags
// correctly.

// clang-format off

// Alphabetical:
// BASE_DECLARE_FEATURE_START
// go/keep-sorted start
BASE_DECLARE_FEATURE(kAccountForSuppressedKeyboardInsets);
BASE_DECLARE_FEATURE(kAccountPickerDialog);
BASE_DECLARE_FEATURE(kActorLiveNotification);
BASE_DECLARE_FEATURE(kActorNotificationIntentRouting);
BASE_DECLARE_FEATURE(kActorNotificationOptInMessage);
BASE_DECLARE_FEATURE(kActorSilenceNotificationsAfterFirstWorking);
BASE_DECLARE_FEATURE(kActorStepProgressNotification);
BASE_DECLARE_FEATURE(kAllocInstanceIdIncreasedDefaultRange);
BASE_DECLARE_FEATURE(kAllowMultipleMediaNotifications);
BASE_DECLARE_FEATURE(kAlwaysDrawCompositedToolbarHairline);
BASE_DECLARE_FEATURE(kAndroidActorTaskTimeout);
BASE_DECLARE_FEATURE(kAndroidAdaptiveUiTransitions);
BASE_DECLARE_FEATURE(kAndroidAnimatedProgressBarInViz);
BASE_DECLARE_FEATURE(kAndroidAppIntegrationMultiDataSource);
BASE_DECLARE_FEATURE(kAndroidAppRatingPrompt);
BASE_DECLARE_FEATURE(kAndroidAtomsLogging);
BASE_DECLARE_FEATURE(kAndroidAutoProjected);
BASE_DECLARE_FEATURE(kAndroidAutofillPrefObserver);
BASE_DECLARE_FEATURE(kAndroidBeforeUnloadSupport);
BASE_DECLARE_FEATURE(kAndroidBookmarkBarDragDrop);
BASE_DECLARE_FEATURE(kAndroidBookmarkBarUiController);
BASE_DECLARE_FEATURE(kAndroidBottomBar);
BASE_DECLARE_FEATURE(kAndroidBricksNativePage);
BASE_DECLARE_FEATURE(kAndroidCloseAllTabsRetainsPinnedTabs);
BASE_DECLARE_FEATURE(kAndroidContextMenuDisabledMenuItems);
BASE_DECLARE_FEATURE(kAndroidDesktopBookmarkDialog);
BASE_DECLARE_FEATURE(kAndroidDesktopBookmarkLayout);
BASE_DECLARE_FEATURE(kAndroidDesktopBookmarkPopup);
BASE_DECLARE_FEATURE(kAndroidDesktopHistoryLayout);
BASE_DECLARE_FEATURE(kAndroidDesktopWebUiDownloads);
BASE_DECLARE_FEATURE(kAndroidDesktopWebUiHistory);
BASE_DECLARE_FEATURE(kAndroidDevToolsDocking);
BASE_DECLARE_FEATURE(kAndroidDeviceSignalsDisclaimer);
BASE_DECLARE_FEATURE(kAndroidElegantTextHeight);
BASE_DECLARE_FEATURE(kAndroidFirstRunLaunchBounds);
BASE_DECLARE_FEATURE(kAndroidFreLayoutUpdate);
BASE_DECLARE_FEATURE(kAndroidHistoryClustering);
BASE_DECLARE_FEATURE(kAndroidKeyboardShortcutHints);
BASE_DECLARE_FEATURE(kAndroidKeyboardShortcutOpenFile);
BASE_DECLARE_FEATURE(kAndroidMultiprofile);
BASE_DECLARE_FEATURE(kAndroidNewManagementNotice);
BASE_DECLARE_FEATURE(kAndroidNewTabButtonTabstripWebUI);
BASE_DECLARE_FEATURE(kAndroidOmniboxFocusedNewTabPage);
BASE_DECLARE_FEATURE(kAndroidOpenIncognitoAsWindowRestrictions);
BASE_DECLARE_FEATURE(kAndroidPageInfoAsAppMenuItem);
BASE_DECLARE_FEATURE(kAndroidPrewarmAccessibilityState);
BASE_DECLARE_FEATURE(kAndroidPrewarmPluralRules);
BASE_DECLARE_FEATURE(kAndroidProgressBarCancelOnWindowInvisible);
BASE_DECLARE_FEATURE(kAndroidProgressBarVisualUpdate);
BASE_DECLARE_FEATURE(kAndroidRestoreOnStartupPolicy);
BASE_DECLARE_FEATURE(kAndroidSaveCardNonBlockingDialog);
BASE_DECLARE_FEATURE(kAndroidSetGoogleAccountInHelp);
BASE_DECLARE_FEATURE(kAndroidSettingsUrl);
BASE_DECLARE_FEATURE(kAndroidSwapPressureTabDiscard);
BASE_DECLARE_FEATURE(kAndroidTabDeclutterArchiveOnDesktop);
BASE_DECLARE_FEATURE(kAndroidTabDeclutterDedupeTabIdsKillSwitch);
BASE_DECLARE_FEATURE(kAndroidTabPersistentStoreActiveTabPrefs);
BASE_DECLARE_FEATURE(kAndroidTabSkipSaveTabsKillswitch);
BASE_DECLARE_FEATURE(kAndroidTabUiRefactor);
BASE_DECLARE_FEATURE(kAndroidTabstripStartupCaptureBugFix);
BASE_DECLARE_FEATURE(kAndroidThemeResourceProvider);
BASE_DECLARE_FEATURE(kAndroidToolbarCaptureOnDesktop);
BASE_DECLARE_FEATURE(kAndroidToolbarScrollAblation);
BASE_DECLARE_FEATURE(kAndroidVerticalTabs);
BASE_DECLARE_FEATURE(kAndroidWebUiTabGroupsPane);
BASE_DECLARE_FEATURE(kAndroidXRUsesSurfaceControl);
BASE_DECLARE_FEATURE(kAndroidXrImmersivePlayer);
BASE_DECLARE_FEATURE(kAndroidZoomImmersive);
BASE_DECLARE_FEATURE(kAnimatedImageDragShadow);
BASE_DECLARE_FEATURE(kAnnotatedPageContentsVirtualStructure);
BASE_DECLARE_FEATURE(kApb144Patch1);
BASE_DECLARE_FEATURE(kApb144Patch2);
BASE_DECLARE_FEATURE(kApb144Patch3);
BASE_DECLARE_FEATURE(kApb144Patch4);
BASE_DECLARE_FEATURE(kApb144Patch6);
BASE_DECLARE_FEATURE(kApb144Patch7);
BASE_DECLARE_FEATURE(kApb144Patch8);
BASE_DECLARE_FEATURE(kAppSpecificHistory);
BASE_DECLARE_FEATURE(kAppSpecificHistoryViewIntent);
BASE_DECLARE_FEATURE(kArchivedTabsTeardown);
BASE_DECLARE_FEATURE(kAsyncFirstFrameDrawn);
BASE_DECLARE_FEATURE(kAsyncNotificationManager);
BASE_DECLARE_FEATURE(kAsyncNotificationManagerForDownload);
BASE_DECLARE_FEATURE(kAutomotiveBackButtonBarStreamline);
BASE_DECLARE_FEATURE(kAuxiliarySearchHistoryDonation);
BASE_DECLARE_FEATURE(kAvoidRecreateOnTouchscreenOrColorModeChange);
BASE_DECLARE_FEATURE(kBackGestureReflectsDesktopBehavior);
BASE_DECLARE_FEATURE(kBlockIntentsWhileLocked);
BASE_DECLARE_FEATURE(kBookmarkHtmlImportExport);
BASE_DECLARE_FEATURE(kBookmarkPaneAndroid);
BASE_DECLARE_FEATURE(kBookmarkWidgetV2);
BASE_DECLARE_FEATURE(kBookmarksBarContextMenu);
BASE_DECLARE_FEATURE(kBookmarksBarCutCopyPaste);
BASE_DECLARE_FEATURE(kBookmarksBarNTP);
BASE_DECLARE_FEATURE(kBottomControlsJankImprovement);
BASE_DECLARE_FEATURE(kBottomSheetAsBrowserControls);
BASE_DECLARE_FEATURE(kBottomSheetOnDesktopWindowing);
BASE_DECLARE_FEATURE(kBrowserControlsEarlyResize);
BASE_DECLARE_FEATURE(kBrowserControlsHidingToken);
BASE_DECLARE_FEATURE(kBrowserControlsLockoutDuration);
BASE_DECLARE_FEATURE(kBrowserControlsSnapOnHeightChange);
BASE_DECLARE_FEATURE(kCCTAlwaysOpenInBrowser);
BASE_DECLARE_FEATURE(kCCTBlockTouchesDuringEnterAnimation);
BASE_DECLARE_FEATURE(kCCTClientDataHeader);
BASE_DECLARE_FEATURE(kCCTCloseLogging);
BASE_DECLARE_FEATURE(kCCTDestroyTabWhenModelIsEmpty);
BASE_DECLARE_FEATURE(kCCTDontOverrideIntentMimeType);
BASE_DECLARE_FEATURE(kCCTEarlyInitPowerManager);
BASE_DECLARE_FEATURE(kCCTExtendTrustedCdnPublisher);
BASE_DECLARE_FEATURE(kCCTFreInSameTask);
BASE_DECLARE_FEATURE(kCCTGoogleBottomBar);
BASE_DECLARE_FEATURE(kCCTGoogleBottomBarVariantLayouts);
BASE_DECLARE_FEATURE(kCCTIncognitoAvailableToThirdParty);
BASE_DECLARE_FEATURE(kCCTMinimizedEnabledByDefault);
BASE_DECLARE_FEATURE(kCCTNavigationInfoScreenshot);
BASE_DECLARE_FEATURE(kCCTNavigationMetrics);
BASE_DECLARE_FEATURE(kCCTNavigationalPrefetch);
BASE_DECLARE_FEATURE(kCCTOpenInBrowserButtonIfAllowedByEmbedder);
BASE_DECLARE_FEATURE(kCCTOpenInBrowserButtonIfEnabledByEmbedder);
BASE_DECLARE_FEATURE(kCCTPageContentRequestAllowed);
BASE_DECLARE_FEATURE(kCCTPageContentRequestEnabled);
BASE_DECLARE_FEATURE(kCCTRealtimeEngagementEventsInBackground);
BASE_DECLARE_FEATURE(kCCTReportParallelRequestStatus);
BASE_DECLARE_FEATURE(kCCTReportPrerenderEvents);
BASE_DECLARE_FEATURE(kCCTResetTimeoutAllowed);
BASE_DECLARE_FEATURE(kCCTResetTimeoutSkipConfigurationChanges);
BASE_DECLARE_FEATURE(kCCTResizableForThirdParties);
BASE_DECLARE_FEATURE(kCCTRetainingStateInMemory);
BASE_DECLARE_FEATURE(kCCTTabModalDialog);
BASE_DECLARE_FEATURE(kCCTVerifySessionCallerUid);
BASE_DECLARE_FEATURE(kCacheIsGoogleSigned);
BASE_DECLARE_FEATURE(kCacheIsMultiInstanceApi31Enabled);
BASE_DECLARE_FEATURE(kCctTabResumption);
BASE_DECLARE_FEATURE(kChangeUnfocusedPriority);
BASE_DECLARE_FEATURE(kChromeNativeUrlOverriding);
BASE_DECLARE_FEATURE(kChromeShareScreenshot);
BASE_DECLARE_FEATURE(kChromeSharingHubLaunchAdjacent);
BASE_DECLARE_FEATURE(kChromeSurveyNextAndroid);
BASE_DECLARE_FEATURE(kClampAutomotiveScaling);
BASE_DECLARE_FEATURE(kClankBubbles);
BASE_DECLARE_FEATURE(kClankGlicContextMenu);
BASE_DECLARE_FEATURE(kClankOmniboxMinimization);
BASE_DECLARE_FEATURE(kClankStartupLatencyInjection);
BASE_DECLARE_FEATURE(kClankStartupTabOptimizations);
BASE_DECLARE_FEATURE(kClearIntentWhenRecreated);
BASE_DECLARE_FEATURE(kCommandLineOnNonRooted);
BASE_DECLARE_FEATURE(kCompositorViewRemeasureFix);
BASE_DECLARE_FEATURE(kContextualPanelCloseButton);
BASE_DECLARE_FEATURE(kContextualSearchDisableOnlineDetection);
BASE_DECLARE_FEATURE(kContextualSearchSuppressShortView);
BASE_DECLARE_FEATURE(kCopyLinkToHighlight);
BASE_DECLARE_FEATURE(kCrossDeviceTabPaneAndroid);
BASE_DECLARE_FEATURE(kCrossDeviceTaskHandoff);
BASE_DECLARE_FEATURE(kCrossDeviceTaskHandoffPropagateFormFields);
BASE_DECLARE_FEATURE(kCrossWindowTabGroupOperations);
BASE_DECLARE_FEATURE(kDebugToolbarPositioning);
BASE_DECLARE_FEATURE(kDedupeMediaRouterSessionRegistration);
BASE_DECLARE_FEATURE(kDeferArchivedTabModelCreation);
BASE_DECLARE_FEATURE(kDeferDetachedNativePageFreeze);
BASE_DECLARE_FEATURE(kDeferNavigationStateChanged);
BASE_DECLARE_FEATURE(kDensityChangeRecreationRaceFix);
BASE_DECLARE_FEATURE(kDesktopAndroidBackgroundTabLoading);
BASE_DECLARE_FEATURE(kDesktopAndroidLinkCapturing);
BASE_DECLARE_FEATURE(kDesktopAndroidTWADeleteBrowserData);
BASE_DECLARE_FEATURE(kDesktopAndroidTWADisclosures);
BASE_DECLARE_FEATURE(kDesktopAndroidTWADisclosuresHelpLink);
BASE_DECLARE_FEATURE(kDesktopAndroidWebAppHeaderAppName);
BASE_DECLARE_FEATURE(kDestroyOrphanedReparentingTabs);
BASE_DECLARE_FEATURE(kDestroyOtrProfileOnWindowClose);
BASE_DECLARE_FEATURE(kDeviceAuthenticatorAndroidx);
BASE_DECLARE_FEATURE(kDisableGridTabSwitcher);
BASE_DECLARE_FEATURE(kDisablePartnerHomepageAndroid);
BASE_DECLARE_FEATURE(kDisableScrollbarOfFadingEdgeScrollView);
BASE_DECLARE_FEATURE(kDiscardPageWithCrashedSubframePolicy);
BASE_DECLARE_FEATURE(kDontPrefetchLibraries);
BASE_DECLARE_FEATURE(kDownloadToolbarButtonForDesktop);
BASE_DECLARE_FEATURE(kEdgeToEdgeAutomotive);
BASE_DECLARE_FEATURE(kEdgeToEdgeCustomTabs);
BASE_DECLARE_FEATURE(kEdgeToEdgeEverywhereFullRollout);
BASE_DECLARE_FEATURE(kEdgeToEdgeExtraLogs);
BASE_DECLARE_FEATURE(kEdgeToEdgeMonitorConfigurations);
BASE_DECLARE_FEATURE(kEdgeToEdgeTopInset);
BASE_DECLARE_FEATURE(kEdgeToEdgeTopPageColorSampling);
BASE_DECLARE_FEATURE(kEdgeToEdgeUseBackupNavbarInsets);
BASE_DECLARE_FEATURE(kEnableAndroidSidePanel);
BASE_DECLARE_FEATURE(kEnableAndroidSidePanelDevFeature);
BASE_DECLARE_FEATURE(kEnableAndroidSidePanelLogs);
BASE_DECLARE_FEATURE(kEnableAndroidSidePanelManualResizing);
BASE_DECLARE_FEATURE(kEnableAndroidSplitView);
BASE_DECLARE_FEATURE(kEnableBrowserWindowInterfaceForCustomTabActivity);
BASE_DECLARE_FEATURE(kEnableSwipeToSwitchPane);
BASE_DECLARE_FEATURE(kEnableToolbarPositioningInResizeMode);
BASE_DECLARE_FEATURE(kEnableXAxisActivityTransition);
BASE_DECLARE_FEATURE(kEnforceIncognitoIsolation);
BASE_DECLARE_FEATURE(kExcludeChromeInIncognitoShareSheet);
BASE_DECLARE_FEATURE(kFREStringChanges);
BASE_DECLARE_FEATURE(kFixToolbarHairlineRegression);
BASE_DECLARE_FEATURE(kFloatingPillLayer);
BASE_DECLARE_FEATURE(kFlyoutInBookmarksBar);
BASE_DECLARE_FEATURE(kForceTranslucentNotificationTrampoline);
BASE_DECLARE_FEATURE(kFullscreenInsetsApiMigration);
BASE_DECLARE_FEATURE(kFullscreenInsetsApiMigrationOnAutomotive);
BASE_DECLARE_FEATURE(kGestureUserEducationBackSwipe);
BASE_DECLARE_FEATURE(kGlicBackgroundActuationTabGroupSync);
BASE_DECLARE_FEATURE(kGmsCoreBindServiceOptimization);
BASE_DECLARE_FEATURE(kHighPrioritySiteNotifications);
BASE_DECLARE_FEATURE(kHistoryPaneAndroid);
BASE_DECLARE_FEATURE(kHomeButtonRemoval);
BASE_DECLARE_FEATURE(kHungRendererDialogAndroid);
BASE_DECLARE_FEATURE(kIgnoreNewIntentsDuringStartup);
BASE_DECLARE_FEATURE(kInAppUpdateFlow);
BASE_DECLARE_FEATURE(kInAppWindowManagerDeprecation);
BASE_DECLARE_FEATURE(kIncognitoAsWindowFullScreen);
BASE_DECLARE_FEATURE(kIncognitoModeForcedAndroid);
BASE_DECLARE_FEATURE(kIncognitoScreenshot);
BASE_DECLARE_FEATURE(kInlinePdfV2);
BASE_DECLARE_FEATURE(kInlinePdfV2Download);
BASE_DECLARE_FEATURE(kInlinePdfV2Incognito);
BASE_DECLARE_FEATURE(kKeyboardEscBackNavigation);
BASE_DECLARE_FEATURE(kLanguagesPreference);
BASE_DECLARE_FEATURE(kLinkHoverStatusBar);
BASE_DECLARE_FEATURE(kLoadAllTabsAtStartup);
BASE_DECLARE_FEATURE(kLocationBarModelOptimizations);
BASE_DECLARE_FEATURE(kLockTopControlsOnLargeTabletsV2);
BASE_DECLARE_FEATURE(kLongScreenshotsLenientMemoryCheck);
BASE_DECLARE_FEATURE(kLongScreenshotsNoMemoryCheck);
BASE_DECLARE_FEATURE(kLongScreenshotsNumViewports);
BASE_DECLARE_FEATURE(kMatchSideNavbarToBrowserControls);
BASE_DECLARE_FEATURE(kMayLaunchUrlUsesSeparateStoragePartition);
BASE_DECLARE_FEATURE(kMediaCaptureDeferBringTabToFront);
BASE_DECLARE_FEATURE(kMediaCaptureNotificationRefreshMediaTypes);
BASE_DECLARE_FEATURE(kMostVisitedTilesReselect);
BASE_DECLARE_FEATURE(kMoveToFrontInLaunchIntentDispatcher);
BASE_DECLARE_FEATURE(kNavigationListMenu);
BASE_DECLARE_FEATURE(kNewTabPageCustomizationThemeDebug);
BASE_DECLARE_FEATURE(kNotificationPermissionVariant);
BASE_DECLARE_FEATURE(kNotificationTrampoline);
BASE_DECLARE_FEATURE(kNotificationTrampolineNoNewTask);
BASE_DECLARE_FEATURE(kNtpAurora);
BASE_DECLARE_FEATURE(kNtpAuroraV2);
BASE_DECLARE_FEATURE(kOctoberTestUXR);
BASE_DECLARE_FEATURE(kOffloadStartupSettingsObservers);
BASE_DECLARE_FEATURE(kOmahaMinSdkVersionAndroid);
BASE_DECLARE_FEATURE(kOmniboxFuseboxUserEdTabPickerHeader);
BASE_DECLARE_FEATURE(kOnDemandBackgroundTabContextCaptureOptimization);
BASE_DECLARE_FEATURE(kOnStartupSettingsUiDesktop);
BASE_DECLARE_FEATURE(kOneStepAimAccess);
BASE_DECLARE_FEATURE(kOpenDownloadInPreferredApp);
BASE_DECLARE_FEATURE(kOptimizeGeolocationHeaderGeneration);
BASE_DECLARE_FEATURE(kPageAnnotationsService);
BASE_DECLARE_FEATURE(kPageContentProvider);
BASE_DECLARE_FEATURE(kPartnerCustomizationsUma);
BASE_DECLARE_FEATURE(kPdfLauncherActivity);
BASE_DECLARE_FEATURE(kPdfReuseFragment);
BASE_DECLARE_FEATURE(kPersistAcrossReboots);
BASE_DECLARE_FEATURE(kPersistAcrossRebootsDebugLogs);
BASE_DECLARE_FEATURE(kPictureInPictureMovesToolbarAndroid);
BASE_DECLARE_FEATURE(kPreconnectOnTabCreation);
BASE_DECLARE_FEATURE(kPrintFallbackToPrimaryMainFrame);
BASE_DECLARE_FEATURE(kPrintSelectionMenu);
BASE_DECLARE_FEATURE(kProtectRecentlyVisibleTab);
BASE_DECLARE_FEATURE(kQueuedCompositorWebContentsUpdates);
BASE_DECLARE_FEATURE(kReadAloudAudioOverviews);
BASE_DECLARE_FEATURE(kReadAloudIPHMenuButtonHighlightCCT);
BASE_DECLARE_FEATURE(kReadAloudServerExperiments);
BASE_DECLARE_FEATURE(kReaderModeBlurTransitionAnimation);
BASE_DECLARE_FEATURE(kReaderModeCpaReentry);
BASE_DECLARE_FEATURE(kReaderModeCpaSnoozePolicy);
BASE_DECLARE_FEATURE(kReaderModeDelayBottomSheetPeek);
BASE_DECLARE_FEATURE(kReaderModeToggleLinks);
BASE_DECLARE_FEATURE(kRecoverFromUncreatableNativePage);
BASE_DECLARE_FEATURE(kReengagementNotification);
BASE_DECLARE_FEATURE(kRemoveExtraHeadersOnCrossOriginRedirect);
BASE_DECLARE_FEATURE(kRestoreTabGroupsOnFre);
BASE_DECLARE_FEATURE(kSafetyFrePromo);
BASE_DECLARE_FEATURE(kScheduleWindowCleaning);
BASE_DECLARE_FEATURE(kSessionRestoreAfterCrash);
BASE_DECLARE_FEATURE(kSettingsIaReorganization);
BASE_DECLARE_FEATURE(kSettingsInTab);
BASE_DECLARE_FEATURE(kSettingsInTabDesktop);
BASE_DECLARE_FEATURE(kSettingsInTabUrlNav);
BASE_DECLARE_FEATURE(kSettingsNavRail);
BASE_DECLARE_FEATURE(kSettingsSearchCollapsibleSearchBox);
BASE_DECLARE_FEATURE(kShareCustomActionsInCCT);
BASE_DECLARE_FEATURE(kSharingHubLinkToggle);
BASE_DECLARE_FEATURE(kShowBottomChinOnSmallTablets);
BASE_DECLARE_FEATURE(kShowTabListAnimations);
BASE_DECLARE_FEATURE(kSidePanelTopHairlineRefactorAndroid);
BASE_DECLARE_FEATURE(kSkipDetachedTabResizeOnSizeChanged);
BASE_DECLARE_FEATURE(kSkipDuplicateOnUrlUpdated);
BASE_DECLARE_FEATURE(kSkipOverscrollGlowPreload);
BASE_DECLARE_FEATURE(kStartSurfaceReturnTime);
BASE_DECLARE_FEATURE(kSubmenusInAppMenu);
BASE_DECLARE_FEATURE(kSubmenusInAppMenuLff);
BASE_DECLARE_FEATURE(kSuppressAccessibilityOnDeferredContentView);
BASE_DECLARE_FEATURE(kTabBottomSheet);
BASE_DECLARE_FEATURE(kTabBottomSheetEdgeToEdge);
BASE_DECLARE_FEATURE(kTabBottomSheetFullHeight);
BASE_DECLARE_FEATURE(kTabBottomSheetHalfHeight);
BASE_DECLARE_FEATURE(kTabBottomSheetResizeWebview);
BASE_DECLARE_FEATURE(kTabBottomSheetSmoothKeyboardResize);
BASE_DECLARE_FEATURE(kTabClosureCommittedMethodRefactor);
BASE_DECLARE_FEATURE(kTabGroupActionsSubmenus);
BASE_DECLARE_FEATURE(kTabGroupContextMenuLiveTitleUpdate);
BASE_DECLARE_FEATURE(kTabSearchForDesktop);
BASE_DECLARE_FEATURE(kTabSharingToolbarAndroid);
BASE_DECLARE_FEATURE(kTabStateAttributesMarkDirtyEagerly);
BASE_DECLARE_FEATURE(kTabStorageSqlitePrototype);
BASE_DECLARE_FEATURE(kTabStripLinkDragDrop);
BASE_DECLARE_FEATURE(kTabStripStopSpinnerOnLoadStop);
BASE_DECLARE_FEATURE(kTabStripSwitchTabOnMouseDown);
BASE_DECLARE_FEATURE(kTabSwitcherDragDropAndroid);
BASE_DECLARE_FEATURE(kTabSwitcherGroupSuggestionsAndroid);
BASE_DECLARE_FEATURE(kTabSwitcherGroupSuggestionsTestModeAndroid);
BASE_DECLARE_FEATURE(kTabSwitcherMessagesOnDesktopWindowingKillSwitch);
BASE_DECLARE_FEATURE(kTabUiDataVirtualization);
BASE_DECLARE_FEATURE(kTabWindowManagerReportIndicesMismatch);
BASE_DECLARE_FEATURE(kTabbedCctIfAllowedByEmbedder);
BASE_DECLARE_FEATURE(kTabbedCctIfEnabledByEmbedder);
BASE_DECLARE_FEATURE(kTestDefaultDisabled);
BASE_DECLARE_FEATURE(kTestDefaultEnabled);
BASE_DECLARE_FEATURE(kTextHighlightFullLink);
BASE_DECLARE_FEATURE(kThreeDotMenuBackButton);
BASE_DECLARE_FEATURE(kTipsSelfService);
BASE_DECLARE_FEATURE(kToolbarCaptureFixForSPAs);
BASE_DECLARE_FEATURE(kToolbarPhoneAnimationRefactor);
BASE_DECLARE_FEATURE(kToolbarProgressBarRefactor);
BASE_DECLARE_FEATURE(kToolbarSnapshotRefactor);
BASE_DECLARE_FEATURE(kTopToolbarSceneLayerSkipUpdateOnProgress);
BASE_DECLARE_FEATURE(kTouchToSearchCallout);
BASE_DECLARE_FEATURE(kTrimMemoryBackgroundIsSevere);
BASE_DECLARE_FEATURE(kTrustedWebActivityContactsDelegation);
BASE_DECLARE_FEATURE(kUmaBackgroundSessions);
BASE_DECLARE_FEATURE(kUmaSessionCorrectnessFixes);
BASE_DECLARE_FEATURE(kUndoableTabClosureRework);
BASE_DECLARE_FEATURE(kUniversalKeyboardHandling);
BASE_DECLARE_FEATURE(kUseActivityManagerForTabActivation);
BASE_DECLARE_FEATURE(kUseAppTaskForCustomTabActivation);
BASE_DECLARE_FEATURE(kUsePLinkInHelp);
BASE_DECLARE_FEATURE(kUseWebUiBookmarksAndroid);
BASE_DECLARE_FEATURE(kUseWebUiNtp3PDSE);
BASE_DECLARE_FEATURE(kUseWebUiNtpAndroid);
// Only takes effect while kUserEducationFramework is also enabled.
BASE_DECLARE_FEATURE(kUserEducationAggressivelyCooldownIphs);
// Only takes effect while kUserEducationFramework is also enabled.
BASE_DECLARE_FEATURE(kUserEducationBlueBubbleCooldownGroup);
// Only takes effect while kUserEducationFramework is also enabled.
BASE_DECLARE_FEATURE(kUserEducationEnterprisePolicy);
// Top-level flag for the Android User Education framework. The four
// kUserEducation* sub-flags (aggressive IPH cooldown, blue bubble cooldown
// group, enterprise policy, interruptive IPH cooldown group) are only honored
// while this flag is also enabled, so every caller checks both.
BASE_DECLARE_FEATURE(kUserEducationFramework);
// Only takes effect while kUserEducationFramework is also enabled.
BASE_DECLARE_FEATURE(kUserEducationInterruptiveCooldownGroup);
BASE_DECLARE_FEATURE(kVerifyStartupSigninState);
BASE_DECLARE_FEATURE(kVirtualKeyboardLiveHeightOnceSettled);
BASE_DECLARE_FEATURE(kVirtualKeyboardTransientInnerHeightFix);
// TODO(crbug.com/543076349): When removing this flag, move navigation bar color
// setup to BaseCustomTabActivity#performPreInflationStartup() and remove the
// calls from CustomTabActivity and finishNativeInitialization().
BASE_DECLARE_FEATURE(kWebAppNavigationBarThemeColor);
BASE_DECLARE_FEATURE(kWebAppShortEdgesCutoutMode);
BASE_DECLARE_FEATURE(kWebOtpCrossDeviceSimpleString);
BASE_DECLARE_FEATURE(kXplatSyncedSetupThemes);
// go/keep-sorted end
// BASE_DECLARE_FEATURE_END

// clang-format on

// FeatureParams exposed to Java through the k*ParamsExposedToJava arrays.
// Alphabetical:
// go/keep-sorted start
BASE_DECLARE_FEATURE_PARAM(bool, kAndroidAppRatingPromptBypassChecks);
BASE_DECLARE_FEATURE_PARAM(bool, kAndroidDeviceSignalsDisclaimerClearConsent);
BASE_DECLARE_FEATURE_PARAM(bool, kAndroidThemeResourceProviderForceLight);
BASE_DECLARE_FEATURE_PARAM(bool, kAndroidVerticalTabsBlockDrawOnColdStart);
BASE_DECLARE_FEATURE_PARAM(bool, kAndroidVerticalTabsEnableByDefault);
BASE_DECLARE_FEATURE_PARAM(bool, kDisablePartnerHomepageAndroidForZeroTabs);
BASE_DECLARE_FEATURE_PARAM(bool, kEnableAndroidSidePanelDisableAnimations);
BASE_DECLARE_FEATURE_PARAM(bool, kFREStringChangesPersonalized);
BASE_DECLARE_FEATURE_PARAM(bool, kFREStringChangesSafety);
BASE_DECLARE_FEATURE_PARAM(bool, kFREStringChangesSeamlessness);
BASE_DECLARE_FEATURE_PARAM(bool, kHomeButtonRemovalApplyToAllCountries);
BASE_DECLARE_FEATURE_PARAM(bool, kHomeButtonRemovalEverywhere);
BASE_DECLARE_FEATURE_PARAM(bool, kHomeButtonRemovalKeepOnNtp);
BASE_DECLARE_FEATURE_PARAM(bool, kInlinePdfV2EnableFormFilling);
BASE_DECLARE_FEATURE_PARAM(bool, kLockTopControlsForceAdjustHeightOnStartup);
BASE_DECLARE_FEATURE_PARAM(bool, kMostVisitedTilesReselectLaxPath);
BASE_DECLARE_FEATURE_PARAM(bool, kMostVisitedTilesReselectLaxQuery);
BASE_DECLARE_FEATURE_PARAM(bool, kMostVisitedTilesReselectLaxRef);
BASE_DECLARE_FEATURE_PARAM(bool, kMostVisitedTilesReselectLaxSchemeHost);
BASE_DECLARE_FEATURE_PARAM(bool, kNtpAuroraChangeButtonColor);
BASE_DECLARE_FEATURE_PARAM(bool, kShouldConsiderLanguageInOverviewReadability);
BASE_DECLARE_FEATURE_PARAM(bool, kSwipeToSwitchPaneAnimateSearchBox);
BASE_DECLARE_FEATURE_PARAM(bool, kTabBottomSheetSuppressBottomToolbarWhileOpen);
BASE_DECLARE_FEATURE_PARAM(bool, kTipsSelfServiceAlwaysShowOptInPromo);
BASE_DECLARE_FEATURE_PARAM(bool, kTipsSelfServiceResetFeatureTipShown);
BASE_DECLARE_FEATURE_PARAM(bool, kTouchToSearchCalloutIph);
BASE_DECLARE_FEATURE_PARAM(bool, kWebAppShortEdgesCutoutModeStandalone);
BASE_DECLARE_FEATURE_PARAM(bool, kWebAppShortEdgesCutoutModeTwa);
BASE_DECLARE_FEATURE_PARAM(bool, kXplatSyncedSetupThemesObservationOnly);
BASE_DECLARE_FEATURE_PARAM(
    bool,
    kAndroidAppIntegrationMultiDataSourceSkipDeviceCheck);
BASE_DECLARE_FEATURE_PARAM(
    bool,
    kAndroidAppIntegrationMultiDataSourceSkipSchemaCheck);
BASE_DECLARE_FEATURE_PARAM(
    bool,
    kCCTGoogleBottomBarVariantLayoutsGoogleDseCheckEnabled);
BASE_DECLARE_FEATURE_PARAM(bool,
                           kDisablePartnerHomepageAndroidApplyToAllCountries);
BASE_DECLARE_FEATURE_PARAM(
    bool,
    kHomeButtonRemovalSetDefaultToFalseOnHomepageOnDesktop);
BASE_DECLARE_FEATURE_PARAM(int, kCCTGoogleBottomBarNoVariantHeightDp);
BASE_DECLARE_FEATURE_PARAM(int, kCCTGoogleBottomBarVariantLayoutsVariantLayout);
BASE_DECLARE_FEATURE_PARAM(int, kCCTResetMinimumTimeoutMinutesAllowed);
BASE_DECLARE_FEATURE_PARAM(int, kCCTResetTimeoutMinutesOverride);
BASE_DECLARE_FEATURE_PARAM(int, kClampAutomotiveScalingMaxScalingPercentage);
BASE_DECLARE_FEATURE_PARAM(int, kClankStartupLatencyInjectionAmountMs);
BASE_DECLARE_FEATURE_PARAM(int, kGestureUserEducationPageDelay);
BASE_DECLARE_FEATURE_PARAM(int, kNotificationTrampolineImmediateJobDurationMs);
BASE_DECLARE_FEATURE_PARAM(int, kNotificationTrampolineLongJobDurationMs);
BASE_DECLARE_FEATURE_PARAM(int, kNotificationTrampolineNormalJobDurationMs);
BASE_DECLARE_FEATURE_PARAM(int, kNtpAuroraPaddingStyle);
BASE_DECLARE_FEATURE_PARAM(int, kNtpAuroraV2ActionChips);
BASE_DECLARE_FEATURE_PARAM(int, kNtpAuroraV2LayoutType);
BASE_DECLARE_FEATURE_PARAM(int, kOmahaMinSdkVersionMinSdkVersion);
BASE_DECLARE_FEATURE_PARAM(int, kStartSurfaceReturnTimeTabletSecs);
BASE_DECLARE_FEATURE_PARAM(
    int,
    kCCTGoogleBottomBarVariantLayoutsSingleDeckerHeightDp);
BASE_DECLARE_FEATURE_PARAM(int,
                           kNotificationTrampolineTimeoutPriorNativeInitMs);
BASE_DECLARE_FEATURE_PARAM(int,
                           kReadAloudAudioOverviewsSpeedAdditionPercentage);
BASE_DECLARE_FEATURE_PARAM(
    int,
    kTabWindowManagerReportIndicesMismatchTimeDiffThresholdMs);
BASE_DECLARE_FEATURE_PARAM(std::string, kCCTGoogleBottomBarButtonList);
BASE_DECLARE_FEATURE_PARAM(std::string, kSettingsIaReorganizationArm);
BASE_DECLARE_FEATURE_PARAM(std::string, kTabStorageSqlitePrototypePhase);
BASE_DECLARE_FEATURE_PARAM(std::string, kUsePLinkInHelpHomepageContexts);
BASE_DECLARE_FEATURE_PARAM(
    std::string,
    kCCTMinimizedEnabledByDefaultManufacturerExcludeList);
BASE_DECLARE_FEATURE_PARAM(std::string,
                           kCCTResizableForThirdPartiesAllowlistEntries);
BASE_DECLARE_FEATURE_PARAM(std::string,
                           kCCTResizableForThirdPartiesDefaultPolicy);
BASE_DECLARE_FEATURE_PARAM(std::string,
                           kCCTResizableForThirdPartiesDenylistEntries);
BASE_DECLARE_FEATURE_PARAM(std::string,
                           kReadAloudAudioOverviewsSupportedLanguages);
// go/keep-sorted end

// For FeatureParam, Alphabetical:
inline constexpr base::FeatureParam<bool> kAndroidBottomBarShowDomainOnlyParam(
    &kAndroidBottomBar,
    "show_domain_only",
    false);

inline constexpr base::FeatureParam<int> kAppIntegrationMaxDonationCountParam(
    &kAndroidAppIntegrationMultiDataSource,
    "max_donation_count",
    100);

inline constexpr base::FeatureParam<std::string>
    kAndroidSidePanelDevFeatureScopeParam(&kEnableAndroidSidePanelDevFeature,
                                          "scope",
                                          "window");

inline constexpr base::FeatureParam<int>
    kAndroidSwapPressureSwapFreeThresholdPct(&kAndroidSwapPressureTabDiscard,
                                             "swap_free_threshold_pct",
                                             0);

inline constexpr base::FeatureParam<int>
    kAndroidSwapPressureFileCacheThresholdMb(&kAndroidSwapPressureTabDiscard,
                                             "file_cache_threshold_mb",
                                             0);

inline constexpr base::FeatureParam<int> kAndroidSwapPressureMinTabsToKeep(
    &kAndroidSwapPressureTabDiscard,
    "min_tabs_to_keep",
    0);

inline constexpr base::FeatureParam<int>
    kAppIntegrationCCTVisitDurationLimitSecParam(
        &kAndroidAppIntegrationMultiDataSource,
        "cct_visit_duration_limit_sec",
        3);

inline constexpr base::FeatureParam<int>
    kAuxiliarySearchHistoryDonationDelayInSeconds{
        &kAuxiliarySearchHistoryDonation,
        /*name=*/"auxiliary_search_history_donation_delay",
        /*default_value=*/base::Minutes(5).InSeconds()};

inline constexpr base::FeatureParam<bool> kCCTNavigationalPrefetchHoldback(
    &kCCTNavigationalPrefetch,
    "holdback",
    false);

// The initial fallback delay in seconds for TabContextCaptureRequest before
// triggering page context capture if page load events do not arrive.
inline constexpr base::FeatureParam<int>
    kOnDemandBackgroundTabContextCaptureInitialFallbackDelaySeconds(
        &kOnDemandBackgroundTabContextCaptureOptimization,
        "initial_fallback_delay_seconds",
        /*default_value=*/25);

// The overall flush timeout in seconds for TabContextualizationController to
// flush pending page context callbacks if primary main frame load completion
// does not arrive within this duration, preventing indefinite hangs on pages
// with continuous subframe/ad loading.
inline constexpr base::FeatureParam<int>
    kOnDemandBackgroundTabContextCaptureOverallFlushTimeoutSeconds(
        &kOnDemandBackgroundTabContextCaptureOptimization,
        "overall_flush_timeout_seconds",
        /*default_value=*/5);

// The overall hard timeout in seconds for TabContextCaptureRequest covering
// the entire capture lifecycle (load wait, APC extraction, and screenshot)
// before aborting with UnableToCapture().
inline constexpr base::FeatureParam<int>
    kOnDemandBackgroundTabContextCaptureOverallTimeoutSeconds(
        &kOnDemandBackgroundTabContextCaptureOptimization,
        "overall_timeout_seconds",
        /*default_value=*/35);

// Whether early completion and page context extraction on first visually
// non-empty paint is enabled.
inline constexpr base::FeatureParam<bool>
    kOnDemandBackgroundTabContextCaptureEnableFirstPaint(
        &kOnDemandBackgroundTabContextCaptureOptimization,
        "enable_first_paint",
        /*default_value=*/true);

// Whether TabContextCaptureRequest skips load completion and post-load paint
// delays for the active/foreground tab, triggering capture immediately.
inline constexpr base::FeatureParam<bool>
    kOnDemandBackgroundTabContextCaptureSkipDelayForActiveTab(
        &kOnDemandBackgroundTabContextCaptureOptimization,
        "skip_delay_for_active_tab",
        /*default_value=*/true);

// The overall flush timeout in seconds for TabContextualizationController to
// flush pending page context callbacks for the active/foreground tab,
// preventing long stalls when initial visual paint is delayed.
inline constexpr base::FeatureParam<int>
    kOnDemandBackgroundTabContextCaptureActiveTabFlushTimeoutSeconds(
        &kOnDemandBackgroundTabContextCaptureOptimization,
        "active_tab_flush_timeout_seconds",
        /*default_value=*/1);

// Whether background (non-activated) tabs may extract page context as soon as
// DOMContentLoaded fires, instead of waiting for full onload plus the 5s paint
// grace.
inline constexpr base::FeatureParam<bool>
    kOnDemandBackgroundTabContextCaptureBackgroundTabUseDomContentLoaded(
        &kOnDemandBackgroundTabContextCaptureOptimization,
        "background_tab_use_dom_content_loaded",
        /*default_value=*/true);

inline constexpr base::FeatureParam<int> kProtectRecentlyVisibleTabDuration(
    &kProtectRecentlyVisibleTab,
    "duration_in_seconds",
    /*default_value=*/base::Minutes(10).InSeconds());

inline constexpr base::FeatureParam<bool>
    kTouchToSearchCalloutSnippetAsSubtitle(&kTouchToSearchCallout,
                                           "snippet_as_subtitle",
                                           /*default_value=*/false);

}  // namespace chrome::android

#endif  // CHROME_BROWSER_FLAGS_ANDROID_CHROME_FEATURE_LIST_H_
