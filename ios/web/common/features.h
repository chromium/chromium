// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_COMMON_FEATURES_H_
#define IOS_WEB_COMMON_FEATURES_H_

#include "base/feature_list.h"

namespace web::features {

// Used to crash the browser if unexpected URL change is detected.
// https://crbug.com/841105.
BASE_DECLARE_FEATURE(kCrashOnUnexpectedURLChange);

// Used to prevent native apps from being opened when a universal link is tapped
// and the user is browsing in off the record mode.
BASE_DECLARE_FEATURE(kBlockUniversalLinksInOffTheRecordMode);

// Used to ensure that the render is not suspended.
BASE_DECLARE_FEATURE(kKeepsRenderProcessAlive);

// Used to enable the workaround for a WKWebView WKNavigation leak.
// (crbug.com/1010765).  Clear older pending navigation records when a
// navigation finishes.
BASE_DECLARE_FEATURE(kClearOldNavigationRecordsWorkaround);

// Feature flag enabling persistent downloads.
BASE_DECLARE_FEATURE(kEnablePersistentDownloads);

// When enabled, the `attribution` property of NSMutableURLRequests passed to
// WKWebView is set as NSURLRequestAttributionUser on iOS 15.
BASE_DECLARE_FEATURE(kSetRequestAttribution);

// Feature flag to enable Measurements detection.
BASE_DECLARE_FEATURE(kEnableMeasurements);

// When enabled, CRWWebViewScrollViewProxy's `scrollEnabled` state is not
// restored if the new instance already has the same `scrollEnabled` state as
// the old one.
BASE_DECLARE_FEATURE(kScrollViewProxyScrollEnabledWorkaround);

// Feature flag to prevent navigation without user interaction.
BASE_DECLARE_FEATURE(kPreventNavigationWithoutUserInteraction);

// Feature flag to allow a window to open an external app from another window.
// This flag can be used to kill the cross window limitation in case it breaks a
// legitimate use case.
BASE_DECLARE_FEATURE(kAllowCrossWindowExternalAppNavigation);

// Feature flag to enable Web Inspector support.
BASE_DECLARE_FEATURE(kEnableWebInspector);

// Feature used by finch config to enable smooth scrolling when the default
// viewport adjustment experiment is selected via command line switches.
BASE_DECLARE_FEATURE(kSmoothScrollingDefault);

// When enabled, the SmoothScrollingDefault experiment uses the regular
// UIScrollViewDelegate instead of KVO and broadcasting.
BASE_DECLARE_FEATURE(kSmoothScrollingUseDelegate);

// Returns true if the broadcaster should be used for the smooth scrolling
// experiment.
bool ShouldUseBroadcasterForSmoothScrolling();

// Feature flag to enable a scroll threshold before entering or exiting
// fullscreen.
BASE_DECLARE_FEATURE(kFullscreenScrollThreshold);

// Feature flag that force the use of the synthesized native WKWebView
// session instead of the (maybe inexistent) saved native session. The
// purpose of this flag it to allow to testing this code path.
BASE_DECLARE_FEATURE(kForceSynthesizedRestoreSession);

// Feature flag to enable detecting destroyed NavigationContexts. This is
// intended to be used as a kill switch.
BASE_DECLARE_FEATURE(kDetectDestroyedNavigationContexts);

// Feature flag to disable the raccoon.
BASE_DECLARE_FEATURE(kDisableRaccoon);

// Feature flag adds bugfix numbers to the iOS User-Agent header for Chrome
BASE_DECLARE_FEATURE(kUserAgentBugFixVersion);

// Feature flag to let WebKit handle MarketplaceKit links. This is intended to
// be used as a kill switch.
BASE_DECLARE_FEATURE(kWebKitHandlesMarketplaceKitLinks);

// Feature flag to restore the WKWebView edit menu customization.
BASE_DECLARE_FEATURE(kRestoreWKWebViewEditMenuHandler);

// Enables logging CrWeb Javascript errors.
BASE_DECLARE_FEATURE(kLogCrWebJavaScriptErrors);

// When enabled, JavaScript errors will crash the application.
BASE_DECLARE_FEATURE(kAssertOnJavaScriptErrors);

// A flag parameter to set the number of pixels to use as the threshold.
inline constexpr char kFullscreenScrollThresholdAmount[] =
    "fullscreen_scroll_threshold_amount";

// Returns true if SmoothScrollingDefault is disabled and
// FullscreenScrollThreshold is enabled.
bool IsFullscreenScrollThresholdEnabled();

// When true, an option to enable Web Inspector should be present in Settings.
bool IsWebInspectorSupportEnabled();

// TODO(crbug.com/449156290): Clean up the kill switch for updating SSL status
// on navigation item creation.
// When enabled, trigger an update of the SSL status on navigation item
// lazy creation. This is intended to be used as a kill switch.
BASE_DECLARE_FEATURE(kUpdateSSLStatusOnNavigationItemLazyCreation);

// Feature flag to enable BEContextMenuConfiguration.
// This is used as a kill switch and should not be removed.
BASE_DECLARE_FEATURE(kEnableBEContextMenuConfiguration);

// Feature flag to enable a fix for a crash in
// DownloadTaskImpl::GenerateFileName.
BASE_DECLARE_FEATURE(kIOSDownloadSanitizeFilename);

// TODO(crbug.com/487947859): Clean up the kill switch once confirmed this is
// not causing regressions.
// When enabled, NetErrorFromError searches the entire NSError chain for the
// first translatable error code. This ensures accurate error mapping on iOS
// 26.4+, where specific network failures are often nested within generic
// container errors. When disabled, it only attempts to translate the final
// underlying error in the chain, which was the pre-existing behavior.
BASE_DECLARE_FEATURE(kNetErrorFromErrorChainKillSwitch);

// Feature flag to enable Cobalt on iOS.
BASE_DECLARE_FEATURE(kIOSCobalt);
// Feature flag to enable the developer mode of Cobalt on iOS.
BASE_DECLARE_FEATURE(kIOSCobaltDeveloperMode);

// Returns whether Cobalt is enabled on iOS.
bool IsCobaltEnabled();
// Returns whether the developer mode of Cobalt is enabled on iOS.
bool IsCobaltDeveloperModeEnabled();

// Feature flag to enable the workaround for SecTrust evaluation inconsistency.
// TODO(crbug.com/485184282): Remove this flag once it's confirmed that the
// workaround is working as intended.
BASE_DECLARE_FEATURE(kCertVerificationWorkaroundKillSwitch);

// Feature flag to enable logging the time it takes to convert a WKScriptMessage
// object into a web::ScriptMessage object.
BASE_DECLARE_FEATURE(kIOSScriptMessageConversionDurationLogging);

// Feature flag to enable the isolated world parent-child frame tree handshake.
BASE_DECLARE_FEATURE(kWebFrameTree);

// Enables the new geolocation permission delegate feature.
BASE_DECLARE_FEATURE(kNewGeolocationPermissionDelegate);

// Used to enable a different method of zooming web pages.
BASE_DECLARE_FEATURE(kWebPageAlternativeTextZoom);

// Used to enable a different method of evaluating JavaScript in iframes.
BASE_DECLARE_FEATURE(kWebFrameAlternativeJavaScriptEvaluation);

// When enabled on iOS 27+, disables DOM clobbering of built-in properties in
// `ContentWorld::kIsolatedWorld`.
BASE_DECLARE_FEATURE(kIsolatedWorldDisableLegacyBuiltinOverrides);

// Feature flag for sustained page mode.
BASE_DECLARE_FEATURE(kSustainedPageMode);

// Returns whether sustained page mode is enabled for web views.
bool IsSustainedPageModeEnabled();

// Enable to avoid unnecessary `WKBackForwardList` scans when reading
// navigation items.
// TODO(crbug.com/592225692): Remove this flag once the experiment is complete.
BASE_DECLARE_FEATURE(kOptimizeWKBackForwardListAccess);

// Defers SSL status updates when WKWebView security features change until the
// next run loop iteration.
BASE_DECLARE_FEATURE(kDeferSSLStatusUpdateOnSecurityFeaturesChange);

// Kill switch for reloading error pages via `[WKWebView reload]` and tracking
// `loadHTMLString:baseURL:` error pages committed over existing history items.
// TODO(crbug.com/596043641): Remove this kill switch after one milestone on
// stable.
BASE_DECLARE_FEATURE(kUseWebViewReloadForErrorPages);

}  // namespace web::features

#endif  // IOS_WEB_COMMON_FEATURES_H_
