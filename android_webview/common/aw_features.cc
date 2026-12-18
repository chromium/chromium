// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/common/aw_features.h"

#include "base/feature.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"

namespace android_webview::features {

// Alphabetical:

// When enabled, creates a spare renderer for the default webview profile
BASE_FEATURE(kCreateSpareRendererForDefaultProfile,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Post Chromium startup in the WebView constructor. Only has any effect
// when kStartupNonBlockingWebViewConstructor is enabled.
BASE_FEATURE(kPostChromiumStartupInWebViewConstructor,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, requests the compositor warm-up (crbug.com/41496019) for the
// prerender trigger.
BASE_FEATURE(kPrerender2WarmUpCompositorForWebView,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables non-blocking WebView constructor.
BASE_FEATURE(kStartupNonBlockingWebViewConstructor,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, starts observing for Android OS accessibility changes on
// startup.
BASE_FEATURE(kWebViewObserveAccessibilityState,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch for Profile.addQuicHints.
BASE_FEATURE(kWebViewAddQuicHints, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch allowing eligible surfaces (such as WebSurface) to scroll
// asynchronously without blocking the UI thread after VSync.
BASE_FEATURE(kWebViewAsyncScrolling, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables kAvoidUnnecessaryBeforeUnloadCheckSync on Android WebView, allowing
// navigations without beforeunload handlers to continue synchronously. Note
// that this will only take effect iff both this feature flag and the
// kAvoidUnnecessaryBeforeUnloadCheckSync flag are enabled
// (https://crbug.com/512745436).
BASE_FEATURE(kWebViewAvoidUnnecessaryBeforeUnloadCheckSync,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Preloads expensive classes that will be used by WebView on a background
// thread.
BASE_FEATURE(kWebViewAwClassPreloader, base::FEATURE_ENABLED_BY_DEFAULT);

// Enable back/forward cache support in WebView. Note that this will only take
// effect iff both this feature flag and the content/public kBackForwardCache
// flag is enabled.
BASE_FEATURE(kWebViewBackForwardCache, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables preloading WebView classes on a background thread during early
// startup.
BASE_FEATURE(kWebViewBackgroundClassPreloading,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables tracing init on a background thread. This is mutually exclusive with
// `kWebViewEarlyTracingInit`. If both flags are enabled,
// `kWebViewEarlyTracingInit` will take precedent.
BASE_FEATURE(kWebViewBackgroundTracingInit, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, WebSocket connections are refused while the BlockNetworkLoads
// setting is enabled. This is a kill switch, so it is enabled by default.
BASE_FEATURE(kWebViewBlockNetworkLoadsForWebSockets,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables boosting the renderer main thread priority during navigation.
BASE_FEATURE(kWebViewBoostRendererPriorityOnNavigation,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables parsing a custom header passed by the WebView embedder during a
// prefetch request that allows bypassing the HTTP cache for that request.
// This is a kill switch, so it is enabled by default.
// TODO(crbug.com/455296998): Remove this code for M145.
BASE_FEATURE(kWebViewBypassHttpCacheForPrefetchFromHeader,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, instead of using the 20MiB as the HTTP cache
// limit, derive the value from the cache quota allocated to the app by the
// Android framework.
//
// Each code cache's limit will be half the value of the HTTP cache limit.
BASE_FEATURE(kWebViewCacheSizeLimitDerivedFromAppCacheQuota,
             base::FEATURE_ENABLED_BY_DEFAULT);

// The multiplier that is used to compute the cache limit from the cache quota.
const base::FeatureParam<double> kWebViewCacheSizeLimitMultiplier{
    &kWebViewCacheSizeLimitDerivedFromAppCacheQuota,
    "WebViewCacheSizeLimitMultiplier", 0.1};

// The minimum HTTP cache size limit
const base::FeatureParam<int> kWebViewCacheSizeLimitMinimum{
    &kWebViewCacheSizeLimitDerivedFromAppCacheQuota,
    "WebViewCacheSizeLimitMinimum", 20 * 1024 * 1024};

// The maximum HTTP cache size limit
const base::FeatureParam<int> kWebViewCacheSizeLimitMaximum{
    &kWebViewCacheSizeLimitDerivedFromAppCacheQuota,
    "WebViewCacheSizeLimitMaximum", 320 * 1024 * 1024};

// The code cache limit is this multiplier times the HTTP cache limit
const base::FeatureParam<double> kWebViewCodeCacheSizeLimitMultiplier{
    &kWebViewCacheSizeLimitDerivedFromAppCacheQuota,
    "WebViewCodeCacheSizeLimitMultiplier", 0.5};

// Enables access to the request body for content restriction in WebView.
BASE_FEATURE(kWebViewContentRestrictionRequestBodySupport,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables content restriction support in WebView.
BASE_FEATURE(kWebViewContentRestrictionSupport,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Timeout duration for content restriction classification requests before
// we give up and assume the platform is non-responsive.
const base::FeatureParam<base::TimeDelta> kWebViewContentRestrictionTimeout{
    &kWebViewContentRestrictionSupport, "WebViewContentRestrictionTimeout",
    base::Seconds(10)};

// Enables a simpler URL fixup implementation for URLs passed to CookieManager.
BASE_FEATURE(kWebViewCookieManagerSimplerUrlFixups,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the Cross Origin Isolated Allowlist API. The allowlist enables
// developers to opt out of origin isolation requirements for certain features
// who require it.
BASE_FEATURE(kWebViewCrossOriginAllowlistApi, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for deferring URL loader requests on pending popup `WebContents`
// in `AwProxyingURLLoaderFactory::CreateLoaderAndStart()` until
// `AwContentsIoThreadClient::Associate()` attaches the target `WebView`, or
// cancelling them if the `WebContents` is destroyed first.
BASE_FEATURE(kWebViewDeferPendingPopupRequests,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables adding feature parameters via WebView DevUi.
BASE_FEATURE(kWebViewDevUiParams, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled (which is the default state) a navigation will download a
// Favicon. When disabled (which can be done through Finch or Flag UI) a
// navigation will not download a Favicon.
BASE_FEATURE(kWebViewDownloadFavicons, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables early Java startup tracing, which unconditionally collects timing
// information and queues runnables to emit the trace events once Perfetto is
// initialized. This flag does not affect tracing in native code.
BASE_FEATURE(kWebViewEarlyStartupTracing, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables early tracing init. This will initialize tracing as soon as the
// native library is loaded, which should make it available by the time we start
// calling content code.
BASE_FEATURE(kWebViewEarlyTracingInit, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables recording user actions for API calls.
BASE_FEATURE(kWebViewEnableApiCallUserActions,
             base::FEATURE_DISABLED_BY_DEFAULT);

// This enables WebView crashes. Note: this does NOT work by itself. This
// feature flag also requires you to pick the type of crash using a commandline
// switch. You must provide either --webview-force-crash-java or
// --webview-force-crash-native. It works this way for testing reasons:
// 1. Make a build where this BASE_FEATURE is hardcoded to enabled-by-default
//    (temporarily). This is safe because real user devices don't have either
//    commandline switch enabled.
// 2. On a test device, enable the commandline switch for either native or Java
//    crashes.
// 3. Deploy a kill switch config to disable the BASE_FEATURE and confirm this
//    stops the test device from crashing.
BASE_FEATURE(kWebViewEnableCrash, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the resolution of hostnames via platform DNS APIs in WebView.
BASE_FEATURE(kWebViewEnableDnsPlatform, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<bool> kWebViewEnableDnsPlatformNoSystem{
    &kWebViewEnableDnsPlatform, "no_system", true};

// When enabled, the default user agent string is fetched more quickly without
// waiting for chromium startup to complete.
BASE_FEATURE(kWebViewFasterGetDefaultUserAgent,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enable JS FileSystemAccess API.
// This flag is set by WebView internal code based on an app's targetSdkVersion.
// It is enabled for version B+. The default value here is not relevant, and is
// not expected to be manually changed.
// TODO(b/364980165): Flag can be removed when SDK versions prior to B are no
// longer supported.
BASE_FEATURE(kWebViewFileSystemAccess, base::FEATURE_DISABLED_BY_DEFAULT);

// Force the default WebAuthn state to be APP mode.
BASE_FEATURE(kWebViewForceWebAuthn, base::FEATURE_DISABLED_BY_DEFAULT);

// Gate text-size-adjust on whether the app called
// setLayoutAlgorithm(TEXT_AUTOSIZING).
// NOTE: When modifying behavior related to this flag, please e-mail
// webview-font-settings@google.com as an FYI. Googlers, more info is
// available at go/webview-font-settings.
BASE_FEATURE(kWebViewGateTextSizeAdjustOnTextAutosizing,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Grants renderers permission to request content:// URLs only once they host
// local content (content:// or file:// pages, or loadDataWithBaseURL() with a
// non-data base URL), instead of granting it to every renderer at launch.
// See crbug.com/498771668.
BASE_FEATURE(kWebViewGrantContentSchemeOnDemand,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, memory is aggressively purged when WebView apps go to the
// background.
BASE_FEATURE(kWebViewPurgeMemoryInBackground,
             base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<base::TimeDelta> kWebViewPurgeMemoryInBackgroundDelay{
    &kWebViewPurgeMemoryInBackground, "purge_delay", base::Minutes(4)};

// Partial kill switch for the HTTP Cache Quota API.
//
// When enabled, HTTP Cache quota can be configured by the WebView embedder.
// When disabled, the setters are no-ops and defaults are restored.
//
// Note that getters still function regardless of whether this feature is
// enabled, though they may not reflect any embedder configured values.
BASE_FEATURE(kWebViewHttpCacheQuotaApi, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, the quota for the Default profile may be configured.
const base::FeatureParam<bool> kWebViewHttpCacheQuotaApiAllowForDefaultProfile{
    &kWebViewHttpCacheQuotaApi, "AllowForDefaultProfile", true};

// When enabled, the quota for a profile may be shrunk below the default quota.
const base::FeatureParam<bool> kWebViewHttpCacheQuotaApiAllowShrinking{
    &kWebViewHttpCacheQuotaApi, "AllowShrinking", true};

// When enabled, quota changes are propagated to the network service at runtime,
// without having to wait for an app restart.
const base::FeatureParam<bool> kWebViewHttpCacheQuotaApiRuntimeUpdate{
    &kWebViewHttpCacheQuotaApi, "RuntimeUpdate", true};

// The minimum cache quota size that clamps any default or embedder-supplied
// value. MUST be >= 1, and < 2**31.
const base::FeatureParam<int> kWebViewHttpCacheQuotaApiMinimum{
    &kWebViewHttpCacheQuotaApi, "Minimum", 5 * 1024 * 1024};

// The maximum cache quota size that clamps any default or embedder-supplied
// value. MUST be >= Minimum.
//
// 320MiB is chosen as the default because it mirrors the upper limits used in
// both android_webview's and net's default quota logic, and greater values
// haven't previously been tested in WebView.
const base::FeatureParam<int> kWebViewHttpCacheQuotaApiMaximum{
    &kWebViewHttpCacheQuotaApi, "Maximum", 320 * 1024 * 1024};

// When enabled, the code cache quota is derived from the embedder-supplied HTTP
// cache quota. When disabled, it is instead derived from the default HTTP cache
// quota size.
const base::FeatureParam<bool> kWebViewHttpCacheQuotaApiAffectsCodeCache{
    &kWebViewHttpCacheQuotaApi, "AffectsCodeCache", true};

// When enabled, using the cache quota API will initialize the cache backend if
// it has not already been initialized. This may trigger evictions more readily.
const base::FeatureParam<bool> kWebViewHttpCacheQuotaApiForceBackendInit{
    &kWebViewHttpCacheQuotaApi, "ForceBackendInit", true};

// This enables WebView's hyperlink context menu.
BASE_FEATURE(kWebViewHyperlinkContextMenu, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, <video> elements without an explicitly specified poster will
// use Chromium's usual logic to pick a frame from the video, instead of calling
// the app's WebChromeClient.getDefaultVideoPoster() implementation.
BASE_FEATURE(kWebViewIgnoreDefaultVideoPoster,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether we ignore duplicate navigations or not, in favor of
// preserving the already ongoing navigation.
BASE_FEATURE(kWebViewIgnoreDuplicateNavs, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<base::TimeDelta> kWebViewDuplicateNavThreshold{
    &kWebViewIgnoreDuplicateNavs, "duplicate_nav_threshold", base::Seconds(3)};

// When enabled, runs WebView initialization during WebViewChromium constructor
// rather than waiting for the framework to call init().
BASE_FEATURE(kWebViewInitInConstructor, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables initialization of the renderer process during WebContents creation.
BASE_FEATURE(kWebViewInitRendererDuringWebContentsCreation,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled zoom picker is invoked on every kGestureScrollUpdate consumed ack,
// otherwise the zoom picker is persistently shown from scroll start to scroll
// end plus the usual delay in hiding.
BASE_FEATURE(kWebViewInvokeZoomPickerOnGSU, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, cookie policy settings are captured at RestrictedCookieManager
// creation time and used throughout its lifetime. This enables shared memory
// cookie versioning to reduce IPC overhead.
BASE_FEATURE(kWebViewLatchedCookiePolicy, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for limiting cross-origin paint holding without user activation
// in WebView. When enabled, WebView disallows non-activated cross-origin paint
// holding like other embedders.
BASE_FEATURE(kWebViewLimitCrossOriginNonActivatedPaintHolding,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, the renderer process that WebView warms up during startup is
// lowered to a WAIVED binding if it is still unused after a delay, so the OS
// can reclaim it if the app never creates a WebView.
BASE_FEATURE(kWebViewLowerWarmUpProcessPriority,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch to require potentially trustworthy origins for media capture
// permission requests in WebView.
BASE_FEATURE(kWebViewMediaAccessRequiresSecureOrigin,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Install the profiling client with memory_system::Initializer. If this is
// enabled the profiler MAY be started by
// HeapProfilerController::StartIfEnabled, which is controlled by the
// cross-platform features in
// components/heap_profiling/in_process/heap_profiler_parameters.h. Otherwise
// the profiler will never be started.
BASE_FEATURE(kWebViewMemoryProfilingClient, base::FEATURE_DISABLED_BY_DEFAULT);

// Migrates WebView's visited links database to the new partitioned database
// structure without performing actual partitioning.
BASE_FEATURE(kWebViewMigrateVisitedLinks, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, passive mixed content (Audio/Video/Image subresources loaded
// over HTTP on HTTPS sites) will be autoupgraded to HTTPS, and the load will be
// blocked if the resource fails to load over HTTPS. This only affects apps that
// set the mixed content mode to MIXED_CONTENT_COMPATIBILITY_MODE, autoupgrades
// are always disabled for MIXED_CONTENT_NEVER_ALLOW and
// MIXED_CONTENT_ALWAYS_ALLOW modes.
BASE_FEATURE(kWebViewMixedContentAutoupgrades,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Moves some of the work that is being run during
// `startChromium` to be done beforehand during WebView provider
// initialization. This is expected to improve startup performance especially
// when async startup takes place.
BASE_FEATURE(kWebViewMoveWorkToProviderInit, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, WebViewMoveWorkToProviderInit tasks are run on a posted task
// instead of synchronously during WebView provider initialization. Only has any
// effect if `kWebViewMoveWorkToProviderInit` is also enabled.
BASE_FEATURE(kWebViewMoveWorkToProviderInitThreadPool,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, accessing multi-profile APIs skips automatic initialization
// of the Default profile during startup.
BASE_FEATURE(kWebViewMultiProfileSkipDefaultProfile,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for the WebView Navigate method.
BASE_FEATURE(kWebViewNavigate, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for draining the prefetch queue prior to loading the URL in the
// WebView Navigate method.
BASE_FEATURE(kWebViewNavigateDrainPrefetch, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, the provisional cookie store is properly closed before the
// Network Service opens the database, fixing race conditions that can cause
// cookie loss and CHECK failures when cookies are set before WebView is fully
// initialized.
BASE_FEATURE(kWebViewNonBlockingCookieStoreHandoff,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for using the low entropy source provided by the nonembedded
// WebView service.
BASE_FEATURE(kWebViewNonembeddedLowEntropySourceKillSwitch,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, opts in WebView to GMSCore's bindService optimizations.
BASE_FEATURE(kWebViewOptInToGmsBindServiceOptimization,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, HttpServerProperties will be persisted to disk across
// app restarts.
BASE_FEATURE(kWebViewPersistHttpServerProperties,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, TransportSecurityState (including dynamic HSTS entries) will
// be persisted to disk across app restarts.
BASE_FEATURE(kWebViewPersistTransportSecurity,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kWebViewPrefetchAheadOfPrerender,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Prefetches the native WebView code to memory during startup.
BASE_FEATURE(kWebViewPrefetchNativeLibrary, base::FEATURE_ENABLED_BY_DEFAULT);

// This enables to start main resource prefetch request from off the main thread
// for WebView Prefetch API. See crbug.com/452406598, crbug.com/452389538 for
// more details. Only takes effect if `kPrefetchOffTheMainThread` is enabled
// as well.
BASE_FEATURE(kWebViewPrefetchOffTheMainThread,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, stale `AwPrefetchHandleWrapper`s in `AwPrefetchManagerData` are
// proactively pruned when new prefetch requests are added or reserved.
BASE_FEATURE(kWebViewPrefetchPruneStaleWrappers,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch for reporting `PreloadServingMetrics` and `NavigationInitiator`
// metrics for WebView.
BASE_FEATURE(kWebViewPreloadServingMetrics, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for not flushing BackForwardCache when the supported hardware
// accelerated features are toggled, which happens on every window detach and
// attach.
BASE_FEATURE(kWebViewPreserveBackForwardCacheOnDetach,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for preserving Google Account mirroring configuration when
// AwContents adopts a new native instance (e.g., for popup windows).
BASE_FEATURE(kWebViewPreserveGoogleAccountMirroring,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, preconnect requests trigger compression dictionary prewarming.
BASE_FEATURE(kWebViewPrewarmDictionaryOnPreconnect,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<AwPrewarmDictionaryCleanupMode>::Option
    kAwPrewarmDictionaryCleanupModeOptions[] = {
        {AwPrewarmDictionaryCleanupMode::kEventsOnly, "events_only"},
        {AwPrewarmDictionaryCleanupMode::kTimerOnly, "timer_only"},
        {AwPrewarmDictionaryCleanupMode::kHybrid, "hybrid"},
};
const base::FeatureParam<AwPrewarmDictionaryCleanupMode>
    kWebViewPrewarmDictionaryCleanupMode{
        &kWebViewPrewarmDictionaryOnPreconnect, "CleanupMode",
        AwPrewarmDictionaryCleanupMode::kHybrid,
        &kAwPrewarmDictionaryCleanupModeOptions};
// Maximum number of prewarmed dictionaries retained concurrently.
const base::FeatureParam<int> kWebViewPrewarmDictionaryOnPreconnectMaxEntries{
    &kWebViewPrewarmDictionaryOnPreconnect, "MaxEntries", 4};

// Enables lazy profile creation in WebView.
BASE_FEATURE(kWebViewProfileStoreNotTriggerStartup,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Propagate Android's network change notification signals to the networking
// stack. This only propagates the following notifications:
// * OnNetworkConnected
// * OnNetworkDisconnected
// * OnNetworkMadeDefault
// * OnNetworkSoonToDisconnect.
// AreNetworkHandlesCurrentlySupported is also controlled through this flag.
BASE_FEATURE(kWebViewPropagateNetworkChangeSignals,
             "webViewPropagateNetworkChangeSignals",
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, records histograms relating to app's cache size.
BASE_FEATURE(kWebViewRecordAppCacheHistograms,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Reduce when the app's copy of the finch seed expires. This makes WebView more
// aggressive in requesting a new copy of its finch seed.
BASE_FEATURE(kWebViewReducedSeedExpiration, base::FEATURE_ENABLED_BY_DEFAULT);

// This flag reduces the minimum amount of time before WebView can request a new
// seed. This, in conjunction with kWebViewReducedSeedExpiration, should mean
// more up-to-date copies of finch seeds.
BASE_FEATURE(kWebViewReducedSeedRequestPeriod,
             base::FEATURE_ENABLED_BY_DEFAULT);

// This enables reducing webview user-agent android version and device model.
BASE_FEATURE(kWebViewReduceUAAndroidVersionDeviceModel,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Allow WebView initialization to continue in the case where an old instance of
// the same app process is stuck holding the lock.
BASE_FEATURE(kWebViewRelaxDataDirLocking, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, WebView support for Instant Apps is removed.
BASE_FEATURE(kWebViewRemoveInstantAppSupport,
             base::FEATURE_DISABLED_BY_DEFAULT);

// This enables RenderDocument in WebView. Note that this will only take effect
// iff both this feature flag and the content/public kRenderDocument flag is
// enabled.
BASE_FEATURE(kWebViewRenderDocument, base::FEATURE_ENABLED_BY_DEFAULT);

// Limits WebView to one renderer process per shard of each profile, instead of
// one renderer process overall.
BASE_FEATURE(kWebViewRendererProcessLimitPerShard,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, clipboard paste is restricted to focused frames and requires
// a browser-observed user paste command in addition to user interaction.
BASE_FEATURE(kWebViewRestrictClipboardPaste, base::FEATURE_ENABLED_BY_DEFAULT);

// Only lets renderers that ChildProcessSecurityPolicy allows to request
// content:// URLs load content:// subresources. Navigations aren't affected.
// See crbug.com/498771668.
BASE_FEATURE(kWebViewRestrictContentUrlSubresources,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When site shards are configured, marks a new WebView or prerender frame's
// unused renderer as used in the default shard if another used renderer already
// exists, so kEmbedderSites navigations reuse the existing kEmbedderSites
// renderer, and releases that host if it never started a process.
// TODO(b/597054870): Remove once the //content fix lands.
BASE_FEATURE(kWebViewReuseIsolatedSiteRenderer,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables using a single shared gpu::SharedContextState across all
// OutputSurfaceProviderWebView instances.
BASE_FEATURE(kWebViewSingleSharedContextState,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, navigation headers will be saved and restored as part
// of saved state for WebView.
BASE_FEATURE(kWebViewSaveStateIncludeHeaders, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for registering AwScreenOrientationDelegate in
// AwBrowserMainParts.
BASE_FEATURE(kWebViewScreenOrientationLock, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for WebSettings setShouldDownloadFavicons method.
BASE_FEATURE(kWebViewSetDownloadFaviconsEnabled,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables dynamic site isolation in WebView for sites where the user enters,
// autofills, or submits a password. Note that this only takes effect if
// dynamic isolated origins and site_isolation::features::
// kSiteIsolationForPasswordSites are also enabled.
BASE_FEATURE(kWebViewSiteIsolationForPasswordSites,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch for not logging WebViewCachedFlags reads to
// Variations.FeatureAccessEarly. This is itself a cached flag, so disabling it
// takes effect on the next WebView launch.
BASE_FEATURE(kWebViewSkipCachedFlagsEarlyAccessLogging,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Whether to skip shouldInterceptRequest and other checks for prefetch
// requests.
BASE_FEATURE(kWebViewSkipInterceptsForPrefetch,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, certain static methods in SharedStatics do not trigger startup.
BASE_FEATURE(kWebViewStaticMethodsNotTriggerStartup,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch for updating RfhToIoThreadClientMap on SubFrameCreated IPC.
// When enabled, the map is not updated from the SubFrameCreated IPC.
// TODO(crbug.com/497094708): Remove this flag and apply
// https://crrev.com/c/8159020 in ~5 months (~January 2027).
BASE_FEATURE(kWebViewSubFrameCreatedDoNotUpdateClientMap,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled out of process subframes get the same process importance as the
// main frame instead of NORMAL priority.
BASE_FEATURE(kWebViewSubframeImportance, base::FEATURE_ENABLED_BY_DEFAULT);

// Uses SurfaceControl transaction completion callbacks and present fences to
// compute accurate presentation timestamps in WebView.
BASE_FEATURE(kWebViewSurfaceControlPresentationTimestamps,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for synchronously deleting rejected and colliding popup
// `WebContents` in `AwWebContentsDelegate::AddNewContents()` instead of
// posting `DeleteSoon()`.
BASE_FEATURE(kWebViewSynchronouslyDeleteRejectedPopups,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill-switch for the WebView Synthetic Trials API. While enabled,
// pre-startup Variations IDs are consumed from AndroidX (and recorded to
// `Android.WebView.ConsumedVariationsId`), though they are only actually
// applied to the `SyntheticTrialRegistry` if
// `kWebViewSyntheticTrialsApiApplyAtStartup` is also enabled.
BASE_FEATURE(kWebViewSyntheticTrialsApi, base::FEATURE_ENABLED_BY_DEFAULT);
// Controls whether pre-startup Variations IDs consumed via the WebView
// Synthetic Trials API are applied to `SyntheticTrialRegistry` at startup.
// Disabled by default and intentionally not exposed in
// `ProductionSupportedFlagList` so consuming IDs can roll out safely before
// enabling application via Finch.
const base::FeatureParam<bool> kWebViewSyntheticTrialsApiApplyAtStartup{
    &kWebViewSyntheticTrialsApi, "apply_at_startup", false};

// A Feature used for WebView variations tests. Not used in production. Please
// do not clean up this stale feature: we intentionally keep this feature flag
// around for testing purposes.
BASE_FEATURE(kWebViewTestFeature, base::FEATURE_DISABLED_BY_DEFAULT);

// A no-op feature flag used to verify that the nonembedded low entropy source
// pipeline for Finch experiments is working correctly. This feature is not
// intended to be used to gate any production code.
BASE_FEATURE(kWebViewTestNonembeddedLowEntropySource,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Provide the unreduced product version from the AwContentBrowserClient API,
// regardless of the user agent reduction policy.
BASE_FEATURE(kWebViewUnreducedProductVersion, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for updating the DisplayAndroid observer when the display
// changes.
BASE_FEATURE(kWebViewUpdateDisplayObserverOnDisplayChanges,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, all the layered studies in WebView will use WebView low entropy
// source instead of the app's low entropy source.
BASE_FEATURE(kWebViewUseWVLESForLayeredStudy, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, binds FrameSinkManager as a DirectReceiver, allowing IPCs
// targeting that interface, and any other interfaces passed through it to
// arrive without the intermediate I/O thread hop.
BASE_FEATURE(kWebViewVizDirectCompositorThreadIpcFrameSinkManager,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, eagerly warms up the Network Service during early native
// browser process startup in WebView.
BASE_FEATURE(kWebViewWarmupNetworkService, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, WebAuthn requests are blocked on pages with TLS/SSL errors.
BASE_FEATURE(kWebViewWebAuthnRequiresSecureOrigin,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for WebSettings setWebGraphicsEnabled.
BASE_FEATURE(kWebViewWebGraphicsSwitchEnabled,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for reporting web performance metrics.
BASE_FEATURE(kWebViewWebPerformanceMetricsReporting,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Don't add new features to the end! Insert them in alphabetical order to
// reduce conflicts.

}  // namespace android_webview::features
