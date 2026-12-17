// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/common/features.h"

#include "base/feature.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "third_party/blink/public/common/features.h"

namespace features {

// Please keep features in alphabetical order.

#if BUILDFLAG(IS_ANDROID)
// When enabled, fires CONTENT_CHANGE_TYPE_CONTENT_INVALID events to Android
// when aria-invalid is true.
// TODO(crbug.com/500812737): Remove killswitch after stability period.
BASE_FEATURE(kAccessibilityAriaInvalidAndErrorMessage,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

// When enabled, Android events will include more metadata about the incoming
// events.
BASE_FEATURE(kAccessibilityExpandEventMetadata,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the full accessibility tree will be exposed for non-atomic
// text fields, such as contenteditables.
BASE_FEATURE(kAccessibilityExposeNonAtomicTextFieldChildren,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables forwarding WebKeyboardEvent of type kKeyDown from confirmed physical
// keyboards to KeyPressEventCallback listeners in RenderWidgetHostImpl on
// Android.
// Owner: lkuba@google.com, piotrkotynia@google.com
// Removal: Check after 2026-11-01
BASE_FEATURE(kAllowKeyDownInKeyPressListeners,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, AncestorThrottle evaluates redirect responses using the source
// URL of the redirect rather than the target URL.
BASE_FEATURE(kAncestorThrottleEvaluateRedirectSource,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables desktop-style scrollbars.
BASE_FEATURE(kAndroidDesktopStyleScrollbars, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// Restarts input before showing the keyboard when a previous restartInput()
// was skipped while the keyboard was hidden. Kill switch for b/500230096.
BASE_FEATURE(kAndroidRestartInputAfterHiddenStateUpdate,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Captures microphone audio in-process via AudioRecord and pipes it to
// Android's SpeechRecognizer via EXTRA_AUDIO_SOURCE so foreground Chrome
// retains microphone priority when other processes record concurrently.
BASE_FEATURE(kAndroidSpeechRecognitionInProcessAudio,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN)
// Flag guard for Windows Arabic Indic digit input solution.
// crbug.com/440381284
BASE_FEATURE(kArabicIndicDigitInput, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN)

// If enabled, runs beforeunload handlers asynchronously when the user
// hasn't interacted with the frame. (See: https://crbug.com/475716933)
BASE_FEATURE(kAsyncBeforeUnload, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kAsyncBeforeUnloadTimeout,
                   &kAsyncBeforeUnload,
                   "AsyncBeforeUnloadTimeout",
                   base::Milliseconds(500));

// Establishes the GPU channel asynchronously when creating the
// RasterContextProvider (or software SharedImageInterface) for video frame
// compositing instead of blocking the renderer main thread synchronously.
BASE_FEATURE(kAsyncVideoFrameCompositorContextProvider,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Uses drag session IDs to prevent stale Aura drag callbacks and cleanup from
// modifying a newer drag.
BASE_FEATURE(kAuraDragDropSessionId,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Synchronously continuing with navigation can lead to trying to start another
// navigation synchronously while the first navigation is still being processed
// on the stack. This results in re-entrancy which is unsafe and triggers a
// CHECK.
//
// Embedders like Android WebView currently opt out of synchronous continuation
// via ContentBrowserClient::SupportsAvoidUnnecessaryBeforeUnloadCheckSync() as
// a precaution against potential re-entrancy. kDumpWithoutCrashing mode can
// still be enabled to verify whether re-entrancy actually occurs in the field
// (see b/512745436).
//
// The eventual goal of this feature flag is to make it possible to continue
// navigation synchronously for some platforms
// (See: https://crbug.com/396998476).
//
// There are several modes that are described in the
// AvoidUnnecessaryBeforeUnloadCheckSyncMode enum in the header file.
//
// The eventual state is to utilize kWithoutSendBeforeUnload mode, as it offers
// the highest performance. However, kWithoutSendBeforeUnload mode causes a
// metrics skew due to the current inaccurate measurement timing of navigation
// start (refer to crbug.com/385170155). Therefore, kWithSendBeforeUnload mode
// is the current default. We would like to update to use
// kWithoutSendBeforeUnload mode once crbug.com/385170155 is resolved.
BASE_FEATURE(kAvoidUnnecessaryBeforeUnloadCheckSync,
             base::FEATURE_ENABLED_BY_DEFAULT);

constexpr base::FeatureParam<AvoidUnnecessaryBeforeUnloadCheckSyncMode>::Option
    kAvoidUnnecessaryBeforeUnloadCheckSyncModeOption[] = {
        {AvoidUnnecessaryBeforeUnloadCheckSyncMode::kDumpWithoutCrashing,
         "DumpWithoutCrashing"},
        {AvoidUnnecessaryBeforeUnloadCheckSyncMode::kWithSendBeforeUnload,
         "WithSendBeforeUnload"},
        {AvoidUnnecessaryBeforeUnloadCheckSyncMode::kWithoutSendBeforeUnload,
         "WithoutSendBeforeUnload"},
};

BASE_FEATURE_ENUM_PARAM(
    AvoidUnnecessaryBeforeUnloadCheckSyncMode,
    kAvoidUnnecessaryBeforeUnloadCheckSyncMode,
    &kAvoidUnnecessaryBeforeUnloadCheckSync,
    AvoidUnnecessaryBeforeUnloadCheckSyncMode::kWithSendBeforeUnload,
    &kAvoidUnnecessaryBeforeUnloadCheckSyncModeOption);

// Enables controlling the time to live for pages in the BackForwardCache.
// The time to live is defined by the param 'time_to_live_seconds'; if this
// param is not specified then this feature is ignored and the default is used.
BASE_FEATURE(kBackForwardCacheTimeToLiveControl,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the browser will schedule before unload tasks that continue
// navigation network responses in a kHigh priority queue.
BASE_FEATURE(kBeforeUnloadBrowserResponseQueue,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// Whether to hide paste popup on GestureScrollBegin or GestureScrollUpdate.
BASE_FEATURE(kHidePastePopupOnGSB, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_MAC)
// If true, whenever the cache lookup falls back to the selection, allow the
// fallback even if the requested range is outside the selection. If the
// selection is invalid, returns an empty result.
BASE_FEATURE(kCachedFirstRectAllowRangeOutsideSelection,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCancelCompositionWhenWindowLosesFocus,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_MAC)

// When enabled, forces opaque CacheStorage responses to be treated as
// credentialed for the Cross-Origin-Resource-Policy (CORP) check.
// TODO(crbug.com/568759904): Update the Fetch and Service Worker specs and
// corresponding WPTs.
BASE_FEATURE(kCacheStorageOpaqueResponseCredentialedForCorp,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, CDP method Page.captureScreenshot will increment
// the LocalSurfaceId instead of waiting for ForceRedraw to complete.
// This should avoid a possible stall due to frames not being presented.
BASE_FEATURE(kCDPScreenshotNewSurface, base::FEATURE_DISABLED_BY_DEFAULT);

// Killswitch for limiting the size of renderer-supplied drag images and keeping
// the pointer within them. See https://crbug.com/582885948.
BASE_FEATURE(kClampDragImage, base::FEATURE_ENABLED_BY_DEFAULT);

// Killswitch for clamping the size of renderer-supplied popup bounds to a
// fixed maximum. See https://crbug.com/544041106.
BASE_FEATURE(kClampPopupBounds, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// Enables Clank startup optimizations in content/.
BASE_FEATURE(kClankStartupOptimizations, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

// Kill switch for clearing cached client certificate decisions when cookies
// are cleared.
BASE_FEATURE(kClearClientCertCacheWithCookies,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Killswitch for treating a visually non-empty CompositorFrame in an initial
// empty document as an access to that document, which stops the omnibox from
// showing a renderer-initiated pending URL. See https://crbug.com/40055319.
BASE_FEATURE(kClearPendingUrlOnNonEmptyCompositorFrame,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for crbug.com/581007260. When the frame that clipboard data was
// copied from is gone, e.g. because its tab was closed,
// `GetSourceClipboardEndpoint()` still attributes the data to the
// `BrowserContext` of that frame while that `BrowserContext` is alive, by
// returning `ClipboardEndpoint::ForUnloadedTab()`. If disabled, such data is
// treated as coming from outside Chrome.
BASE_FEATURE(kClipboardSourceForClosedTab, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, code cache does not use a browsing_data filter for deletions.
BASE_FEATURE(kCodeCacheDeletionWithoutFilter, base::FEATURE_ENABLED_BY_DEFAULT);

// Umbrella feature for startup optimizations in //content. Individual
// optimizations are controlled via default-true boolean parameters on this
// feature.
BASE_FEATURE(kContentStartupOptimizations, base::FEATURE_DISABLED_BY_DEFAULT);

// Omits `Cache-Control: no-cache` on unmodified static bundled `.pak` WebUI
// resources in `LocalResourceURLLoaderFactory` so Blink's `MemoryCache` can
// reuse them (including decoded scripts and attached cached bytecode) across
// documents in the same renderer, for WebUI sources opted in via
// `WebUIDataSource::EnableStaticResourceCaching()`.
BASE_FEATURE_PARAM(bool,
                   kWebUICacheStaticResources,
                   &kContentStartupOptimizations,
                   true);

// Turn on a bug fix for crbug.com/456537756, ensuring that the callback passed
// to RenderWidgetHostView::CopyFromSurface() is always called.
BASE_FEATURE(kCopyFromSurfaceAlwaysCallCallback,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables support for the `Critical-CH` response header.
// https://github.com/WICG/client-hints-infrastructure/blob/master/reliability.md#critical-ch
BASE_FEATURE(kCriticalClientHint, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(USE_ZYGOTE)
// When enabled, the browser does not wait for the sandboxed zygote to finish
// booting (and report its sandbox status) during early startup; the handshake
// completes when the zygote is first needed instead. When disabled it is
// completed on the main thread right after the FeatureList is available,
// before BrowserMain.
BASE_FEATURE(kDeferZygoteHandshake, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// This feature controls whether Dev Tools supports debugging Device Bound
// Sessions.
BASE_FEATURE(kDeviceBoundSessionsDevTools, base::FEATURE_ENABLED_BY_DEFAULT);

// This feature enables the fix for double releases of
// WorkerOrWorkletDevToolsAgentHost to prevent UAF.
BASE_FEATURE(kWorkerOrWorkletAgentDoubleReleaseFix,
             base::FEATURE_ENABLED_BY_DEFAULT);

// This feature gates the entry to ServiceWorkerDevToolsAgentHost to ensure
// it is only accessible when DevTools is actually attached.
BASE_FEATURE(kServiceWorkerDevToolsWorkerReadyCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

// This feature gates the entry to SharedWorkerDevToolsAgentHost to ensure
// it is only accessible when DevTools is actually attached.
BASE_FEATURE(kSharedWorkerDevToolsWorkerReadyCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// Disables the auto_resize_output_surface feature in the Viz process.
// This prevents visual artifacts (blue gutters) during window resizing on
// large form factor devices.
BASE_FEATURE(kDisableAutoResizeOutputSurface, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Enable DocumentIsolationPolicy even if the platform does not support full
// SiteIsolation.
BASE_FEATURE(kDocumentIsolationPolicyWithoutSiteIsolation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enable document policy negotiation mechanism.
BASE_FEATURE(kDocumentPolicyNegotiation, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the renderer is killed if a renderer process provides
// an Origin header on a navigation request.
BASE_FEATURE(kKillOnUnexpectedOriginHeader, base::FEATURE_ENABLED_BY_DEFAULT);

// Requires documents embedded via <iframe>, etc, to explicitly opt-into the
// embedding: https://github.com/mikewest/embedding-requires-opt-in.
BASE_FEATURE(kEmbeddingRequiresOptIn, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables error reporting for JS errors inside DevTools frontend host
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kEnableDevToolsJsErrorReporting,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

// When enabled, the browser process will terminate a renderer process if it
// attempts to bind gamepad Mojo interfaces (GamepadMonitor or
// GamepadHapticsManager) when the "gamepad" Permissions Policy is blocked.
BASE_FEATURE(kEnforceGamepadPermissionsPolicy,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, enforces that same-document navigations must not change
// the committed origin, insecure request policy, or insecure navigations set.
// Any mismatch will result in a renderer kill via bad_message handling.
//
// This defends against renderer misbehavior and session history corruption,
// and helps catch violations of same-document invariants.
//
// This feature acts as a kill switch for https://crbug.com/40580002.
//
// Note: This feature remains disabled if
// blink::features::kTreatMhtmlInitialDocumentLoadsAsCrossDocument is disabled.
//
// TODO(crbug.com/40580002): Insecure request policy and insecure navigations
// set mismatches currently use DumpWithoutCrashing to collect additional
// diagnostics. Restore renderer termination after validating the fixes.
BASE_FEATURE(kEnforceSameDocumentOriginInvariants,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enforces same-origin validation for dedicated and shared worker main script
// loads and redirects. This acts as a kill switch for
// https://crbug.com/585384388.
// TODO(crbug.com/585384388): Remove this kill switch once the checks have
// shipped safely.
BASE_FEATURE(kEnforceWorkerScriptSameOriginCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, primary main-frame navigations pause the browser UI thread's
// PartitionAlloc SchedulerLoopQuarantine for the lifetime of the
// NavigationHandle. Enabled by default to preserve existing behavior; gated for
// Finch removal evaluation (https://crbug.com/584611989).
BASE_FEATURE(kExcludeNavigationsFromSchedulerLoopQuarantine,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Content counterpart of ExperimentalContentSecurityPolicyFeatures in
// third_party/blink/renderer/platform/runtime_enabled_features.json5. Enables
// experimental Content Security Policy features ('navigate-to').
BASE_FEATURE(kExperimentalContentSecurityPolicyFeatures,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether FedCM preserves ports in well-known URLs during testing.
// When enabled, well-known URLs retain the original port from the provider URL
// instead of stripping it via eTLD+1 extraction. This is primarily used in
// test environments where IdPs run on non-standard ports (e.g., localhost:8080)
// and the well-known endpoint needs to be fetched from the same port.
// Production FedCM strips ports for security reasons to ensure well-known
// files are served from the canonical domain.
BASE_FEATURE(kFedCmPreservePortsForTesting, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables installed web app matching for getInstalledRelatedApps API.
BASE_FEATURE(kFilterInstalledAppsWebAppMatching,
             base::FEATURE_ENABLED_BY_DEFAULT);
#if BUILDFLAG(IS_WIN)
// Enables installed windows app matching for getInstalledRelatedApps API.
// Note: This is enabled by default as a kill switch, since the functionality
// was already implemented but without a related feature flag.
BASE_FEATURE(kFilterInstalledAppsWinMatching, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_ANDROID)
// This is a kill switch for focusing the RenderWidgetHostViewAndroid on
// MouseDown if not focused already, please see crbug.com/515000108. The root
// view, RWHVA, is always focused for main tabs in Chrome, however this might
// not be true for WebContents hosted outside of tabs (such as WebView or
// ThinWebView). Unlike ActionDown focus, this is not disabled on WebView.
BASE_FEATURE(kFocusRenderWidgetHostViewAndroidOnMouseDown,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Caches resolved SkTypeface instances in FontDataManager by browser typeface
// ID so repeated lookups resolving to the same font reuse the same SkTypeface.
BASE_FEATURE(kFontDataManagerCacheResolvedTypefaces,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN)
// Enables speculative font family prewarming through FontDataManager.
BASE_FEATURE(kFontDataManagerPrewarming, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_ANDROID)
// Controls whether renderers on Android use `FontDataManager` to fetch fonts
// from the browser's `FontDataService`. See crbug.com/593527816.
BASE_FEATURE(kFontDataServiceAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// When enabled, route CSS local() font lookups through FontDataService.
BASE_FEATURE(kFontDataServiceForCSSLocalFonts,
             base::FEATURE_DISABLED_BY_DEFAULT);

bool IsFontDataServiceEnabled() {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  return true;
#elif BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(features::kFontDataServiceAndroid);
#else
  return false;
#endif
}

// Whether to use the Frame Routing Cache to avoid synchronous IPCs from the
// renderer side for iframe creation.
BASE_FEATURE(kFrameRoutingCache, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<int> kFrameRoutingCacheResponseSize{
    &kFrameRoutingCache, "responseSize", 4};

// Kill switch for giving in-memory storage partitions no GPU shader disk
// caches. When disabled, the ones that aren't off-the-record use the caches of
// the on-disk partition with the same domain and name again.
// TODO(b/567004953): Remove once this has been on stable for a few milestones.
BASE_FEATURE(kGpuShaderDiskCacheOnlyForOnDiskPartitions,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Group network isolation key(NIK) by storage interest group joining origin to
// improve privacy and performance -- IGs of the same joining origin can reuse
// sockets, so we don't need to renegotiate those connections.
BASE_FEATURE(kGroupNIKByJoiningOrigin, base::FEATURE_DISABLED_BY_DEFAULT);

// A feature to experiment with removing the soft process limit. See
// https://crbug.com/369342694.
BASE_FEATURE(kRemoveRendererProcessLimit, base::FEATURE_ENABLED_BY_DEFAULT);

// Killswitch for prefetch devtools UA override (crbug.com/422193319).
BASE_FEATURE(kPrefetchDevtoolsUserAgentOverride,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When true, duplicate navigations are ignored only if they are initiated
// with a user gesture.
BASE_FEATURE(kIgnoreDuplicateNavsOnlyWithUserGesture,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the ability to use the updateIfOlderThanMs field in the trusted
// bidding response to trigger a post-auction update if the group has been
// updated more recently than updateIfOlderThanMs milliseconds, bypassing the
// typical 24 hour wait.
BASE_FEATURE(kInterestGroupUpdateIfOlderThan, base::FEATURE_ENABLED_BY_DEFAULT);

// Enable IOSurface based screen capturer.
#if BUILDFLAG(IS_MAC)
BASE_FEATURE(kIOSurfaceCapturer, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Isolates worker WebGL and worker shared GPU contexts onto kGpuStreamIdWorker
// at kGpuStreamPriorityWorker so heavy worker WebGL or MediaPipe workloads do
// not cause head-of-line blocking on the default renderer compositor stream.
BASE_FEATURE(kIsolateWebGLAndWorkerGpuStreams,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, holds back (disables) the early-return optimization in
// SiteInstanceImpl::IsSuitableForUrlInfo.
BASE_FEATURE(kIsSuitableForUrlInfoEarlyReturnHoldback,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, child process will not terminate itself when IPC is reset.
BASE_FEATURE(kKeepChildProcessAfterIPCReset, base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch. When enabled, an Aura view keeps its LocalSurfaceId across its
// first navigation while it has shown no content, so that a surface the
// browser already embeds is the one the renderer draws into.
BASE_FEATURE(kKeepLocalSurfaceIdOnFirstNavigation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When navigating away from a previously committed unassigned NavigationEntry
// (e.g., chrome-native://newtab/ on Android), only replace its SiteInstance if
// the new navigation stayed in that same SiteInstance, keeping it in its
// original BrowsingInstance if the navigation swapped SiteInstances.
// TODO(crbug.com/493236843): Remove this killswitch once the change has made it
// through a stable channel revision.
BASE_FEATURE(kKeepUnassignedSiteInstanceInOriginalBrowsingInstance,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the renderer process will be killed if it provides
// invalid (non-allowlisted) headers in a navigation request.
BASE_FEATURE(kKillOnInvalidNavigationHeaders, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables Local Network Access checks for all types of web workers.
//
// The exact checks run are the same as for other document subresources, and
// depends on the state of the main Local Network Access feature flags
//`kLocalNetworkAccessChecks`.
BASE_FEATURE(kLocalNetworkAccessForWorkers, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables Local Network Access checks in warning mode for all types of web
// workers.
//
// Does nothing if `kLocalNetworkAccessForWorkers` is disabled.
//
// If both this and `kLocalNetworkAccessChecksForWorkers` are enabled, then LNA
// requests for workers do not require a permission, but simply display a
// warning in DevTools.
BASE_FEATURE(kLocalNetworkAccessForWorkersWarningOnly,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables Local Network Access checks for navigational preloading, e.g.
// Speculation Rules prefetch.
//
// Depends on `kLocalNetworkAccessChecks`. These requests are blocked without a
// permission prompt and there is no `WarningOnly` variant: preloading never
// needs local network access to work, because the navigation fetches the
// document itself if the preload is blocked. No-state prefetch is handled the
// same way.
BASE_FEATURE(kLocalNetworkAccessForNavigationalPreloading,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables Local Network Access checks for main frame navigations.
//
// The exact checks run are the same as for other document subresources, and
// depends on the state of the main Local Network Access feature flags
//`kLocalNetworkAccessChecks`.
BASE_FEATURE(kLocalNetworkAccessForNavigations,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables Local Network Access checks in warning mode for main frame
// navigations.
//
// Does nothing if `kLocalNetworkAccessForNavigations` is disabled.
//
// If both this and `kLocalNetworkAccessChecksForNavigations` are enabled, then
// main frame navigations that qualify as LNA requests do not require a
// permission, but simply display a warning in DevTools.
BASE_FEATURE(kLocalNetworkAccessForNavigationsWarningOnly,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables Local Network Access checks for subframe navigations.
//
// The exact checks run are the same as for other document subresources, and
// depends on the state of the main Local Network Access feature flags
//`kLocalNetworkAccessChecks`.
BASE_FEATURE(kLocalNetworkAccessForSubframeNavigations,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables Local Network Access checks in warning mode for subframe navigations.
//
// Does nothing if `kLocalNetworkAccessForSubframeNavigations` is disabled.
//
// If both this and `kLocalNetworkAccessChecksForSubframeNavigations` are
// enabled, then subframe navigations that qualify as LNA requests do not
// require a permission, but simply display a warning in DevTools.
BASE_FEATURE(kLocalNetworkAccessForSubframeNavigationsWarningOnly,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables Local Network Access checks for subframe navigations.
//
// The same checks are run as for other document subresources, and depends on
// the state of the main Local Network Access feature flags
//`kLocalNetworkAccessChecks`, however when enabled these navigations are
// blocked without triggering a permission prompt.
//
// See crbug.com/409303581 for more discussion of Fenced Frames and LNA.
BASE_FEATURE(kLocalNetworkAccessForFencedFrameNavigations,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables Local Network Access checks in warning mode for fenced frame
// navigations.
//
// Does nothing if `kLocalNetworkAccessForFencedFrameNavigations`
// is disabled.
//
// If both this and `kLocalNetworkAccessChecksForFencedFrameNavigations` are
// enabled, then fenced frame navigations that qualify as LNA requests are not
// blocked, but simply display a warning in DevTools.
BASE_FEATURE(kLocalNetworkAccessForFencedFrameNavigationsWarningOnly,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Schedules worker GPU streams (kGpuStreamIdWorker) at
// gpu::SchedulingPriority::kLow instead of kGpuStreamPriorityWorker (kNormal).
BASE_FEATURE(kLowPriorityGpuWorkerStream, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, allows the ReusePrerenderingProcessForMainFrames feature
// and the ProcessPerSiteUpToMainFrameThreshold feature to reuse processes
// even when DevTools was ever attached.
// This allows developers to test the process sharing mode,
// since DevTools normally disables it for the field trial participants.
BASE_FEATURE(kMainFrameProcessReuseAllowDevToolsAttached,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, allows the ReusePrerenderingProcessForMainFrames feature
// and the ProcessPerSiteUpToMainFrameThreshold feature to reuse processes
// even for IP and localhost pages.
// These pages are common targets for devtools.
BASE_FEATURE(kMainFrameProcessReuseAllowIPAndLocalhost,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If this feature is enabled, media-device enumerations use a cache that is
// invalidated upon notifications sent by base::SystemMonitor. If disabled, the
// cache is considered invalid on every enumeration request.
BASE_FEATURE(kMediaDevicesSystemMonitorCache,
             "MediaDevicesSystemMonitorCaching",
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Allow cross-context transfer of MediaStreamTracks.
BASE_FEATURE(kMediaStreamTrackTransfer, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the browser reports a bad message if a frame requests
// MidiSessionProvider while the "midi" Permissions Policy is disabled.
BASE_FEATURE(kMidiPermissionsPolicyBadMessage,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled Mojo uses a dedicated background thread to listen for incoming
// IPCs. Otherwise it's configured to use Content's IO thread for that purpose.
BASE_FEATURE(kMojoDedicatedThread, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, performs a dry run of the Navigation Fast Fetch feature.
// It determines eligibility of navigations and records metrics to measure
// the potential benefit of fetching document resources early, without
// actually performing the fetching.
BASE_FEATURE(kNavigationFastFetchDryRun, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, NavigationThrottleRunner2 is used instead of the original
// NavigationThrottleRunner. See https://crbug.com/422003056.
BASE_FEATURE(kNavigationThrottleRunner2, base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// Binds the default Android TextToSpeech service off the browser UI thread.
BASE_FEATURE(kOffThreadAndroidTtsBinding, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

// When enabled, precomputes SiteInfo once in BrowsingInstance entry-points
// and passes it down to avoid redundant calculations.
BASE_FEATURE(kPrecomputeSiteInfo, base::FEATURE_DISABLED_BY_DEFAULT);

// This feature enables Permissions Policy verification in the Browser process
// in content/. Additionally only for //chrome Permissions Policy verification
// is enabled in components/permissions/permission_context_base.cc
#if !BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kPermissionsPolicyVerificationInContent,
             "kPermissionsPolicyVerificationInContent",
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_ANDROID)

// When enabled, OnMouseEvent uses the event's actual pointer type for
// last_pointer_type_ instead of unconditionally reporting kMouse, and skips
// updating last_pointer_type_ for synthesized mouse events so that a preceding
// pen/touch pointer type is not clobbered.
BASE_FEATURE(kMouseEventPreservePointerType, base::FEATURE_ENABLED_BY_DEFAULT);

// Captures the cursor's screen position before emulated Aura pointer lock and
// restores it on unlock, even if the cursor was outside the view or the window
// moved while locked. See https://crbug.com/525729332.
// TODO(crbug.com/525729332): ChromeOS could have issues restoring the pointer
// to the same location it was in if the cursor was in a second display with
// different DPI. Validate that the current solution works for ChromeOS, and add
// a fix if it doesn't before enabling by default.
BASE_FEATURE(kPointerLockRestoreScreenPosition,
#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

// When enabled, the browser only shows a popup widget (e.g. a <select> popup)
// if the frame that created it is the focused frame, and closes popup widgets
// when focus moves to a different frame. See https://crbug.com/573982579.
// TODO(crbug.com/573982579): Remove this killswitch after it has been on
// stable for a few milestones.
BASE_FEATURE(kPopupWidgetRequiresFocusedCreator,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, NavigationControllerImpl::SetActive() posts the load of a tab
// that needs a reload (e.g., a discarded or crashed tab becoming visible)
// instead of starting it synchronously. See https://crbug.com/592511776.
BASE_FEATURE(kPostLoadIfNecessaryOnSetActive, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, responses with an operative Cookie-Indices will not be used
// if the relevant cookie values have changed.
BASE_FEATURE(kPrefetchCookieIndices, base::FEATURE_DISABLED_BY_DEFAULT);

// Preloading holdback feature disables preloading (e.g., preconnect, prefetch,
// and prerender) on all predictors. This is useful in comparing the impact of
// blink::features::kPrerender2 experiment with and without them.

// Enables extension interception for preload activation report beacons.
BASE_FEATURE(kPreloadActivationReportWithExtensionInterception,
             base::FEATURE_DISABLED_BY_DEFAULT);

// This Feature allows configuring preloading features via a parameter string.
// See content/browser/preloading/preloading_config.cc to see how to use this
// feature.
BASE_FEATURE(kPreloadingConfig, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPrioritizeCompositorTaskRunnerOnStartup,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPrioritizeResizeTaskRunnerOnStartup,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Binds the navigation `WebUIURLLoaderFactory` receiver onto the navigation
// network response task runner so WebUI navigation requests are dispatched
// ahead of default UI thread tasks.
BASE_FEATURE(kPrioritizeWebUINavigationURLLoader,
             base::FEATURE_DISABLED_BY_DEFAULT);

// A misunderstanding when fixing crbug.com/40076091 meant that non-speculative
// RFHs were being created with a provisional RenderFrame in the renderer. This
// is nominally harmless, but can crash prerenders if devtool's network
// overrides feature is enabled. Guarded by a feature since fixing this new bug
// might reintroduce the previous crashes.
BASE_FEATURE(kPrerenderMoreCorrectSpeculativeRFHCreation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// This feature makes it so that having pending views increase the priority of a
// RenderProcessHost even when there is a priority override.
BASE_FEATURE(kPriorityOverridePendingViews, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables exposure of the core milestone 1 (M1) APIs in the renderer without an
// origin trial token: Attribution Reporting, FLEDGE, Topics.
BASE_FEATURE(kPrivacySandboxAdsAPIsM1Override,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// When disabled("legacy behavior") it resets ongoing gestures when window loses
// focus. In split screen scenario this means we can't continue scroll on a
// chrome window, when we start interacting with another window.
BASE_FEATURE(kContinueGestureOnLosingFocus, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// When enabled, try to reuse an unlocked renderer process when COOP swap is
// happening on prerender initial navigation. Please see crbug.com/41492112 for
// more details.
BASE_FEATURE(kProcessReuseOnPrerenderCOOPSwap,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

// Causes the browser to progressively disable accessibility for WebContents
// some time after they become hidden.
BASE_FEATURE(kProgressiveAccessibilityPhase2,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Minimizes Mojo URLLoaderFactory cloning overhead during navigation and worker
// startup.
BASE_FEATURE(kReduceMojoURLLoaderFactoryCloning,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether lazy URLLoaderFactory cloning is used for service worker
// fallback factory.
BASE_FEATURE_PARAM(bool,
                   kUseLazyURLLoaderFactoryForServiceWorkerFallback,
                   &kReduceMojoURLLoaderFactoryCloning,
                   false);

// Controls whether navigation commit reuses the UI-thread
// `URLLoaderFactoryBundle` directly for subresource proxying instead of
// performing a second `CloneFactoryBundle()`. The param name is preserved for
// field trial compatibility.
BASE_FEATURE_PARAM(bool,
                   kUseLazyURLLoaderFactoryForSubresourceProxying,
                   &kReduceMojoURLLoaderFactoryCloning,
                   false);

// Causes hidden tabs with crashed subframes to be marked for reload, meaning
// that if a user later switches to that tab, the current page will be
// reloaded.  This will hide crashed subframes from the user at the cost of
// extra reloads.
BASE_FEATURE(kReloadHiddenTabsWithCrashedSubframes,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kRendererCancellationThrottleImprovements,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, the browser will try to swap to a new SiteInstance if there is
// an existing warm (pending, committed, or delayed shutdown) renderer process
// locked to the destination site and when the current process is an empty
// one (like the NTP) and would normally be reused for same-site navigations
// under partial site isolation.
BASE_FEATURE(kPreferWarmRendererProcess, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, try to reuse any same-site process that is hosting
// only prerendered frames for main-frame navigations.
BASE_FEATURE(kReusePrerenderingProcessForMainFrames,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, with sharded site isolation at the renderer process limit,
// navigations from an unused process reuse a process that is already used for
// the destination's shard instead of turning the unused process into another
// process of that shard. Kill switch for b/597054870.
// TODO(crbug.com/589639909): Remove this and the global-limit path in
// RenderProcessHostImpl::GetExistingProcessHostForShardAtLimit() once the
// per-shard process limit (WebViewRendererProcessLimitPerShard) has launched.
BASE_FEATURE(kReuseShardProcessAtLimit, base::FEATURE_ENABLED_BY_DEFAULT);

// Allows a reload to replace the initial navigation entry if it is
// the first navigation to commit. This fixes the case where a browser-initiated
// reload occurs before the first navigation has committed, resulting in
// discarding the pending entry and remaining on the about:blank page. See
// https://crbug.com/324117294.
BASE_FEATURE(kReplaceInitialEntryForReload, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// If enabled, then orientation lock won't claim to work on anything but phone
// form factors.  Tablets already do unpredictable things, such as letterboxing
// vs rotating and/or (successfully) ignoring the request entirely.  Setting
// this flag turns off those use-cases which nobody should be relying on right
// now anyway; they don't work.
BASE_FEATURE(kRestrictOrientationLockToPhones,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// Fix for scrolling to focused editable input fields after tapping to show the
// on-screen keyboard (crbug.com/462636368).
#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kSandboxedProcessServiceLimitOnAndroid,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kScrollAfterOSKViewportShrinkFix,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Keeps re-scrolling the focused editable node into view when the on-screen
// keyboard shrinks the viewport again after the initial show (e.g. Gboard
// Translate bar, re-docking a floating keyboard). Kill switch for
// crbug.com/565609019.
BASE_FEATURE(kScrollFocusedNodeOnOSKViewportReshrink,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Controls whether the final URL of a failed subframe navigation is sanitized
// when committing an error page in the initiator's process.
// See https://crbug.com/517156678.
BASE_FEATURE(kSanitizeFailedSubframeNavigationUrls,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether the `original_url` contains the full URL or just the
// sanitized origin when sent to the renderer on commit.
// See https://crbug.com/495463654.
BASE_FEATURE(kSanitizeOriginalUrlDuringNavigation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for allowlist-based sanitization of redirect commit parameters
// before sending them to the renderer.
BASE_FEATURE(kSanitizeRedirectParamsDuringNavigation,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kServiceWorkerAvoidMainThreadForInitialization,
             base::FEATURE_ENABLED_BY_DEFAULT);

// The set of ServiceWorker to bypass while making navigation request.
// They are represented by a comma separated list of HEX encoded SHA256 hash of
// the ServiceWorker's scripts.
// e.g.
// 9685C8DE399237BDA6FF3AD0F281E9D522D46BB0ECFACE05E98D2B9AAE51D1EF,
// 20F0D78B280E40C0A17ABB568ACF4BDAFFB9649ADA75B0675F962B3F4FC78EA4
BASE_FEATURE(kServiceWorkerBypassFetchHandlerHashStrings,
             base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<std::string>
    kServiceWorkerBypassFetchHandlerBypassedHashStrings{
        &kServiceWorkerBypassFetchHandlerHashStrings,
        "script_checksum_to_bypass", ""};

// Killswitch for crbug.com/563194341
BASE_FEATURE(kServiceWorkerDropHandleForCSPSandboxedWorker,
             base::FEATURE_ENABLED_BY_DEFAULT);

// (crbug.com/41411856): When enabled, the srcdoc iframes are controlled by the
// same service worker that controls their parent.
BASE_FEATURE(kServiceWorkerSrcdocSupport, base::FEATURE_ENABLED_BY_DEFAULT);

// Enforce CORP check for Service Worker Static Router's cache source.
BASE_FEATURE(kServiceWorkerStaticRouterCORPCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

// crbug.com/495999481: When this is enabled, the navigation request should be
// blocked when it receives an opaque response from the service worker static
// router.
BASE_FEATURE(kServiceWorkerStaticRouterOpaqueCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

// (crbug.com/507149743): When enabled, the browser process and the renderer
// process repopulate parsed_headers if it is missing for the response from the
// static router.
BASE_FEATURE(kServiceWorkerStaticRouterParsedHeaders,
             base::FEATURE_ENABLED_BY_DEFAULT);

// (crbug.com/497302265): When enabled, the main script response fetching is
// consolidated into ServiceWorkerVersion.
BASE_FEATURE(kServiceWorkerStaticRouterConsolidateMainScriptResponse,
             base::FEATURE_ENABLED_BY_DEFAULT);

// (crbug.com/1371756): When enabled, the static routing API starts
// ServiceWorker when the routing result of a main resource request was network
// fallback.
BASE_FEATURE(kServiceWorkerStaticRouterStartServiceWorker,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, the browser sends `ServiceWorkerVersion.typedRouterRules`
// instead of `routerRules` in CDP.
BASE_FEATURE(kServiceWorkerStaticRouterTypedRulesForDevTools,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, suppresses the service worker timeout when a payment handler
// window is open.
BASE_FEATURE(kServiceWorkerSuppressTimeoutWhenPaymentWindowOpen,
             base::FEATURE_ENABLED_BY_DEFAULT);

// (crbug.com/41337436): Enabled feature will have the ServiceWorker Client.url
// property be the creation URL. This means it does not reflect changes to the
// URL made by history.pushState() or similar history APIs.
// When disabled the ServiceWorker Client.url property will be the document URL
// including changes to history.pushState().
BASE_FEATURE(kServiceWorkerClientUrlIsCreationUrl,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for crbug.com/499449324. When enabled, `ServiceWorkerVersion`
// stores request timeout metadata directly on `InflightRequest` and scans
// `inflight_requests_` in `OnTimeoutTimer()` instead of maintaining a
// secondary `request_timeouts_` set with back-iterators.
BASE_FEATURE(kServiceWorkerInlineRequestTimeouts,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the browser process verifies that the URL of a main script
// request matches the service worker's script URL.
// See https://crbug.com/497983180.
BASE_FEATURE(kServiceWorkerVerifyMainScriptUrl,
             base::FEATURE_DISABLED_BY_DEFAULT);

// (crbug.com/486495094): When enabled, triggers a soft update check after
// functional events complete (spec step 8) and on worker start failure
// (spec step 5), per the "Fire Functional Event" spec algorithm.
BASE_FEATURE(kServiceWorkerSoftUpdateOnFunctionalEvent,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, stricter and aligned context validation is performed for
// ServiceWorker start checks and message event dispatching.
BASE_FEATURE(kServiceWorkerStrictContextValidation,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, a same-document navigation keeps the initiator origin and base
// URL of the document's FrameNavigationEntry, instead of recording the
// same-document navigation's initiator. This acts as a kill switch for
// https://crbug.com/590513449.
// Owner: rizvis@google.com
// TODO(crbug.com/590513449): Expires after the M164 branch cut. Remove it then.
BASE_FEATURE(kSessionHistoryKeepInitiatorOnSameDocument,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, NavigationControllerImpl reads a frame's FrameNavigationEntry
// from its own last_committed_frame_entry() instead of from
// GetLastCommittedEntry(), when updating session history. The two differ while
// a multi-frame history navigation is partially committed. This acts as a kill
// switch for https://crbug.com/560754831.
// Owner: arthursonzogni@chromium.org
// TODO(crbug.com/560754831): Expires after the M163 branch cut. Remove it then.
BASE_FEATURE(kSessionHistoryUseFrameCommittedEntry,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the browser process will derive the secure context state of a
// SharedWorker connection from its own authoritative ground truth
// (PolicyContainerHost) instead of trusting the renderer-supplied parameter.
BASE_FEATURE(kSharedWorkerSecureContextDerivationFromBrowser,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, main-frame same-document commits that replace the current
// normal (non-initial) entry without changing its entry index, URL, or virtual
// URL (e.g. `history.replaceState()` with the current URL) skip requesting
// NavigationStateChanged() invalidations and redundant
// VisibleSecurityStateChanged() notifications when no pending entry was
// discarded.
BASE_FEATURE(kSkipAllInvalidationsForUnchangedSameDocumentReplacement,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables skipping the early call to CommitPending when navigating away from a
// crashed frame.
BASE_FEATURE(kSkipEarlyCommitPendingForCrashedFrame,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, skips registration of RendererCancellationThrottle and instead
// keeps navigation cancellation behavior by reusing the requester
// NavigationClient.
BASE_FEATURE(kSkipRendererCancellationThrottle,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, main-frame same-document commits that replace the current
// entry without changing its URL or virtual URL (e.g.
// `history.replaceState()` with the current URL) do not include
// INVALIDATE_TYPE_URL in the resulting NavigationStateChanged() notification,
// so that embedders can skip URL-dependent UI updates.
BASE_FEATURE(kSkipUrlInvalidationForUnchangedSameDocumentReplacement,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// When enabled, ensure high-rank processes are on the LRU list while app is in
// background or the effective binding state is in conflict with low rank
// processes.
BASE_FEATURE(kStrictHighRankProcessLRU, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// When enabled, UI thread proxies of a main frame document's network
// subresource URLLoaderFactory (e.g. the extensions WebRequest proxy) bind
// their receivers to a kHigh priority task queue instead of the UI thread's
// default task queue, so that starting a subresource request isn't delayed by
// unrelated default-queue work.
BASE_FEATURE(kSubresourceLoaderProxyTaskQueue,
             base::FEATURE_DISABLED_BY_DEFAULT);
// When true, only documents that commit while their WebContents is visible use
// the kHigh priority task queue.
BASE_FEATURE_PARAM(bool,
                   kSubresourceLoaderProxyTaskQueueVisibleOnly,
                   &kSubresourceLoaderProxyTaskQueue,
                   true);
// When true, prerendered main frames also use the kHigh priority task queue
// (subject to `kSubresourceLoaderProxyTaskQueueVisibleOnly`). False by default
// so background prerenders do not preempt default-queue UI work for the primary
// page.
BASE_FEATURE_PARAM(bool,
                   kSubresourceLoaderProxyTaskQueueIncludePrerendering,
                   &kSubresourceLoaderProxyTaskQueue,
                   false);

// Allows swipe left/right from touchpad change browser navigation.
// On platforms that don't have this enabled by default, the overscroll gesture
// is handled at a different level and not through the interpretation of scroll
// events.
BASE_FEATURE(kTouchpadOverscrollHistoryNavigation,
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Enable TrustedTypes .fromLiteral support.
BASE_FEATURE(kTrustedTypesFromLiteral, base::FEATURE_DISABLED_BY_DEFAULT);

// Optimize DirectManipulationHelper by updating its event handler when the
// window parent changes instead of tearing down and recreating the whole
// helper. This is a temporary flag to test the performance impact of the
// optimization.
#if BUILDFLAG(IS_WIN)
BASE_FEATURE(kUpdateDirectManipulationHelperOnParentChange,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Exercises event-based I/O in ordinary Win32 renderers independently of Basic
// Process activation. Other process types retain the IOCP backend.
BASE_FEATURE(kUseEventBasedMessagePumpForIOInRenderer,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// Validate the code signing identity of the network process before establishing
// a Mojo connection with it.
#if BUILDFLAG(IS_MAC)
BASE_FEATURE(kValidateNetworkServiceProcessIdentity,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_MAC)

// Gates DedicatedWorker BrowserInterfaceBroker binders until script load starts
// (killswitch for crbug.com/585386594).
BASE_FEATURE(kVerifyScriptLoadStartedForDedicatedWorkerBinders,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Pre-warm up the network process on browser startup.
#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kWarmUpNetworkProcess, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// Enable WebAssembly dynamic tiering (only tier up hot functions).
BASE_FEATURE(kWebAssemblyDynamicTiering, base::FEATURE_ENABLED_BY_DEFAULT);

// Loads unmodified WebUI resources (both compressed and uncompressed) directly
// into a payload-sized Mojo data pipe instead of an intermediate buffer.
// Eligible resources are written synchronously into the pipe regardless of
// `kWebUISyncDataPipeWrite`, subsuming it for that subset; experiments
// isolating this optimization should compare {WebUISyncDataPipeWrite} vs
// {WebUISyncDataPipeWrite, WebUIDirectResourceDecompression}.
BASE_FEATURE(kWebUIDirectResourceDecompression,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables in-process resource loading for WebUI renderer processes.
BASE_FEATURE(kWebUIInProcessResourceLoading, base::FEATURE_ENABLED_BY_DEFAULT);

// Optimizes WebUI `LocalResourceLoaderConfig` generation and avoids redundant
// deep-clones during navigation commit.
BASE_FEATURE(kWebUIOptimizeLocalResourceLoaderConfig,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Writes WebUI resource bytes synchronously into a payload-sized Mojo data
// pipe when they fit in the pipe capacity, instead of streaming them through
// `mojo::DataPipeProducer` on the `ThreadPool`.
BASE_FEATURE(kWebUISyncDataPipeWrite, base::FEATURE_DISABLED_BY_DEFAULT);

// Rejects redirects from local-scheme worker main script URLs and sanitizes
// local-scheme worker main script response metadata.
BASE_FEATURE(kWorkerScriptLocalSchemeRedirectCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Please keep features in alphabetical order.

bool IsEnforceSameDocumentOriginInvariantsEnabled() {
  return base::FeatureList::IsEnabled(kEnforceSameDocumentOriginInvariants) &&
         base::FeatureList::IsEnabled(
             blink::features::kTreatMhtmlInitialDocumentLoadsAsCrossDocument);
}

}  // namespace features
