// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.support_lib_boundary.util;

import org.jspecify.annotations.NullMarked;

/**
 * Class containing all the features the support library can support. This class lives in the
 * boundary interface directory so that the Android Support Library and Chromium can share its
 * definition.
 */
@NullMarked
public class Features {

    // Features suffixed with DEV will only be visible on debug devices.
    public static final String DEV_SUFFIX = ":dev";

    // This class just contains constants representing features.
    private Features() {}

    // WebViewCompat#postVisualStateCallback
    // WebViewClientCompat#onPageCommitVisible
    public static final String VISUAL_STATE_CALLBACK = "VISUAL_STATE_CALLBACK";

    // WebViewClientCompat#onReceivedError(WebView, WebResourceRequest, WebResourceError)
    public static final String RECEIVE_WEB_RESOURCE_ERROR = "RECEIVE_WEB_RESOURCE_ERROR";

    // WebViewClientCompat#onReceivedHttpError
    public static final String RECEIVE_HTTP_ERROR = "RECEIVE_HTTP_ERROR";

    // WebViewClientCompat#onSafeBrowsingHit
    public static final String SAFE_BROWSING_HIT = "SAFE_BROWSING_HIT";

    // WebViewClientCompat#shouldOverrideUrlLoading
    public static final String SHOULD_OVERRIDE_WITH_REDIRECTS = "SHOULD_OVERRIDE_WITH_REDIRECTS";

    // WebSettingsCompat.getOffscreenPreRaster
    // WebSettingsCompat.setOffscreenPreRaster
    public static final String OFF_SCREEN_PRERASTER = "OFF_SCREEN_PRERASTER";

    // WebSettingsCompat.getSafeBrowsingEnabled
    // WebSettingsCompat.setSafeBrowsingEnabled
    public static final String SAFE_BROWSING_ENABLE = "SAFE_BROWSING_ENABLE";

    // WebSettingsCompat.getDisabledActionModeMenuItems
    // WebSettingsCompat.setDisabledActionModeMenuItems
    public static final String DISABLED_ACTION_MODE_MENU_ITEMS = "DISABLED_ACTION_MODE_MENU_ITEMS";

    // WebViewCompat.startSafeBrowsing
    public static final String START_SAFE_BROWSING = "START_SAFE_BROWSING";

    // WebViewCompat.setSafeBrowsingAllowlist
    public static final String SAFE_BROWSING_ALLOWLIST = "SAFE_BROWSING_ALLOWLIST";

    // WebViewCompat.setSafeBrowsingWhitelist
    public static final String SAFE_BROWSING_WHITELIST = "SAFE_BROWSING_WHITELIST";

    // WebViewCompat.getSafeBrowsingPrivacyPolicyUrl
    public static final String SAFE_BROWSING_PRIVACY_POLICY_URL =
            "SAFE_BROWSING_PRIVACY_POLICY_URL";

    // ServiceWorkerControllerCompat.getInstance
    // ServiceWorkerControllerCompat.getServiceWorkerWebSettings
    // ServiceWorkerControllerCompat.setServiceWorkerClient
    public static final String SERVICE_WORKER_BASIC_USAGE = "SERVICE_WORKER_BASIC_USAGE";

    // ServiceWorkerClientCompat.shouldInterceptRequest
    public static final String SERVICE_WORKER_SHOULD_INTERCEPT_REQUEST =
            "SERVICE_WORKER_SHOULD_INTERCEPT_REQUEST";

    // ServiceWorkerWebSettingsCompat.getCacheMode
    // ServiceWorkerWebSettingsCompat.setCacheMode
    public static final String SERVICE_WORKER_CACHE_MODE = "SERVICE_WORKER_CACHE_MODE";

    // ServiceWorkerWebSettingsCompat.getAllowContentAccess
    // ServiceWorkerWebSettingsCompat.setAllowContentAccess
    public static final String SERVICE_WORKER_CONTENT_ACCESS = "SERVICE_WORKER_CONTENT_ACCESS";

    // ServiceWorkerWebSettingsCompat.getAllowFileAccess
    // ServiceWorkerWebSettingsCompat.setAllowFileAccess
    public static final String SERVICE_WORKER_FILE_ACCESS = "SERVICE_WORKER_FILE_ACCESS";

    // ServiceWorkerWebSettingsCompat.getBlockNetworkLoads
    // ServiceWorkerWebSettingsCompat.setBlockNetworkLoads
    public static final String SERVICE_WORKER_BLOCK_NETWORK_LOADS =
            "SERVICE_WORKER_BLOCK_NETWORK_LOADS";

    // WebResourceRequest.isRedirect
    public static final String WEB_RESOURCE_REQUEST_IS_REDIRECT =
            "WEB_RESOURCE_REQUEST_IS_REDIRECT";

    // WebResourceError.getDescription
    public static final String WEB_RESOURCE_ERROR_GET_DESCRIPTION =
            "WEB_RESOURCE_ERROR_GET_DESCRIPTION";

    // WebResourceError.getErrorCode
    public static final String WEB_RESOURCE_ERROR_GET_CODE = "WEB_RESOURCE_ERROR_GET_CODE";

    // SafeBrowsingResponse.backToSafety
    public static final String SAFE_BROWSING_RESPONSE_BACK_TO_SAFETY =
            "SAFE_BROWSING_RESPONSE_BACK_TO_SAFETY";

    // SafeBrowsingResponse.proceed
    public static final String SAFE_BROWSING_RESPONSE_PROCEED = "SAFE_BROWSING_RESPONSE_PROCEED";

    // SafeBrowsingResponse.showInterstitial
    public static final String SAFE_BROWSING_RESPONSE_SHOW_INTERSTITIAL =
            "SAFE_BROWSING_RESPONSE_SHOW_INTERSTITIAL";

    /**
     * @deprecated Feature was renamed to WEB_MESSAGE_ARRAY_BUFFER. Do not reuse feature name.
     */
    @Deprecated
    public static final String WEB_MESSAGE_GET_MESSAGE_PAYLOAD = "WEB_MESSAGE_GET_MESSAGE_PAYLOAD";

    // JsReplyProxy.postMessageWithPayload
    // WebMessage.getMessagePayload
    // WebMessagePayload.getAsArrayBuffer
    // WebMessagePayload.getAsString
    // WebMessagePayload.getType
    public static final String WEB_MESSAGE_ARRAY_BUFFER = "WEB_MESSAGE_ARRAY_BUFFER";

    // WebMessagePortCompat.postMessage
    public static final String WEB_MESSAGE_PORT_POST_MESSAGE = "WEB_MESSAGE_PORT_POST_MESSAGE";

    // WebMessagePortCompat.close
    public static final String WEB_MESSAGE_PORT_CLOSE = "WEB_MESSAGE_PORT_CLOSE";

    // WebMessagePortCompat.setWebMessageCallback(WebMessageCallbackCompat)
    // WebMessagePortCompat.setWebMessageCallback(WebMessageCallbackCompat, Handler)
    public static final String WEB_MESSAGE_PORT_SET_MESSAGE_CALLBACK =
            "WEB_MESSAGE_PORT_SET_MESSAGE_CALLBACK";

    // WebViewCompat.createWebMessageChannel
    public static final String CREATE_WEB_MESSAGE_CHANNEL = "CREATE_WEB_MESSAGE_CHANNEL";

    // WebViewCompat.postWebMessage
    public static final String POST_WEB_MESSAGE = "POST_WEB_MESSAGE";

    // WebMessageCallbackCompat.onMessage
    public static final String WEB_MESSAGE_CALLBACK_ON_MESSAGE = "WEB_MESSAGE_CALLBACK_ON_MESSAGE";

    // WebViewCompat.getWebViewClient
    public static final String GET_WEB_VIEW_CLIENT = "GET_WEB_VIEW_CLIENT";

    // WebViewCompat.getWebChromeClient
    public static final String GET_WEB_CHROME_CLIENT = "GET_WEB_CHROME_CLIENT";

    // ProxyController.setProxyOverride
    // ProxyController.clearProxyOverride
    public static final String PROXY_OVERRIDE = "PROXY_OVERRIDE:3";

    // ProxyController.setProxyOverride
    public static final String PROXY_OVERRIDE_REVERSE_BYPASS = "PROXY_OVERRIDE_REVERSE_BYPASS";

    // WebSettingsCompat.setWillSuppressErrorPage
    // WebSettingsCompat.getWillSuppressErrorPage
    public static final String SUPPRESS_ERROR_PAGE = "SUPPRESS_ERROR_PAGE";

    // WebViewCompat.getWebViewRenderer
    public static final String GET_WEB_VIEW_RENDERER = "GET_WEB_VIEW_RENDERER";

    // WebViewRenderer.terminate
    public static final String WEB_VIEW_RENDERER_TERMINATE = "WEB_VIEW_RENDERER_TERMINATE";

    // TracingController.getInstance
    // TracingController.isTracing
    // TracingController.start
    // TracingController.stop
    public static final String TRACING_CONTROLLER_BASIC_USAGE = "TRACING_CONTROLLER_BASIC_USAGE";

    // Renderer client set/getter and callbacks:
    //
    // WebView.getWebViewRendererClient
    // WebView.setWebViewRendererClient
    // WebViewRendererClient.onRendererUnresponsive()
    // WebViewRendererClient.onRendererResponsive()
    public static final String WEB_VIEW_RENDERER_CLIENT_BASIC_USAGE =
            "WEB_VIEW_RENDERER_CLIENT_BASIC_USAGE";

    // WebViewCompat.isMultiProcessEnabled
    public static final String MULTI_PROCESS_QUERY = "MULTI_PROCESS_QUERY";

    // WebSettingsCompat.setForceDark
    // WebSettingsCompat.getForceDark
    public static final String FORCE_DARK = "FORCE_DARK";

    // Preferences between force dark and media query for dark theme support:
    //
    // WebSettingsCompat.setForceDarkBehavior
    // WebSettingsCompat.getForceDarkBehavior
    public static final String FORCE_DARK_BEHAVIOR = "FORCE_DARK_BEHAVIOR";

    // WebSettingsCompat.setAlgorithmicDarkeningAllowed
    // WebSettingsCompat.isAlgorithmicDarkeningAllowed
    public static final String ALGORITHMIC_DARKENING = "ALGORITHMIC_DARKENING";

    // WebViewCompat.addWebMessageListener
    // WebViewCompat.removeWebMessageListener
    public static final String WEB_MESSAGE_LISTENER = "WEB_MESSAGE_LISTENER";

    // WebViewCompat.addDocumentStartJavascript
    public static final String DOCUMENT_START_SCRIPT = "DOCUMENT_START_SCRIPT:1";

    // WebSettingsCompat.setWebAuthnSupport
    // WebSettingsCompat.getWebAuthnSupport
    public static final String WEB_AUTHENTICATION = "WEB_AUTHENTICATION";

    // WebSettingsCompat.setRequestedWithHeaderMode
    // WebSettingsCompat.getRequestedWithHeaderMode
    // ServiceWorkerWebSettingsCompat.setRequestedWithHeaderMode
    // ServiceWorkerWebSettingsCompat.getRequestedWithHeaderMode
    /**
     * @deprecated Feature was never launched. Do not reuse feature name.
     */
    @Deprecated
    public static final String REQUESTED_WITH_HEADER_CONTROL = "REQUESTED_WITH_HEADER_CONTROL";

    // WebSettingsCompat.setRequestedWithHeaderAllowList
    // WebSettingsCompat.getRequestedWithHeaderAllowList
    // ServiceWorkerWebSettingsCompat.setRequestedWithHeaderAllowList
    // ServiceWorkerWebSettingsCompat.getRequestedWithHeaderAllowList
    /**
     * @deprecated API has been disabled since the XRW origin trial ended.
     */
    @Deprecated
    public static final String REQUESTED_WITH_HEADER_ALLOW_LIST =
            "REQUESTED_WITH_HEADER_ALLOW_LIST";

    // WebViewCompat.getVariationsHeader
    public static final String GET_VARIATIONS_HEADER = "GET_VARIATIONS_HEADER";

    // WebSettingsCompat.setEnterpriseAuthenticationAppLinkPolicyEnabled
    // WebSettingsCompat.getEnterpriseAuthenticationAppLinkPolicyEnabled
    public static final String ENTERPRISE_AUTHENTICATION_APP_LINK_POLICY =
            "ENTERPRISE_AUTHENTICATION_APP_LINK_POLICY";

    // CookieManagerCompat.getCookieInfo
    public static final String GET_COOKIE_INFO = "GET_COOKIE_INFO";

    // DropDataContentProvider.onCreate
    // DropDataContentProvider.getStreamTypes
    // DropDataContentProvider.openFile
    // DropDataContentProvider.query
    // DropDataContentProvider.getType
    // DropDataContentProvider.cache
    // DropDataContentProvider.setClearCachedDataIntervalMs
    // DropDataContentProvider.onDragEnd
    // DropDataContentProvider.call
    public static final String IMAGE_DRAG_DROP = "IMAGE_DRAG_DROP";

    // ProfileStore.getInstance
    // ProfileStore.getOrCreateProfile
    // ProfileStore.getProfile
    // ProfileStore.getAllProfileNames
    // ProfileStore.deleteProfile
    // Profile.getName
    // Profile.getCookieManager
    // Profile.getWebStorage
    // Profile.getGeolocationPermissions
    // Profile.getServiceWorkerController
    public static final String MULTI_PROFILE = "MULTI_PROFILE";

    // WebSettingsCompat.enableRestrictSensitiveWebContent
    @Deprecated
    public static final String RESTRICT_SENSITIVE_WEB_CONTENT = "RESTRICT_SENSITIVE_WEB_CONTENT";

    // WebSettingsCompat.setUserAgentMetadataFromMap
    // WebSettingsCompat.getUserAgentMetadataMap
    public static final String USER_AGENT_METADATA = "USER_AGENT_METADATA";

    // UserAgentMetadata.Builder.setFormFactors
    // UserAgentMetadata.getFormFactors
    public static final String USER_AGENT_METADATA_FORM_FACTORS =
            "USER_AGENT_METADATA_FORM_FACTORS";

    // WebSettingsCompat.setAttributionBehavior
    // WebSettingsCompat.getAttributionBehavior
    @Deprecated public static final String ATTRIBUTION_BEHAVIOR = "ATTRIBUTION_BEHAVIOR";

    // WebSettingsCompat.setWebViewMediaIntegrityApiStatus
    // WebSettingsCompat.getWebViewMediaIntegrityApiDefaultStatus
    // WebSettingsCompat.getWebViewMediaIntegrityApiOverrideRules
    public static final String WEBVIEW_MEDIA_INTEGRITY_API_STATUS = "WEBVIEW_INTEGRITY_API_STATUS";

    // WebViewCompat.setAudioMuted
    // WebViewCompat.isAudioMuted
    public static final String MUTE_AUDIO = "MUTE_AUDIO";

    // WebSettingsCompat.setSpeculativeLoadingStatus
    // WebSettingsCompat.getSpeculativeLoadingStatus
    public static final String SPECULATIVE_LOADING = "SPECULATIVE_LOADING";

    // WebSettingsCompat.setBackForwardCacheEnabled
    // WebSettingsCompat.getBackForwardCacheEnabled
    public static final String BACK_FORWARD_CACHE = "BACK_FORWARD_CACHE";

    // Profile.prefetchUrl
    // Profile.clearPrefetch
    public static final String PREFETCH_WITH_URL = "PREFETCH_URL_V5";

    // Profile.getMaxPrefetches
    // Profile.getPrefetchTtlSeconds
    // Profile.setMaxPrefetches
    // Profile.setPrefetchTtlSeconds
    // Profile.clearMaxPrefetches
    // Profile.clearPrefetchTtl
    public static final String PREFETCH_CACHE = "PREFETCH_CACHE_V1";

    // PrefetchOperationCallbackBoundaryInterface.onResult
    public static final String PREFETCH_WITH_CALLBACK_RESULT_V1 =
            "PREFETCH_WITH_CALLBACK_RESULT_V1";

    // Profile.getMaxPrerenders
    // Profile.setMaxPrerenders
    // Profile.clearMaxPrerenders
    public static final String SET_MAX_PRERENDERS = "SET_MAX_PRERENDERS_V1";

    // WebviewCompat.setDefaultTrafficStatsTag
    // WebviewCompat.setDefaultTrafficStatsUid
    public static final String DEFAULT_TRAFFICSTATS_TAGGING = "DEFAULT_TRAFFICSTATS_TAGGING";

    // WebViewCompat.startUpWebView
    public static final String ASYNC_WEBVIEW_STARTUP = "ASYNC_WEBVIEW_STARTUP";
    // WebViewStartUpResult.getAsyncStartUpLocations
    public static final String ASYNC_WEBVIEW_STARTUP_ASYNC_STARTUP_LOCATIONS =
            "ASYNC_WEBVIEW_STARTUP_ASYNC_STARTUP_LOCATIONS";

    // WebViewCompat.startUpWebView
    // WebViewStartUpResult.getAsyncStartUpLocations
    public static final String ASYNC_WEBVIEW_STARTUP_V2 = "ASYNC_WEBVIEW_STARTUP_V2";

    // WebViewCompat.prerenderUrl
    // WebViewCompat.clearPrerender
    public static final String PRERENDER_WITH_URL = "PRERENDER_URL_V3";

    // WebStorageCompat.deleteBrowsingData
    // WebStorageCompat.deleteBrowsingDataForSite
    public static final String WEB_STORAGE_DELETE_BROWSING_DATA =
            "WEB_STORAGE_DELETE_BROWSING_DATA";

    // Profile.setSpeculativeLoadingConfig
    public static final String SPECULATIVE_LOADING_CONFIG = "SPECULATIVE_LOADING_CONFIG_V2";

    // WebViewCompat.saveState
    public static final String SAVE_STATE = "SAVE_STATE";

    // WebViewCompat.serializeState
    // WebViewCompat.restoreState(WebView, byte[])
    public static final String SERIALIZE_STATE = "SERIALIZE_STATE";

    // Navigation & navigation client set/getter and callbacks:
    //
    // WebView.getWebViewNavigation
    // WebView.getWebViewNavigationClient
    // WebView.setWebViewNavigationClient
    //
    // WebViewNavigationClient.onNavigationStarted()
    // WebViewNavigationClient.onNavigationRedirected()
    // WebViewNavigationClient.onNavigationCompleted()
    // WebViewNavigationClient.onPageDeleted()
    // WebViewNavigationClient.onPageLoadEventFired()
    // WebViewNavigationClient.onPageDOMContentLoadedEventFired()
    // WebViewNavigationClient.onFirstContentfulPaint()
    //
    // WebViewNavigation.getUrl()
    // WebViewNavigation.isPageInitiated()
    // WebViewNavigation.isSameDocument()
    // WebViewNavigation.isReload()
    // WebViewNavigation.isHistory()
    // WebViewNavigation.isRestore()
    // WebViewNavigation.isBack()
    // WebViewNavigation.isForward()
    // WebViewNavigation.hasCommitted()
    // WebViewNavigation.didCommitErrorPage()
    // WebViewNavigation.getStatusCode()
    public static final String WEB_VIEW_NAVIGATION_CLIENT_BASIC_USAGE =
            "WEB_VIEW_NAVIGATION_CLIENT_BASIC_USAGE";

    // WebView.addWebViewNavigationListener
    // WebView.removeWebViewNavigationListener
    //
    // WebViewNavigationListener.onNavigationStarted()
    // WebViewNavigationListener.onNavigationRedirected()
    // WebViewNavigationListener.onNavigationCompleted()
    // WebViewNavigationListener.onPageDeleted()
    // WebViewNavigationListener.onPageLoadEventFired()
    // WebViewNavigationListener.onPageDOMContentLoadedEventFired()
    // WebViewNavigationListener.onFirstContentfulPaint()
    public static final String WEB_VIEW_NAVIGATION_LISTENER_V1 = "WEB_VIEW_NAVIGATION_LISTENER_V1";

    // WebViewNavigationListener.onFirstContentfulPaintMillis
    // WebViewNavigationListener.onLargestContentfulPaintMillis
    // WebViewNavigationListener.onPerformanceMarkMillis
    public static final String WEB_VIEW_NAVIGATION_LISTENER_V2 = "WEB_VIEW_NAVIGATION_LISTENER_V2";

    // WebViewNavigationListener.onNavigationCompleted() firing on non-committed
    // navigations
    public static final String ON_NAVIGATION_COMPLETED_NON_COMMITTED =
            "ON_NAVIGATION_COMPLETED_NON_COMMITTED";

    // Navigation.getPage() will return a non-null Page for all committed
    // navigations, including same-document-navigations.
    public static final String COMMITTED_NAVIGATION_GET_PAGE_NON_NULL =
            "COMMITTED_NAVIGATION_GET_PAGE_NON_NULL";

    // WebViewNavigationListener.onNavigationVisible()
    public static final String WEB_VIEW_NAVIGATION_LISTENER_NAVIGATION_VISIBLE =
            "WEB_VIEW_NAVIGATION_LISTENER_NAVIGATION_VISIBLE";

    // SupportLibWebViewChromium weakly reference WebView
    public static final String PROVIDER_WEAKLY_REF_WEBVIEW = "PROVIDER_WEAKLY_REF_WEBVIEW";

    // WebSettingsCompat#setPaymentRequestEnabled
    // WebSettingsCompat#getPaymentRequestEnabled
    // WebSettingsCompat#setHasEnrolledInstrumentEnabled
    // WebSettingsCompat#getHasEnrolledInstrumentEnabled
    public static final String PAYMENT_REQUEST = "PAYMENT_REQUEST";

    // WebViewBuilder.build
    public static final String WEBVIEW_BUILDER = "WEBVIEW_BUILDER_V1";

    // WebSettingsCompat.setIncludeCookiesOnIntercept
    // WebSettingsCompat.getIncludeCookiesOnIntercept
    // ServiceWorkerWebSettingsCompat.setIncludeCookiesOnIntercept
    // ServiceWorkerWebSettingsCompat.getIncludeCookiesOnIntercept
    // WebResourceResponseCompat.setCookieHeaderValues
    public static final String COOKIE_INTERCEPT = "COOKIE_INTERCEPT";

    // Profile.warmUpRendererProcess
    public static final String WARM_UP_RENDERER_PROCESS = "WARM_UP_RENDERER_PROCESS";

    // Profile.setExtraHeaderForOrigins
    // Profile.hasExtraHeaderForOrigins
    // Profile.clearExtraHeaderForOrigins(String)
    // Profile.clearAllExtraHeadersForOrigins
    /**
     * @deprecated to be replaced by {@link #CUSTOM_REQUEST_HEADERS}
     */
    @Deprecated public static final String EXTRA_HEADER_FOR_ORIGINS = "EXTRA_HEADER_FOR_ORIGINS";

    // WebSettingsCompat.setBackForwardCacheSettings
    // WebSettingsCompat.getBackForwardCacheSettings
    public static final String BACK_FORWARD_CACHE_SETTINGS = "BACK_FORWARD_CACHE_SETTINGS";

    // WebSettingsCompat.getBackForwardCacheSettings
    // BackForwardCacheSettings.setTimeoutInSec
    // BackForwardCacheSettings.setMaxPagesInCache
    // BackForwardCacheSettings.getTimeoutInSec
    // BackForwardCacheSettings.getMaxPagesInCache
    // V2 was deleted as it didn't get released and we made a major type change in V3.
    public static final String BACK_FORWARD_CACHE_SETTINGS_V3 = "BACK_FORWARD_CACHE_SETTINGS_V3";

    // BackForwardCacheSettings.setKeepForwardEntries
    // BackForwardCacheSettings.getKeepForwardEntries
    public static final String BACK_FORWARD_CACHE_SETTINGS_V4 = "BACK_FORWARD_CACHE_SETTINGS_V4";

    // Profile.preconnect
    public static final String PRECONNECT = "PRECONNECT";

    // Profile.enqueuePreconnect
    public static final String ENQUEUE_PRECONNECT = "ENQUEUE_PRECONNECT";

    // WebSettingsCompat#setHyperlinkContextMenuItems
    public static final String HYPERLINK_CONTEXT_MENU_ITEMS = "HYPERLINK_CONTEXT_MENU_ITEMS";

    // Profile.addCustomHeader
    // Profile.clearAllCustomHeaders
    // Profile.clearCustomHeader
    // Profile.getCustomHeaders
    // Profile.hasCustomHeader
    public static final String CUSTOM_REQUEST_HEADERS = "CUSTOM_REQUEST_HEADERS";

    // Profile.addQuicHints
    public static final String ADD_QUIC_HINTS_V1 = "ADD_QUIC_HINTS_V1";
    public static final String ADD_QUIC_HINTS_WILDCARDS = "ADD_QUIC_HINTS_WILDCARDS";

    // JsReplyProxy.executeJavaScript
    // WebViewCompat.addJavaScriptOnEvent
    // WebViewCompat.removeJavaScriptOnEvent
    // WebViewCompat.addWebMessageListener with world
    // WebViewCompat.removeWebMessageListener with world
    // WebViewCompat.getJavaScriptWorld
    public static final String JS_INJECTION_IN_FRAME_AND_WORLD = "JS_INJECTION_IN_FRAME_AND_WORLD";

    // WebViewBuilder.applyTo
    public static final String WEBVIEW_BUILDER_V2 = "WEBVIEW_BUILDER_V2";

    // Page.getUrl
    public static final String PAGE_GET_URL = "PAGE_GET_URL";

    // Navigation.getWebResourceError
    public static final String NAVIGATION_GET_WEB_RESOURCE_ERROR =
            "NAVIGATION_GET_WEB_RESOURCE_ERROR";

    // WebViewCompat.navigate
    public static final String WEBVIEW_NAVIGATE_V1 = "WEBVIEW_NAVIGATE_V1";

    // WebViewCompat.navigate
    // Prefetch queue is drained prior to loading the URL in the WebView Navigate method.
    public static final String WEBVIEW_NAVIGATE_DRAIN_PREFETCH = "WEBVIEW_NAVIGATE_DRAIN_PREFETCH";

    // NavigationParameters.Builder#setReferrer
    // NavigationParametersBoundaryInterface.getReferrer
    public static final String WEBVIEW_NAVIGATE_REFERRER = "WEBVIEW_NAVIGATE_REFERRER";

    // WebSettingsCompat.setDownloadFaviconsEnabled
    // WebSettingsCompat.getDownloadFaviconsEnabled
    public static final String DOWNLOAD_FAVICONS_ENABLED = "DOWNLOAD_FAVICONS_ENABLED";

    // Profile.getHttpCache
    // HttpCache.getDefaultQuotaBytes
    // HttpCache.isUsingDefaultQuota
    // HttpCache.useDefaultQuota
    // HttpCache.getQuotaBytes
    // HttpCache.setQuotaBytes
    public static final String HTTP_CACHE_MANAGER = "HTTP_CACHE_MANAGER";

    // Profile.setCrossOriginIsolatedAllowList
    // Profile.getCrossOriginIsolatedAllowList
    public static final String CROSS_ORIGIN_ISOLATED_ALLOW_LIST =
            "CROSS_ORIGIN_ISOLATED_ALLOW_LIST";

    // Profile.configureIsolatedSites
    // Profile.canConfigureIsolatedSites
    public static final String PROFILE_SELECTED_SITE_ISOLATION_V1 =
            "PROFILE_SELECTED_SITE_ISOLATION_V1";

    // NavigationState.getResponseHeaders
    //
    // WebViewNavigationListener.onNavigationRedirected(WebViewNavigationState,
    // NavigationRedirectParameters)
    //
    // NavigationRedirectParameters.getResponseHeaders
    //
    // NavigationRedirectParameters.getStatusCode
    public static final String NAVIGATION_GET_RESPONSE_HEADERS = "NAVIGATION_GET_RESPONSE_HEADERS";

    // WebViewNavigationState.getNavigationStartUptimeMillis
    public static final String NAVIGATION_GET_NAVIGATION_START_UPTIME_MILLIS =
            "NAVIGATION_GET_NAVIGATION_START_UPTIME_MILLIS";

    // WebViewCompat.createSharedArrayBuffer
    // WebMessagePayload.getAsSharedArrayBuffer
    public static final String WEB_MESSAGE_SHARED_ARRAY_BUFFER = "WEB_MESSAGE_SHARED_ARRAY_BUFFER";

    // WebChromeClientCompat.onReceivedThemeColor
    public static final String THEME_COLOR_CALLBACK = "THEME_COLOR_CALLBACK";

    // WebChromeClientCompat.onViewportFitChanged
    public static final String VIEWPORT_FIT_CALLBACK = "VIEWPORT_FIT_CALLBACK";

    // WebViewNavigationListener.onNavigationStarted(WebViewNavigationState)
    // WebViewNavigationListener.onNavigationRedirected(WebViewNavigationState)
    // WebViewNavigationListener.onNavigationCompleted(WebViewNavigationState)
    // WebViewNavigationListener.onPageDeleted(WebViewPageState)
    // WebViewNavigationListener.onPageLoadEventFired(WebViewPageState)
    // WebViewNavigationListener.onPageDOMContentLoadedEventFired(WebViewPageState)
    // WebViewNavigationListener.onFirstContentfulPaintMillis(WebViewPageState)
    // WebViewNavigationListener.onLargestContentfulPaintMillis(WebViewPageState)
    // WebViewNavigationListener.onPerformanceMarkMillis(WebViewPageState)
    //
    // Navigation.snapshotState
    // Page.snapshotState
    public static final String NAVIGATION_LISTENER_NAVIGATION_STATE =
            "NAVIGATION_LISTENER_NAVIGATION_STATE";

    // WebViewCompat.addHeaderInterceptor
    // Profile.addHeaderInterceptor
    public static final String HEADER_INTERCEPTOR = "HEADER_INTERCEPTOR";

    // WebViewCompat.setGoogleAccountsCallback
    // WebViewCompat.clearGoogleAccountsCallback
    public static final String GOOGLE_ACCOUNTS_CALLBACK = "GOOGLE_ACCOUNTS_CALLBACK_V1";

    // WebSettingsCompat.setWebGraphicsEnabled
    // WebSettingsCompat.isWebGraphicsEnabled
    public static final String WEB_GRAPHICS_ENABLED = "WEB_GRAPHICS_ENABLED";

    // WebGPU.getWGPUProcGetProcAddress
    public static final String WEBGPU = "WEBGPU";

    // WebViewCompat.setDownloadHandler
    // WebViewCompat.clearDownloadHandler
    // DownloadHandler.onDownloadRequested
    // WebDownload.getUrl
    // WebDownload.getMimeType
    // WebDownload.getContentLength
    // WebDownload.getSuggestedFilename
    // WebDownload.isExplicitDownload
    // WebDownload.isForMainFrame
    // WebDownload.hasGesture
    // WebDownload.saveTo
    // WebDownload.cancel
    public static final String DOWNLOAD_HANDLER = "DOWNLOAD_HANDLER";

    // Page.getCanonicalUrl
    public static final String PAGE_GET_CANONICAL_URL = "PAGE_GET_CANONICAL_URL";

    // WebStorageCompat.deleteBrowsingData(WebStorage, DeleteBrowsingDataOptions, ...)
    // WebStorageCompat.getBrowsingDataSites
    public static final String WEB_STORAGE_SELECTIVE_BROWSING_DATA_CLEARING =
            "WEB_STORAGE_SELECTIVE_BROWSING_DATA_CLEARING";

    // WebViewCompat.setInset
    public static final String INSET_V1 = "INSET_V1";

    // WebSettingsCompat.setWebSearchHandledByApp
    // WebSettingsCompat.isWebSearchHandledByApp
    public static final String WEB_SEARCH_HANDLED_BY_APP = "WEB_SEARCH_HANDLED_BY_APP";

    // WebChromeClientCompat.onRequestScreenOrientationLock
    // WebChromeClientCompat.onRequestScreenOrientationUnlock
    public static final String SCREEN_ORIENTATION_LOCK = "SCREEN_ORIENTATION_LOCK";

    // DownloadHandler.onDangerousDownloadRequested
    public static final String DANGEROUS_DOWNLOAD_HANDLER = "DANGEROUS_DOWNLOAD_HANDLER";

    // SiteIsolationPolicy.getSiteIsolationMode
    // SiteIsolationPolicy.getIsolatedSites
    // SiteIsolationPolicy.Builder.setSiteIsolationMode
    // SiteIsolationPolicy.Builder.setIsolatedSites
    // SiteIsolationPolicy.Builder.build
    // Profile.canConfigureSiteIsolationPolicy
    // Profile.configureSiteIsolationPolicy
    public static final String SITE_ISOLATION_POLICY = "SITE_ISOLATION_POLICY";
}
