// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.support_lib_glue;

import android.content.Context;
import android.net.Uri;
import android.system.ErrnoException;
import android.webkit.ValueCallback;
import android.webkit.WebView;

import androidx.annotation.GuardedBy;
import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import com.android.webview.chromium.CallbackConverter;
import com.android.webview.chromium.ProfileStore;
import com.android.webview.chromium.SharedStatics;
import com.android.webview.chromium.SharedTracingControllerAdapter;
import com.android.webview.chromium.WebViewChromiumAwInit;
import com.android.webview.chromium.WebkitToSharedGlueConverter;

import org.chromium.android_webview.AwDawnLoader;
import org.chromium.android_webview.AwServiceWorkerController;
import org.chromium.android_webview.AwTracingController;
import org.chromium.android_webview.AwWebContent;
import org.chromium.android_webview.StartupCallSite;
import org.chromium.android_webview.StartupDiagnostics;
import org.chromium.android_webview.StartupTasksRunner;
import org.chromium.android_webview.common.AwFeatures;
import org.chromium.android_webview.common.WebViewCachedFlags;
import org.chromium.base.TraceEvent;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.SharedArrayBuffer;
import org.chromium.support_lib_boundary.StaticsBoundaryInterface;
import org.chromium.support_lib_boundary.WebViewProviderFactoryBoundaryInterface;
import org.chromium.support_lib_boundary.WebViewStartUpCallbackBoundaryInterface;
import org.chromium.support_lib_boundary.WebViewStartUpConfigBoundaryInterface;
import org.chromium.support_lib_boundary.util.BoundaryInterfaceReflectionUtil;
import org.chromium.support_lib_boundary.util.Features;
import org.chromium.support_lib_boundary.web.WebContentConfig;
import org.chromium.support_lib_boundary.web.WebProviderFactoryBoundaryInterface;
import org.chromium.support_lib_boundary.web.WebSurfaceEvent;
import org.chromium.support_lib_boundary.web.util.WebFeatures;
import org.chromium.support_lib_glue.WebApiCallLogger.WebApiCall;
import org.chromium.support_lib_glue.WebApiCallLogger.WebComposeApiCall;

import java.lang.reflect.InvocationHandler;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.BiConsumer;
import java.util.function.Consumer;

/** Support library glue version of WebViewChromiumFactoryProvider. */
public class SupportLibWebViewChromiumFactory
        implements WebViewProviderFactoryBoundaryInterface, WebProviderFactoryBoundaryInterface {
    // SupportLibWebkitToCompatConverterAdapter
    private final InvocationHandler mCompatConverterAdapter;
    private final WebViewChromiumAwInit mAwInit;
    private static final String[] sWebViewSupportedFeatures =
            new String[] {
                Features.VISUAL_STATE_CALLBACK,
                Features.OFF_SCREEN_PRERASTER,
                Features.SAFE_BROWSING_ENABLE,
                Features.DISABLED_ACTION_MODE_MENU_ITEMS,
                Features.START_SAFE_BROWSING,
                Features.SAFE_BROWSING_ALLOWLIST,
                Features.SAFE_BROWSING_WHITELIST,
                Features.SAFE_BROWSING_PRIVACY_POLICY_URL,
                Features.SERVICE_WORKER_BASIC_USAGE,
                Features.SERVICE_WORKER_CACHE_MODE,
                Features.SERVICE_WORKER_CONTENT_ACCESS,
                Features.SERVICE_WORKER_FILE_ACCESS,
                Features.SERVICE_WORKER_BLOCK_NETWORK_LOADS,
                Features.SERVICE_WORKER_SHOULD_INTERCEPT_REQUEST,
                Features.RECEIVE_WEB_RESOURCE_ERROR,
                Features.RECEIVE_HTTP_ERROR,
                Features.SAFE_BROWSING_HIT,
                Features.SHOULD_OVERRIDE_WITH_REDIRECTS,
                Features.WEB_RESOURCE_REQUEST_IS_REDIRECT,
                Features.WEB_RESOURCE_ERROR_GET_DESCRIPTION,
                Features.WEB_RESOURCE_ERROR_GET_CODE,
                Features.SAFE_BROWSING_RESPONSE_BACK_TO_SAFETY,
                Features.SAFE_BROWSING_RESPONSE_PROCEED,
                Features.SAFE_BROWSING_RESPONSE_SHOW_INTERSTITIAL,
                Features.WEB_MESSAGE_PORT_POST_MESSAGE,
                Features.WEB_MESSAGE_PORT_CLOSE,
                Features.WEB_MESSAGE_PORT_SET_MESSAGE_CALLBACK,
                Features.CREATE_WEB_MESSAGE_CHANNEL,
                Features.POST_WEB_MESSAGE,
                Features.WEB_MESSAGE_CALLBACK_ON_MESSAGE,
                Features.GET_WEB_VIEW_CLIENT,
                Features.GET_WEB_CHROME_CLIENT,
                Features.PROXY_OVERRIDE,
                Features.SUPPRESS_ERROR_PAGE + Features.DEV_SUFFIX,
                Features.GET_WEB_VIEW_RENDERER,
                Features.WEB_VIEW_RENDERER_TERMINATE,
                Features.TRACING_CONTROLLER_BASIC_USAGE,
                Features.WEB_VIEW_RENDERER_CLIENT_BASIC_USAGE,
                Features.MULTI_PROCESS_QUERY,
                Features.FORCE_DARK,
                Features.FORCE_DARK_BEHAVIOR,
                Features.WEB_MESSAGE_LISTENER,
                Features.DOCUMENT_START_SCRIPT,
                Features.PROXY_OVERRIDE_REVERSE_BYPASS,
                Features.GET_VARIATIONS_HEADER,
                Features.ALGORITHMIC_DARKENING,
                Features.ENTERPRISE_AUTHENTICATION_APP_LINK_POLICY,
                Features.GET_COOKIE_INFO,
                Features.WEB_MESSAGE_ARRAY_BUFFER,
                Features.IMAGE_DRAG_DROP,
                Features.USER_AGENT_METADATA,
                Features.USER_AGENT_METADATA_FORM_FACTORS,
                Features.MULTI_PROFILE,
                Features.WEBVIEW_MEDIA_INTEGRITY_API_STATUS,
                Features.MUTE_AUDIO,
                Features.WEB_AUTHENTICATION,
                Features.SPECULATIVE_LOADING,
                Features.BACK_FORWARD_CACHE,
                Features.PREFETCH_WITH_URL,
                Features.PREFETCH_WITH_CALLBACK_RESULT_V1,
                Features.PREFETCH_CACHE,
                Features.SET_MAX_PRERENDERS,
                Features.DEFAULT_TRAFFICSTATS_TAGGING,
                Features.ASYNC_WEBVIEW_STARTUP,
                Features.PRERENDER_WITH_URL,
                Features.WEB_STORAGE_DELETE_BROWSING_DATA,
                Features.SPECULATIVE_LOADING_CONFIG,
                Features.SAVE_STATE,
                Features.WEB_VIEW_NAVIGATION_CLIENT_BASIC_USAGE,
                Features.PROVIDER_WEAKLY_REF_WEBVIEW,
                Features.PAYMENT_REQUEST,
                Features.WEBVIEW_BUILDER,
                Features.COOKIE_INTERCEPT,
                Features.WARM_UP_RENDERER_PROCESS,
                Features.EXTRA_HEADER_FOR_ORIGINS,
                Features.BACK_FORWARD_CACHE_SETTINGS,
                Features.PRECONNECT,
                Features.HYPERLINK_CONTEXT_MENU_ITEMS + Features.DEV_SUFFIX,
                Features.ASYNC_WEBVIEW_STARTUP_ASYNC_STARTUP_LOCATIONS,
                Features.CUSTOM_REQUEST_HEADERS,
                Features.ASYNC_WEBVIEW_STARTUP_V2,
                Features.WEB_VIEW_NAVIGATION_LISTENER_V1,
                Features.ADD_QUIC_HINTS_V1,
                Features.ON_NAVIGATION_COMPLETED_NON_COMMITTED,
                Features.COMMITTED_NAVIGATION_GET_PAGE_NON_NULL,
                Features.WEB_VIEW_NAVIGATION_LISTENER_V2,
                Features.WEBVIEW_BUILDER_V2,
                Features.BACK_FORWARD_CACHE_SETTINGS_V3,
                Features.PAGE_GET_URL,
                Features.JS_INJECTION_IN_FRAME_AND_WORLD,
                Features.NAVIGATION_GET_WEB_RESOURCE_ERROR,
                Features.BACK_FORWARD_CACHE_SETTINGS_V4,
                Features.WEBVIEW_NAVIGATE_V1,
                Features.DOWNLOAD_FAVICONS_ENABLED,
                Features.HTTP_CACHE_MANAGER,
                Features.WEB_VIEW_NAVIGATION_LISTENER_NAVIGATION_VISIBLE,
                Features.NAVIGATION_GET_RESPONSE_HEADERS,
                WebFeatures.WEB_CONTENT,
                Features.WEBVIEW_NAVIGATE_DRAIN_PREFETCH,
                Features.NAVIGATION_GET_NAVIGATION_START_UPTIME_MILLIS,
                Features.WEB_MESSAGE_SHARED_ARRAY_BUFFER,
                WebFeatures.WEB_SURFACE,
                Features.ADD_QUIC_HINTS_WILDCARDS,
                Features.THEME_COLOR_CALLBACK + Features.DEV_SUFFIX,
                Features.VIEWPORT_FIT_CALLBACK + Features.DEV_SUFFIX,
                Features.NAVIGATION_LISTENER_NAVIGATION_STATE,
                Features.HEADER_INTERCEPTOR,
                Features.GOOGLE_ACCOUNTS_CALLBACK,
                Features.PROFILE_SELECTED_SITE_ISOLATION_V1,
                Features.WEBGPU + Features.DEV_SUFFIX,
                WebFeatures.WEB_CONTENT_V2,
                Features.SERIALIZE_STATE,
                Features.WEBVIEW_NAVIGATE_REFERRER,
                Features.DOWNLOAD_HANDLER,
                Features.PAGE_GET_CANONICAL_URL,
                Features.WEB_STORAGE_SELECTIVE_BROWSING_DATA_CLEARING,
                Features.INSET_V1,
                Features.WEB_SEARCH_HANDLED_BY_APP,
                WebFeatures.WEB_SURFACE_ASYNC_SCROLLING + WebFeatures.DEV_SUFFIX,
                Features.SCREEN_ORIENTATION_LOCK,
                Features.DANGEROUS_DOWNLOAD_HANDLER + Features.DEV_SUFFIX,
                Features.SITE_ISOLATION_POLICY + Features.DEV_SUFFIX,
                // Add new features above. New features must include `+ Features.DEV_SUFFIX`
                // when they're initially added (this can be removed in a future CL). The one
                // exception is when adding a new method to an interface that extends from
                // FeatureFlagHolderBoundaryInterface - these may be added without the suffix.
                // For more information, see:
                // https://android.googlesource.com/platform/frameworks/support/+/androidx-main/webkit/webkit/CONTRIBUTING.md#feature-checking-callback-interfaces
                //
                // The final feature should have a trailing comma for cleaner diffs.
            };

    // ENQUEUE_PRECONNECT schedules a preconnect task to run asynchronously once native Chromium
    // startup completes. To invoke enqueuePreconnect(), an app must first obtain a Profile via
    // ProfileStore. If WEBVIEW_PROFILE_STORE_NOT_TRIGGER_STARTUP is disabled, accessing the
    // ProfileStore or Profile synchronously triggers Chromium startup. In that case,
    // enqueuePreconnect() would be redundant as native init has already occurred. Thus, its
    // availability is conditioned on the Lazy Profile flag.
    private static final Map<String, String> sWebViewSupportedFeaturesWithCachedFlagConditions =
            Map.of(
                    Features.ENQUEUE_PRECONNECT,
                    AwFeatures.WEBVIEW_PROFILE_STORE_NOT_TRIGGER_STARTUP,
                    Features.CROSS_ORIGIN_ISOLATED_ALLOW_LIST,
                    AwFeatures.WEBVIEW_CROSS_ORIGIN_ALLOWLIST_API,
                    Features.WEB_GRAPHICS_ENABLED + Features.DEV_SUFFIX,
                    AwFeatures.WEBVIEW_WEB_GRAPHICS_SWITCH_ENABLED);

    // mAwInit.getLazyInitLock() guards access to fields that are lazily initialized.
    // This lock is shared across WebViewChromiumAwInit, WebViewChromiumFactoryProvider,
    // and SupportLibWebViewChromiumFactory. Sharing a single global lock instead of using
    // local locks (e.g. synchronized(this)) prevents lock inversion deadlocks when lazy
    // initializations cross the boundaries of these glue layers
    @GuardedBy("mAwInit.getLazyInitLock()")
    private String[] mSupportedFeaturesCache;

    // These values are persisted to logs. Entries should not be renumbered and
    // numeric values should never be reused.
    // LINT.IfChange(ApiCall)

    @IntDef({
        ApiCall.ADD_WEB_MESSAGE_LISTENER,
        ApiCall.CLEAR_PROXY_OVERRIDE,
        ApiCall.GET_PROXY_CONTROLLER,
        ApiCall.GET_SAFE_BROWSING_PRIVACY_POLICY_URL,
        ApiCall.GET_SERVICE_WORKER_CONTROLLER,
        ApiCall.GET_SERVICE_WORKER_WEB_SETTINGS,
        ApiCall.GET_TRACING_CONTROLLER,
        ApiCall.GET_WEBCHROME_CLIENT,
        ApiCall.GET_WEBVIEW_CLIENT,
        ApiCall.GET_WEBVIEW_RENDERER,
        ApiCall.GET_WEBVIEW_RENDERER_CLIENT,
        ApiCall.INIT_SAFE_BROWSING,
        ApiCall.INSERT_VISUAL_STATE_CALLBACK,
        ApiCall.IS_MULTI_PROCESS_ENABLED,
        ApiCall.JS_REPLY_POST_MESSAGE,
        ApiCall.POST_MESSAGE_TO_MAIN_FRAME,
        ApiCall.REMOVE_WEB_MESSAGE_LISTENER,
        ApiCall.SERVICE_WORKER_SETTINGS_GET_ALLOW_CONTENT_ACCESS,
        ApiCall.SERVICE_WORKER_SETTINGS_GET_ALLOW_FILE_ACCESS,
        ApiCall.SERVICE_WORKER_SETTINGS_GET_BLOCK_NETWORK_LOADS,
        ApiCall.SERVICE_WORKER_SETTINGS_GET_CACHE_MODE,
        ApiCall.SERVICE_WORKER_SETTINGS_SET_ALLOW_CONTENT_ACCESS,
        ApiCall.SERVICE_WORKER_SETTINGS_SET_ALLOW_FILE_ACCESS,
        ApiCall.SERVICE_WORKER_SETTINGS_SET_BLOCK_NETWORK_LOADS,
        ApiCall.SERVICE_WORKER_SETTINGS_SET_CACHE_MODE,
        ApiCall.SET_PROXY_OVERRIDE,
        ApiCall.SET_SAFE_BROWSING_ALLOWLIST_DEPRECATED_NAME,
        ApiCall.SET_SERVICE_WORKER_CLIENT,
        ApiCall.SET_WEBVIEW_RENDERER_CLIENT,
        ApiCall.TRACING_CONTROLLER_IS_TRACING,
        ApiCall.TRACING_CONTROLLER_START,
        ApiCall.TRACING_CONTROLLER_STOP,
        ApiCall.WEB_MESSAGE_GET_DATA,
        ApiCall.WEB_MESSAGE_GET_PORTS,
        ApiCall.WEB_MESSAGE_PORT_CLOSE,
        ApiCall.WEB_MESSAGE_PORT_POST_MESSAGE,
        ApiCall.WEB_MESSAGE_PORT_SET_CALLBACK,
        ApiCall.WEB_MESSAGE_PORT_SET_CALLBACK_WITH_HANDLER,
        ApiCall.WEB_RESOURCE_REQUEST_IS_REDIRECT,
        ApiCall.WEB_SETTINGS_GET_DISABLED_ACTION_MODE_MENU_ITEMS,
        ApiCall.WEB_SETTINGS_GET_FORCE_DARK,
        ApiCall.WEB_SETTINGS_GET_FORCE_DARK_BEHAVIOR,
        ApiCall.WEB_SETTINGS_GET_OFFSCREEN_PRE_RASTER,
        ApiCall.WEB_SETTINGS_GET_SAFE_BROWSING_ENABLED,
        ApiCall.WEB_SETTINGS_GET_WILL_SUPPRESS_ERROR_PAGE,
        ApiCall.WEB_SETTINGS_SET_DISABLED_ACTION_MODE_MENU_ITEMS,
        ApiCall.WEB_SETTINGS_SET_FORCE_DARK,
        ApiCall.WEB_SETTINGS_SET_FORCE_DARK_BEHAVIOR,
        ApiCall.WEB_SETTINGS_SET_OFFSCREEN_PRE_RASTER,
        ApiCall.WEB_SETTINGS_SET_SAFE_BROWSING_ENABLED,
        ApiCall.WEB_SETTINGS_SET_WILL_SUPPRESS_ERROR_PAGE,
        ApiCall.WEBVIEW_RENDERER_TERMINATE,
        ApiCall.ADD_DOCUMENT_START_SCRIPT,
        ApiCall.REMOVE_DOCUMENT_START_SCRIPT,
        ApiCall.SET_SAFE_BROWSING_ALLOWLIST,
        ApiCall.SET_PROXY_OVERRIDE_REVERSE_BYPASS,
        ApiCall.WEB_SETTINGS_SET_REQUESTED_WITH_HEADER_MODE,
        ApiCall.WEB_SETTINGS_GET_REQUESTED_WITH_HEADER_MODE,
        ApiCall.SERVICE_WORKER_SETTINGS_SET_REQUESTED_WITH_HEADER_MODE,
        ApiCall.SERVICE_WORKER_SETTINGS_GET_REQUESTED_WITH_HEADER_MODE,
        ApiCall.GET_VARIATIONS_HEADER,
        ApiCall.WEB_SETTINGS_GET_ENTERPRISE_AUTHENTICATION_APP_LINK_POLICY_ENABLED,
        ApiCall.WEB_SETTINGS_SET_ENTERPRISE_AUTHENTICATION_APP_LINK_POLICY_ENABLED,
        ApiCall.COOKIE_MANAGER_GET_COOKIE_INFO,
        ApiCall.WEB_MESSAGE_GET_MESSAGE_PAYLOAD,
        ApiCall.WEB_MESSAGE_PAYLOAD_GET_TYPE,
        ApiCall.WEB_MESSAGE_PAYLOAD_GET_AS_STRING,
        ApiCall.WEB_MESSAGE_PAYLOAD_GET_AS_ARRAY_BUFFER,
        ApiCall.WEB_SETTINGS_SET_REQUESTED_WITH_HEADER_ORIGIN_ALLOWLIST,
        ApiCall.WEB_SETTINGS_GET_REQUESTED_WITH_HEADER_ORIGIN_ALLOWLIST,
        ApiCall.SERVICE_WORKER_SETTINGS_SET_REQUESTED_WITH_HEADER_ORIGIN_ALLOWLIST,
        ApiCall.SERVICE_WORKER_SETTINGS_GET_REQUESTED_WITH_HEADER_ORIGIN_ALLOWLIST,
        ApiCall.GET_IMAGE_DRAG_DROP_IMPLEMENTATION,
        ApiCall.JS_REPLY_POST_MESSAGE_WITH_PAYLOAD,
        ApiCall.WEB_SETTINGS_SET_USER_AGENT_METADATA,
        ApiCall.WEB_SETTINGS_GET_USER_AGENT_METADATA,
        ApiCall.SERVICE_WORKER_CLIENT_SHOULD_INTERCEPT_REQUEST,
        ApiCall.WEB_SETTINGS_SET_ALGORITHMIC_DARKENING_ALLOWED,
        ApiCall.WEB_SETTINGS_IS_ALGORITHMIC_DARKENING_ALLOWED,
        ApiCall.CREATE_WEB_MESSAGE_CHANNEL,
        ApiCall.CREATE_WEBVIEW,
        ApiCall.GET_STATICS,
        ApiCall.GET_PROFILE_STORE,
        ApiCall.GET_OR_CREATE_PROFILE,
        ApiCall.GET_PROFILE,
        ApiCall.GET_ALL_PROFILE_NAMES,
        ApiCall.DELETE_PROFILE,
        ApiCall.GET_PROFILE_NAME,
        ApiCall.GET_PROFILE_COOKIE_MANAGER,
        ApiCall.GET_PROFILE_WEB_STORAGE,
        ApiCall.GET_PROFILE_GEO_LOCATION_PERMISSIONS,
        ApiCall.GET_PROFILE_SERVICE_WORKER_CONTROLLER,
        ApiCall.SET_WEBVIEW_PROFILE,
        ApiCall.GET_WEBVIEW_PROFILE,
        ApiCall.GET_WEBVIEW_MEDIA_INTEGRITY_API_DEFAULT_STATUS,
        ApiCall.GET_WEBVIEW_MEDIA_INTEGRITY_API_OVERRIDE_RULES,
        ApiCall.SET_WEBVIEW_MEDIA_INTEGRITY_API_STATUS,
        ApiCall.SET_AUDIO_MUTED,
        ApiCall.IS_AUDIO_MUTED,
        ApiCall.WEB_SETTINGS_SET_WEBAUTHN_SUPPORT,
        ApiCall.WEB_SETTINGS_GET_WEBAUTHN_SUPPORT,
        ApiCall.SET_SPECULATIVE_LOADING_STATUS,
        ApiCall.GET_SPECULATIVE_LOADING_STATUS,
        ApiCall.SET_BACK_FORWARD_CACHE_ENABLED,
        ApiCall.GET_BACK_FORWARD_CACHE_ENABLED,
        ApiCall.PREFETCH_URL,
        ApiCall.PREFETCH_URL_WITH_PARAMS,
        ApiCall.CLEAR_PREFETCH,
        ApiCall.CANCEL_PREFETCH,
        ApiCall.SET_DEFAULT_TRAFFICSTATS_TAG,
        ApiCall.SET_DEFAULT_TRAFFICSTATS_UID,
        ApiCall.START_UP_WEBVIEW,
        ApiCall.PRERENDER_URL,
        ApiCall.PRERENDER_URL_WITH_PARAMS,
        ApiCall.WEB_STORAGE_DELETE_BROWSING_DATA,
        ApiCall.WEB_STORAGE_DELETE_BROWSING_DATA_FOR_SITE,
        ApiCall.SET_SPECULATIVE_LOADING_CONFIG,
        ApiCall.SAVE_STATE,
        ApiCall.GET_WEBVIEW_NAVIGATION_CLIENT,
        ApiCall.SET_WEBVIEW_NAVIGATION_CLIENT,
        ApiCall.NAVIGATION_GET_URL,
        ApiCall.NAVIGATION_WAS_INITIATED_BY_PAGE,
        ApiCall.NAVIGATION_IS_SAME_DOCUMENT,
        ApiCall.NAVIGATION_IS_RELOAD,
        ApiCall.NAVIGATION_IS_HISTORY,
        ApiCall.NAVIGATION_IS_RESTORE,
        ApiCall.NAVIGATION_IS_BACK,
        ApiCall.NAVIGATION_IS_FORWARD,
        ApiCall.NAVIGATION_DID_COMMIT,
        ApiCall.NAVIGATION_DID_COMMIT_ERROR_PAGE,
        ApiCall.NAVIGATION_GET_STATUS_CODE,
        ApiCall.CLEAR_ASYNC_SHOULD_INTERCEPT_REQUEST,
        ApiCall.SET_ASYNC_SHOULD_INTERCEPT_REQUEST,
        ApiCall.SERVICE_WORKER_CLEAR_ASYNC_SHOULD_INTERCEPT_REQUEST,
        ApiCall.SERVICE_WORKER_SET_ASYNC_SHOULD_INTERCEPT_REQUEST,
        ApiCall.WEB_RESPONSE_CALLBACK_DO_NOT_INTERCEPT,
        ApiCall.WEB_RESPONSE_CALLBACK_INTERCEPT,
        ApiCall.NAVIGATION_GET_PAGE,
        ApiCall.SET_PAYMENT_REQUEST_ENABLED,
        ApiCall.GET_PAYMENT_REQUEST_ENABLED,
        ApiCall.SET_HAS_ENROLLED_INSTRUMENT_ENABLED,
        ApiCall.GET_HAS_ENROLLED_INSTRUMENT_ENABLED,
        ApiCall.GET_WEBVIEW_BUILDER,
        ApiCall.SET_INCLUDE_COOKIES_ON_INTERCEPT,
        ApiCall.GET_INCLUDE_COOKIES_ON_INTERCEPT,
        ApiCall.SERVICE_WORKER_SET_INCLUDE_COOKIES_ON_INTERCEPT,
        ApiCall.SERVICE_WORKER_GET_INCLUDE_COOKIES_ON_INTERCEPT,
        ApiCall.PROFILE_WARM_UP_RENDERER_PROCESS,
        ApiCall.SET_ORIGIN_MATCHED_HEADER,
        ApiCall.HAS_ORIGIN_MATCHED_HEADER,
        ApiCall.CLEAR_ORIGIN_MATCHED_HEADER,
        ApiCall.CLEAR_ALL_ORIGIN_MATCHED_HEADERS,
        ApiCall.SET_BACK_FORWARD_CACHE_SETTINGS,
        ApiCall.GET_BACK_FORWARD_CACHE_SETTINGS,
        ApiCall.BACK_FORWARD_CACHE_SETTINGS_GET_TIMEOUT_IN_SECONDS,
        ApiCall.BACK_FORWARD_CACHE_SETTINGS_GET_MAX_PAGES_IN_CACHE,
        ApiCall.PRECONNECT,
        ApiCall.SET_HYPERLINK_CONTEXT_MENU_ITEMS,
        ApiCall.ADD_ORIGIN_MATCHED_HEADER,
        ApiCall.GET_ORIGIN_MATCHED_HEADERS,
        ApiCall.SET_RENDERER_LIBRARY_PREFETCH_MODE,
        ApiCall.GET_RENDERER_LIBRARY_PREFETCH_MODE,
        ApiCall.BACK_FORWARD_CACHE_SETTINGS_SET_TIMEOUT_IN_SECONDS,
        ApiCall.BACK_FORWARD_CACHE_SETTINGS_SET_MAX_PAGES_IN_CACHE,
        ApiCall.ADD_NAVIGATION_LISTENER,
        ApiCall.REMOVE_NAVIGATION_LISTENER,
        ApiCall.ADD_QUIC_HINTS,
        ApiCall.PAGE_GET_URL,
        ApiCall.JS_REPLY_EXECUTE_JS,
        ApiCall.NAVIGATION_GET_WEB_RESOURCE_ERROR,
        ApiCall.ADD_JAVA_SCRIPT_ON_EVENT,
        ApiCall.REMOVE_JAVA_SCRIPT_ON_EVENT,
        ApiCall.ADD_WEB_MESSAGE_LISTENER_WITH_WORLD,
        ApiCall.REMOVE_WEB_MESSAGE_LISTENER_WITH_WORLD,
        ApiCall.GET_JAVA_SCRIPT_WORLD,
        ApiCall.SET_MAX_PRERENDERS,
        ApiCall.SET_MAX_PREFETCHES,
        ApiCall.SET_PREFETCH_TTL_SECONDS,
        ApiCall.BACK_FORWARD_CACHE_SETTINGS_GET_KEEP_FORWARD_ENTRIES,
        ApiCall.BACK_FORWARD_CACHE_SETTINGS_SET_KEEP_FORWARD_ENTRIES,
        ApiCall.GET_MAX_PRERENDERS,
        ApiCall.CLEAR_MAX_PREFETCHES,
        ApiCall.CLEAR_PREFETCH_TTL,
        ApiCall.NAVIGATE,
        ApiCall.SET_DOWNLOAD_FAVICONS_ENABLED,
        ApiCall.GET_DOWNLOAD_FAVICONS_ENABLED,
        ApiCall.GET_HTTP_CACHE,
        ApiCall.HTTP_CACHE_GET_DEFAULT_QUOTA_BYTES,
        ApiCall.HTTP_CACHE_IS_USING_DEFAULT_QUOTA,
        ApiCall.HTTP_CACHE_USE_DEFAULT_QUOTA,
        ApiCall.HTTP_CACHE_GET_QUOTA_BYTES,
        ApiCall.HTTP_CACHE_SET_QUOTA_BYTES,
        ApiCall.ENQUEUE_PRECONNECT,
        ApiCall.SET_CROSS_ORIGIN_ISOLATED_ALLOW_LIST,
        ApiCall.GET_CROSS_ORIGIN_ISOLATED_ALLOW_LIST,
        ApiCall.NAVIGATION_GET_RESPONSE_HEADERS,
        ApiCall.NAVIGATION_GET_NAVIGATION_START_UPTIME_MILLIS,
        ApiCall.CREATE_SHARED_ARRAY_BUFFER,
        ApiCall.WEB_MESSAGE_PAYLOAD_GET_AS_SHARED_ARRAY_BUFFER,
        ApiCall.REDIRECT_PARAMETERS_GET_RESPONSE_HEADERS,
        ApiCall.REDIRECT_PARAMETERS_GET_STATUS_CODE,
        ApiCall.NAVIGATION_STATE_GET_URL,
        ApiCall.NAVIGATION_STATE_WAS_INITIATED_BY_PAGE,
        ApiCall.NAVIGATION_STATE_IS_SAME_DOCUMENT,
        ApiCall.NAVIGATION_STATE_IS_RELOAD,
        ApiCall.NAVIGATION_STATE_IS_HISTORY,
        ApiCall.NAVIGATION_STATE_IS_RESTORE,
        ApiCall.NAVIGATION_STATE_IS_BACK,
        ApiCall.NAVIGATION_STATE_IS_FORWARD,
        ApiCall.NAVIGATION_STATE_DID_COMMIT,
        ApiCall.NAVIGATION_STATE_DID_COMMIT_ERROR_PAGE,
        ApiCall.NAVIGATION_STATE_GET_STATUS_CODE,
        ApiCall.NAVIGATION_STATE_GET_NAVIGATION_START_UPTIME_MILLIS,
        ApiCall.NAVIGATION_STATE_GET_PAGE_STATE,
        ApiCall.NAVIGATION_STATE_GET_WEB_RESOURCE_ERROR,
        ApiCall.NAVIGATION_STATE_GET_RESPONSE_HEADERS,
        ApiCall.NAVIGATION_STATE_GET_NAVIGATION,
        ApiCall.PAGE_STATE_GET_URL,
        ApiCall.PAGE_STATE_GET_PAGE,
        ApiCall.NAVIGATION_SNAPSHOT_STATE,
        ApiCall.PAGE_SNAPSHOT_STATE,
        ApiCall.PROFILE_ADD_HEADER_INTERCEPTOR,
        ApiCall.WEBVIEW_ADD_HEADER_INTERCEPTOR,
        ApiCall.SET_GOOGLE_ACCOUNTS_CALLBACK,
        ApiCall.CLEAR_GOOGLE_ACCOUNTS_CALLBACK,
        ApiCall.GOOGLE_ACCOUNTS_EVENT_GET_ACTION_TYPE,
        ApiCall.GOOGLE_ACCOUNTS_EVENT_GET_CONTINUE_URL,
        ApiCall.GOOGLE_ACCOUNTS_EVENT_IS_OUTERMOST_MAIN_FRAME,
        ApiCall.GOOGLE_ACCOUNTS_EVENT_IS_NAVIGATION_REQUEST,
        ApiCall.CONFIGURE_ISOLATED_SITES,
        ApiCall.CAN_CONFIGURE_ISOLATED_SITES,
        ApiCall.SET_WEB_GRAPHICS_ENABLED,
        ApiCall.IS_WEB_GRAPHICS_ENABLED,
        ApiCall.GET_WGPU_PROC_GET_PROC_ADDRESS,
        ApiCall.SERIALIZE_STATE,
        ApiCall.RESTORE_SERIALIZED_STATE,
        ApiCall.SET_DOWNLOAD_HANDLER,
        ApiCall.CLEAR_DOWNLOAD_HANDLER,
        ApiCall.WEB_DOWNLOAD_GET_URL,
        ApiCall.WEB_DOWNLOAD_GET_MIME_TYPE,
        ApiCall.WEB_DOWNLOAD_GET_CONTENT_LENGTH,
        ApiCall.WEB_DOWNLOAD_GET_SUGGESTED_FILENAME,
        ApiCall.WEB_DOWNLOAD_SAVE_TO,
        ApiCall.WEB_DOWNLOAD_CANCEL,
        ApiCall.WEB_DOWNLOAD_IS_EXPLICIT_DOWNLOAD,
        ApiCall.WEB_DOWNLOAD_IS_FOR_MAIN_FRAME,
        ApiCall.WEB_DOWNLOAD_HAS_GESTURE,
        ApiCall.PAGE_GET_CANONICAL_URL,
        ApiCall.WEB_STORAGE_DELETE_BROWSING_DATA_WITH_OPTIONS,
        ApiCall.WEB_STORAGE_GET_BROWSING_DATA_SITES,
        ApiCall.SET_INSET,
        ApiCall.SET_WEB_SEARCH_HANDLED_BY_APP,
        ApiCall.IS_WEB_SEARCH_HANDLED_BY_APP,
        ApiCall.CAN_CONFIGURE_SITE_ISOLATION_POLICY,
        ApiCall.CONFIGURE_SITE_ISOLATION_POLICY,
        // Add new constants above. The final constant should have a trailing comma for cleaner
        // diffs.
        ApiCall.COUNT, // Added to suppress WrongConstant in #recordApiCall
    })
    public @interface ApiCall {
        int ADD_WEB_MESSAGE_LISTENER = 0;
        int CLEAR_PROXY_OVERRIDE = 1;
        int GET_PROXY_CONTROLLER = 2;
        int GET_SAFE_BROWSING_PRIVACY_POLICY_URL = 3;
        int GET_SERVICE_WORKER_CONTROLLER = 4;
        int GET_SERVICE_WORKER_WEB_SETTINGS = 5;
        int GET_TRACING_CONTROLLER = 6;
        int GET_WEBCHROME_CLIENT = 7;
        int GET_WEBVIEW_CLIENT = 8;
        int GET_WEBVIEW_RENDERER = 9;
        int GET_WEBVIEW_RENDERER_CLIENT = 10;
        int INIT_SAFE_BROWSING = 11;
        int INSERT_VISUAL_STATE_CALLBACK = 12;
        int IS_MULTI_PROCESS_ENABLED = 13;
        int JS_REPLY_POST_MESSAGE = 14;
        int POST_MESSAGE_TO_MAIN_FRAME = 15;
        int REMOVE_WEB_MESSAGE_LISTENER = 16;
        int SERVICE_WORKER_SETTINGS_GET_ALLOW_CONTENT_ACCESS = 17;
        int SERVICE_WORKER_SETTINGS_GET_ALLOW_FILE_ACCESS = 18;
        int SERVICE_WORKER_SETTINGS_GET_BLOCK_NETWORK_LOADS = 19;
        int SERVICE_WORKER_SETTINGS_GET_CACHE_MODE = 20;
        int SERVICE_WORKER_SETTINGS_SET_ALLOW_CONTENT_ACCESS = 21;
        int SERVICE_WORKER_SETTINGS_SET_ALLOW_FILE_ACCESS = 22;
        int SERVICE_WORKER_SETTINGS_SET_BLOCK_NETWORK_LOADS = 23;
        int SERVICE_WORKER_SETTINGS_SET_CACHE_MODE = 24;
        int SET_PROXY_OVERRIDE = 25;
        int SET_SAFE_BROWSING_ALLOWLIST_DEPRECATED_NAME = 26;
        int SET_SERVICE_WORKER_CLIENT = 27;
        int SET_WEBVIEW_RENDERER_CLIENT = 28;
        int TRACING_CONTROLLER_IS_TRACING = 29;
        int TRACING_CONTROLLER_START = 30;
        int TRACING_CONTROLLER_STOP = 31;
        int WEB_MESSAGE_GET_DATA = 32;
        int WEB_MESSAGE_GET_PORTS = 33;
        int WEB_MESSAGE_PORT_CLOSE = 34;
        int WEB_MESSAGE_PORT_POST_MESSAGE = 35;
        int WEB_MESSAGE_PORT_SET_CALLBACK = 36;
        int WEB_MESSAGE_PORT_SET_CALLBACK_WITH_HANDLER = 37;
        int WEB_RESOURCE_REQUEST_IS_REDIRECT = 38;
        int WEB_SETTINGS_GET_DISABLED_ACTION_MODE_MENU_ITEMS = 39;
        int WEB_SETTINGS_GET_FORCE_DARK = 40;
        int WEB_SETTINGS_GET_FORCE_DARK_BEHAVIOR = 41;
        int WEB_SETTINGS_GET_OFFSCREEN_PRE_RASTER = 42;
        int WEB_SETTINGS_GET_SAFE_BROWSING_ENABLED = 43;
        int WEB_SETTINGS_GET_WILL_SUPPRESS_ERROR_PAGE = 44;
        int WEB_SETTINGS_SET_DISABLED_ACTION_MODE_MENU_ITEMS = 45;
        int WEB_SETTINGS_SET_FORCE_DARK = 46;
        int WEB_SETTINGS_SET_FORCE_DARK_BEHAVIOR = 47;
        int WEB_SETTINGS_SET_OFFSCREEN_PRE_RASTER = 48;
        int WEB_SETTINGS_SET_SAFE_BROWSING_ENABLED = 49;
        int WEB_SETTINGS_SET_WILL_SUPPRESS_ERROR_PAGE = 50;
        int WEBVIEW_RENDERER_TERMINATE = 51;
        int ADD_DOCUMENT_START_SCRIPT = 52;
        int REMOVE_DOCUMENT_START_SCRIPT = 53;
        int SET_SAFE_BROWSING_ALLOWLIST = 54;
        int SET_PROXY_OVERRIDE_REVERSE_BYPASS = 55;
        @Deprecated int WEB_SETTINGS_SET_REQUESTED_WITH_HEADER_MODE = 56;
        @Deprecated int WEB_SETTINGS_GET_REQUESTED_WITH_HEADER_MODE = 57;
        @Deprecated int SERVICE_WORKER_SETTINGS_SET_REQUESTED_WITH_HEADER_MODE = 58;
        @Deprecated int SERVICE_WORKER_SETTINGS_GET_REQUESTED_WITH_HEADER_MODE = 59;
        int GET_VARIATIONS_HEADER = 60;
        int WEB_SETTINGS_GET_ENTERPRISE_AUTHENTICATION_APP_LINK_POLICY_ENABLED = 61;
        int WEB_SETTINGS_SET_ENTERPRISE_AUTHENTICATION_APP_LINK_POLICY_ENABLED = 62;
        int COOKIE_MANAGER_GET_COOKIE_INFO = 63;
        int WEB_MESSAGE_GET_MESSAGE_PAYLOAD = 64;
        int WEB_MESSAGE_PAYLOAD_GET_TYPE = 65;
        int WEB_MESSAGE_PAYLOAD_GET_AS_STRING = 66;
        int WEB_MESSAGE_PAYLOAD_GET_AS_ARRAY_BUFFER = 67;
        @Deprecated int WEB_SETTINGS_SET_REQUESTED_WITH_HEADER_ORIGIN_ALLOWLIST = 68;
        @Deprecated int WEB_SETTINGS_GET_REQUESTED_WITH_HEADER_ORIGIN_ALLOWLIST = 69;
        @Deprecated int SERVICE_WORKER_SETTINGS_SET_REQUESTED_WITH_HEADER_ORIGIN_ALLOWLIST = 70;
        @Deprecated int SERVICE_WORKER_SETTINGS_GET_REQUESTED_WITH_HEADER_ORIGIN_ALLOWLIST = 71;
        int GET_IMAGE_DRAG_DROP_IMPLEMENTATION = 72;
        @Deprecated int RESTRICT_SENSITIVE_WEB_CONTENT = 73;
        int JS_REPLY_POST_MESSAGE_WITH_PAYLOAD = 74;
        int WEB_SETTINGS_SET_USER_AGENT_METADATA = 75;
        int WEB_SETTINGS_GET_USER_AGENT_METADATA = 76;
        int SERVICE_WORKER_CLIENT_SHOULD_INTERCEPT_REQUEST = 77;
        int WEB_SETTINGS_SET_ALGORITHMIC_DARKENING_ALLOWED = 78;
        int WEB_SETTINGS_IS_ALGORITHMIC_DARKENING_ALLOWED = 79;
        int CREATE_WEB_MESSAGE_CHANNEL = 80;
        int CREATE_WEBVIEW = 81;
        int GET_STATICS = 82;
        int GET_PROFILE_STORE = 83;
        int GET_OR_CREATE_PROFILE = 84;
        int GET_PROFILE = 85;
        int GET_ALL_PROFILE_NAMES = 86;
        int DELETE_PROFILE = 87;
        int GET_PROFILE_NAME = 88;
        int GET_PROFILE_COOKIE_MANAGER = 89;
        int GET_PROFILE_WEB_STORAGE = 90;
        int GET_PROFILE_GEO_LOCATION_PERMISSIONS = 91;
        int GET_PROFILE_SERVICE_WORKER_CONTROLLER = 92;
        int SET_WEBVIEW_PROFILE = 93;
        int GET_WEBVIEW_PROFILE = 94;
        @Deprecated int SET_ATTRIBUTION_BEHAVIOR = 95;
        @Deprecated int GET_ATTRIBUTION_BEHAVIOR = 96;
        int GET_WEBVIEW_MEDIA_INTEGRITY_API_DEFAULT_STATUS = 97;
        int GET_WEBVIEW_MEDIA_INTEGRITY_API_OVERRIDE_RULES = 98;
        int SET_WEBVIEW_MEDIA_INTEGRITY_API_STATUS = 99;
        int SET_AUDIO_MUTED = 100;
        int IS_AUDIO_MUTED = 101;
        int WEB_SETTINGS_SET_WEBAUTHN_SUPPORT = 102;
        int WEB_SETTINGS_GET_WEBAUTHN_SUPPORT = 103;
        int SET_SPECULATIVE_LOADING_STATUS = 104;
        int GET_SPECULATIVE_LOADING_STATUS = 105;
        int SET_BACK_FORWARD_CACHE_ENABLED = 106;
        int GET_BACK_FORWARD_CACHE_ENABLED = 107;
        int PREFETCH_URL = 108;
        int PREFETCH_URL_WITH_PARAMS = 109;
        @Deprecated int CLEAR_PREFETCH = 110;
        int CANCEL_PREFETCH = 111;
        int SET_DEFAULT_TRAFFICSTATS_TAG = 112;
        int SET_DEFAULT_TRAFFICSTATS_UID = 113;
        int START_UP_WEBVIEW = 114;
        int PRERENDER_URL = 115;
        int PRERENDER_URL_WITH_PARAMS = 116;
        int WEB_STORAGE_DELETE_BROWSING_DATA = 117;
        int WEB_STORAGE_DELETE_BROWSING_DATA_FOR_SITE = 118;
        @Deprecated int SET_SPECULATIVE_LOADING_CONFIG = 119;
        int SAVE_STATE = 120;
        @Deprecated int GET_WEBVIEW_NAVIGATION_CLIENT = 121;
        @Deprecated int SET_WEBVIEW_NAVIGATION_CLIENT = 122;
        int NAVIGATION_GET_URL = 123;
        int NAVIGATION_WAS_INITIATED_BY_PAGE = 124;
        int NAVIGATION_IS_SAME_DOCUMENT = 125;
        int NAVIGATION_IS_RELOAD = 126;
        int NAVIGATION_IS_HISTORY = 127;
        int NAVIGATION_IS_RESTORE = 128;
        int NAVIGATION_IS_BACK = 129;
        int NAVIGATION_IS_FORWARD = 130;
        int NAVIGATION_DID_COMMIT = 131;
        int NAVIGATION_DID_COMMIT_ERROR_PAGE = 132;
        int NAVIGATION_GET_STATUS_CODE = 133;
        @Deprecated // Never launched
        int CLEAR_ASYNC_SHOULD_INTERCEPT_REQUEST = 134;
        @Deprecated // Never launched
        int SET_ASYNC_SHOULD_INTERCEPT_REQUEST = 135;
        int SERVICE_WORKER_CLEAR_ASYNC_SHOULD_INTERCEPT_REQUEST = 136;
        int SERVICE_WORKER_SET_ASYNC_SHOULD_INTERCEPT_REQUEST = 137;
        int WEB_RESPONSE_CALLBACK_DO_NOT_INTERCEPT = 138;
        int WEB_RESPONSE_CALLBACK_INTERCEPT = 139;
        int NAVIGATION_GET_PAGE = 140;
        int SET_PAYMENT_REQUEST_ENABLED = 141;
        int GET_PAYMENT_REQUEST_ENABLED = 142;
        int SET_HAS_ENROLLED_INSTRUMENT_ENABLED = 143;
        int GET_HAS_ENROLLED_INSTRUMENT_ENABLED = 144;
        int GET_WEBVIEW_BUILDER = 145;
        int SET_INCLUDE_COOKIES_ON_INTERCEPT = 146;
        int GET_INCLUDE_COOKIES_ON_INTERCEPT = 147;
        int SERVICE_WORKER_SET_INCLUDE_COOKIES_ON_INTERCEPT = 148;
        int SERVICE_WORKER_GET_INCLUDE_COOKIES_ON_INTERCEPT = 149;
        int PROFILE_WARM_UP_RENDERER_PROCESS = 150;
        int SET_ORIGIN_MATCHED_HEADER = 151;
        int HAS_ORIGIN_MATCHED_HEADER = 152;
        int CLEAR_ORIGIN_MATCHED_HEADER = 153;
        int CLEAR_ALL_ORIGIN_MATCHED_HEADERS = 154;
        @Deprecated int SET_BACK_FORWARD_CACHE_SETTINGS = 155;
        int GET_BACK_FORWARD_CACHE_SETTINGS = 156;
        int BACK_FORWARD_CACHE_SETTINGS_GET_TIMEOUT_IN_SECONDS = 157;
        int BACK_FORWARD_CACHE_SETTINGS_GET_MAX_PAGES_IN_CACHE = 158;
        int PRECONNECT = 159;
        int SET_HYPERLINK_CONTEXT_MENU_ITEMS = 160;
        @Deprecated int PAGE_IS_PRERENDERING = 161;
        int ADD_ORIGIN_MATCHED_HEADER = 162;
        int GET_ORIGIN_MATCHED_HEADERS = 163;
        @Deprecated int SET_RENDERER_LIBRARY_PREFETCH_MODE = 164;
        @Deprecated int GET_RENDERER_LIBRARY_PREFETCH_MODE = 165;
        int BACK_FORWARD_CACHE_SETTINGS_SET_TIMEOUT_IN_SECONDS = 166;
        int BACK_FORWARD_CACHE_SETTINGS_SET_MAX_PAGES_IN_CACHE = 167;
        int ADD_NAVIGATION_LISTENER = 168;
        int REMOVE_NAVIGATION_LISTENER = 169;
        int ADD_QUIC_HINTS = 170;
        int PAGE_GET_URL = 171;
        int JS_REPLY_EXECUTE_JS = 172;
        int NAVIGATION_GET_WEB_RESOURCE_ERROR = 173;
        int ADD_JAVA_SCRIPT_ON_EVENT = 174;
        int REMOVE_JAVA_SCRIPT_ON_EVENT = 175;
        int ADD_WEB_MESSAGE_LISTENER_WITH_WORLD = 176;
        int REMOVE_WEB_MESSAGE_LISTENER_WITH_WORLD = 177;
        int GET_JAVA_SCRIPT_WORLD = 178;
        int SET_MAX_PRERENDERS = 179;
        int SET_MAX_PREFETCHES = 180;
        int SET_PREFETCH_TTL_SECONDS = 181;
        int BACK_FORWARD_CACHE_SETTINGS_GET_KEEP_FORWARD_ENTRIES = 182;
        int BACK_FORWARD_CACHE_SETTINGS_SET_KEEP_FORWARD_ENTRIES = 183;
        @Deprecated int SET_IGNORE_DUPLICATE_NAV_ENABLED = 184;
        @Deprecated int GET_IGNORE_DUPLICATE_NAV_ENABLED = 185;
        @Deprecated int SET_IGNORE_DUPLICATE_NAV_THRESHOLD_MS = 186;
        @Deprecated int GET_IGNORE_DUPLICATE_NAV_THRESHOLD_MS = 187;
        int GET_MAX_PRERENDERS = 188;
        int GET_MAX_PREFETCHES = 189;
        int GET_PREFETCH_TTL_SECONDS = 190;
        int CLEAR_MAX_PREFETCHES = 191;
        int CLEAR_PREFETCH_TTL = 192;
        int CLEAR_MAX_PRERENDERS = 193;
        int NAVIGATE = 194;
        int SET_DOWNLOAD_FAVICONS_ENABLED = 195;
        int GET_DOWNLOAD_FAVICONS_ENABLED = 196;
        int GET_HTTP_CACHE = 197;
        int HTTP_CACHE_GET_DEFAULT_QUOTA_BYTES = 198;
        int HTTP_CACHE_IS_USING_DEFAULT_QUOTA = 199;
        int HTTP_CACHE_USE_DEFAULT_QUOTA = 200;
        int HTTP_CACHE_GET_QUOTA_BYTES = 201;
        int HTTP_CACHE_SET_QUOTA_BYTES = 202;
        int ENQUEUE_PRECONNECT = 203;
        int SET_CROSS_ORIGIN_ISOLATED_ALLOW_LIST = 204;
        int GET_CROSS_ORIGIN_ISOLATED_ALLOW_LIST = 205;
        int NAVIGATION_GET_RESPONSE_HEADERS = 206;
        // Moved to WebApiCallLogger.WebApiCall.BUILD_WEB_CONTENT.
        @Deprecated int BUILD_WEB_CONTENT = 207;
        int NAVIGATION_GET_NAVIGATION_START_UPTIME_MILLIS = 208;
        int CREATE_SHARED_ARRAY_BUFFER = 209;
        int WEB_MESSAGE_PAYLOAD_GET_AS_SHARED_ARRAY_BUFFER = 210;
        // Moved to WebApiCallLogger.WebComposeApiCall.CREATE_WEB_SURFACE.
        @Deprecated int CREATE_WEB_SURFACE = 211;
        int REDIRECT_PARAMETERS_GET_RESPONSE_HEADERS = 212;
        int REDIRECT_PARAMETERS_GET_STATUS_CODE = 213;
        int NAVIGATION_STATE_GET_URL = 214;
        int NAVIGATION_STATE_WAS_INITIATED_BY_PAGE = 215;
        int NAVIGATION_STATE_IS_SAME_DOCUMENT = 216;
        int NAVIGATION_STATE_IS_RELOAD = 217;
        int NAVIGATION_STATE_IS_HISTORY = 218;
        int NAVIGATION_STATE_IS_RESTORE = 219;
        int NAVIGATION_STATE_IS_BACK = 220;
        int NAVIGATION_STATE_IS_FORWARD = 221;
        int NAVIGATION_STATE_DID_COMMIT = 222;
        int NAVIGATION_STATE_DID_COMMIT_ERROR_PAGE = 223;
        int NAVIGATION_STATE_GET_STATUS_CODE = 224;
        int NAVIGATION_STATE_GET_NAVIGATION_START_UPTIME_MILLIS = 225;
        int NAVIGATION_STATE_GET_PAGE_STATE = 226;
        int NAVIGATION_STATE_GET_WEB_RESOURCE_ERROR = 227;
        int NAVIGATION_STATE_GET_RESPONSE_HEADERS = 228;
        int NAVIGATION_STATE_GET_NAVIGATION = 229;
        int PAGE_STATE_GET_URL = 230;
        int PAGE_STATE_GET_PAGE = 231;
        int NAVIGATION_SNAPSHOT_STATE = 232;
        int PAGE_SNAPSHOT_STATE = 233;
        int PROFILE_ADD_HEADER_INTERCEPTOR = 234;
        int WEBVIEW_ADD_HEADER_INTERCEPTOR = 235;
        int SET_GOOGLE_ACCOUNTS_CALLBACK = 236;
        int CLEAR_GOOGLE_ACCOUNTS_CALLBACK = 237;
        int GOOGLE_ACCOUNTS_EVENT_GET_ACTION_TYPE = 238;
        int GOOGLE_ACCOUNTS_EVENT_GET_CONTINUE_URL = 239;
        int GOOGLE_ACCOUNTS_EVENT_IS_OUTERMOST_MAIN_FRAME = 240;
        int GOOGLE_ACCOUNTS_EVENT_IS_NAVIGATION_REQUEST = 241;
        int CONFIGURE_ISOLATED_SITES = 242;
        int CAN_CONFIGURE_ISOLATED_SITES = 243;
        int SET_WEB_GRAPHICS_ENABLED = 244;
        int IS_WEB_GRAPHICS_ENABLED = 245;
        int GET_WGPU_PROC_GET_PROC_ADDRESS = 246;
        int SERIALIZE_STATE = 247;
        int RESTORE_SERIALIZED_STATE = 248;
        int SET_DOWNLOAD_HANDLER = 249;
        int CLEAR_DOWNLOAD_HANDLER = 250;
        int WEB_DOWNLOAD_GET_URL = 251;
        int WEB_DOWNLOAD_GET_MIME_TYPE = 252;
        int WEB_DOWNLOAD_GET_CONTENT_LENGTH = 253;
        int WEB_DOWNLOAD_GET_SUGGESTED_FILENAME = 254;
        int WEB_DOWNLOAD_SAVE_TO = 255;
        int WEB_DOWNLOAD_CANCEL = 256;
        int WEB_DOWNLOAD_IS_EXPLICIT_DOWNLOAD = 257;
        int WEB_DOWNLOAD_IS_FOR_MAIN_FRAME = 258;
        int WEB_DOWNLOAD_HAS_GESTURE = 259;
        int PAGE_GET_CANONICAL_URL = 260;
        int WEB_STORAGE_DELETE_BROWSING_DATA_WITH_OPTIONS = 261;
        int WEB_STORAGE_GET_BROWSING_DATA_SITES = 262;
        int SET_INSET = 263;
        int SET_WEB_SEARCH_HANDLED_BY_APP = 264;
        int IS_WEB_SEARCH_HANDLED_BY_APP = 265;
        int CAN_CONFIGURE_SITE_ISOLATION_POLICY = 266;
        int CONFIGURE_SITE_ISOLATION_POLICY = 267;

        // Remember to update AndroidXWebkitApiCall in enums.xml when adding new values here
        int COUNT = 268;
    }

    // LINT.ThenChange(/tools/metrics/histograms/metadata/android/enums.xml:AndroidXWebkitApiCall)

    public static void recordApiCall(@ApiCall int apiCall) {
        RecordHistogram.recordEnumeratedHistogram(
                "Android.WebView.AndroidX.ApiCall", apiCall, ApiCall.COUNT);
    }

    private final InvocationHandler mStatics;

    @GuardedBy("mAwInit.getLazyInitLock()")
    private InvocationHandler mServiceWorkerController;

    @GuardedBy("mAwInit.getLazyInitLock()")
    private InvocationHandler mTracingController;

    @GuardedBy("mAwInit.getLazyInitLock()")
    private InvocationHandler mProxyController;

    @GuardedBy("mAwInit.getLazyInitLock()")
    private InvocationHandler mDropDataProvider;

    @GuardedBy("mAwInit.getLazyInitLock()")
    private InvocationHandler mProfileStore;

    public SupportLibWebViewChromiumFactory() {
        mCompatConverterAdapter =
                BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                        new SupportLibWebkitToCompatConverterAdapter());
        mAwInit = WebkitToSharedGlueConverter.getGlobalAwInit();
        mStatics =
                BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                        new StaticsAdapter(mAwInit.getSharedStatics()));
    }

    @Override
    public /* WebViewBuilderBoundaryInterface */ InvocationHandler getWebViewBuilder() {
        try (TraceEvent event = TraceEvent.scoped("WebView.APICall.AndroidX.GET_WEBVIEW_BUILDER")) {
            recordApiCall(ApiCall.GET_WEBVIEW_BUILDER);
            return BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                    new SupportLibWebViewBuilderAdapter());
        }
    }

    @Override
    public /* WebContentBoundaryInterface */ InvocationHandler buildWebContent(
            Consumer<BiConsumer<@WebContentConfig Integer, Object>> buildConfig) {
        try (TraceEvent event =
                TraceEvent.scoped("WebView.APICall.AndroidX.Web.BUILD_WEB_CONTENT")) {
            WebApiCallLogger.recordWebApiCall(WebApiCall.BUILD_WEB_CONTENT);
            WebContentBuilder builder = new WebContentBuilder();
            buildConfig.accept(builder);
            AwWebContent webContent = builder.build(mAwInit.getStartupController());
            SupportLibWebContentAdapter adapter = new SupportLibWebContentAdapter(webContent);
            return BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(adapter);
        }
    }

    @Override
    public /* WebSurfaceBoundaryInterface */ InvocationHandler createWebSurface(
            BiConsumer<@WebSurfaceEvent Integer, @Nullable Object> eventListener) {
        try (TraceEvent event =
                TraceEvent.scoped("WebView.APICall.AndroidX.WebCompose.CREATE_WEB_SURFACE")) {
            WebApiCallLogger.recordWebComposeApiCall(WebComposeApiCall.CREATE_WEB_SURFACE);
            return BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                    new SupportLibWebSurfaceAdapter(eventListener));
        }
    }

    @Override
    public /* WebViewProvider */ InvocationHandler createWebView(WebView webView) {
        try (TraceEvent event = TraceEvent.scoped("WebView.APICall.AndroidX.CREATE_WEBVIEW")) {
            recordApiCall(ApiCall.CREATE_WEBVIEW);
            return BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                    new SupportLibWebViewChromium(webView));
        }
    }

    @Override
    public InvocationHandler getWebkitToCompatConverter() {
        return mCompatConverterAdapter;
    }

    private static class StaticsAdapter implements StaticsBoundaryInterface {
        private final SharedStatics mSharedStatics;

        StaticsAdapter(SharedStatics sharedStatics) {
            mSharedStatics = sharedStatics;
        }

        @Override
        public void initSafeBrowsing(Context context, ValueCallback<Boolean> callback) {
            try (TraceEvent event =
                    TraceEvent.scoped("WebView.APICall.AndroidX.INIT_SAFE_BROWSING")) {
                recordApiCall(ApiCall.INIT_SAFE_BROWSING);
                mSharedStatics.initSafeBrowsing(
                        context, CallbackConverter.fromValueCallback(callback));
            }
        }

        @Override
        public void setSafeBrowsingAllowlist(Set<String> hosts, ValueCallback<Boolean> callback) {
            try (TraceEvent event =
                    TraceEvent.scoped("WebView.APICall.AndroidX.SET_SAFE_BROWSING_ALLOWLIST")) {
                recordApiCall(ApiCall.SET_SAFE_BROWSING_ALLOWLIST);
                mSharedStatics.setSafeBrowsingAllowlist(
                        new ArrayList<>(hosts), CallbackConverter.fromValueCallback(callback));
            }
        }

        @Override
        public void setSafeBrowsingWhitelist(List<String> hosts, ValueCallback<Boolean> callback) {
            try (TraceEvent event =
                    TraceEvent.scoped(
                            "WebView.APICall.AndroidX.SET_SAFE_BROWSING_ALLOWLIST_DEPRECATED")) {
                recordApiCall(ApiCall.SET_SAFE_BROWSING_ALLOWLIST_DEPRECATED_NAME);
                mSharedStatics.setSafeBrowsingAllowlist(
                        hosts, CallbackConverter.fromValueCallback(callback));
            }
        }

        @Override
        public Uri getSafeBrowsingPrivacyPolicyUrl() {
            try (TraceEvent event =
                    TraceEvent.scoped(
                            "WebView.APICall.AndroidX.GET_SAFE_BROWSING_PRIVACY_POLICY_URL")) {
                recordApiCall(ApiCall.GET_SAFE_BROWSING_PRIVACY_POLICY_URL);
                return mSharedStatics.getSafeBrowsingPrivacyPolicyUrl();
            }
        }

        @Override
        public boolean isMultiProcessEnabled() {
            try (TraceEvent event =
                    TraceEvent.scoped("WebView.APICall.AndroidX.IS_MULTI_PROCESS_ENABLED")) {
                recordApiCall(ApiCall.IS_MULTI_PROCESS_ENABLED);
                return mSharedStatics.isMultiProcessEnabled();
            }
        }

        @Override
        public String getVariationsHeader() {
            try (TraceEvent event =
                    TraceEvent.scoped("WebView.APICall.AndroidX.GET_VARIATIONS_HEADER")) {
                recordApiCall(ApiCall.GET_VARIATIONS_HEADER);
                return mSharedStatics.getVariationsHeader();
            }
        }

        @Override
        public void setDefaultTrafficStatsTag(int tag) {
            try (TraceEvent event =
                    TraceEvent.scoped("WebView.APICall.AndroidX.SET_DEFAULT_TRAFFICSTATS_TAG")) {
                recordApiCall(ApiCall.SET_DEFAULT_TRAFFICSTATS_TAG);
                mSharedStatics.setDefaultTrafficStatsTag(tag);
            }
        }

        @Override
        public void setDefaultTrafficStatsUid(int uid) {
            try (TraceEvent event =
                    TraceEvent.scoped("WebView.APICall.AndroidX.SET_DEFAULT_TRAFFICSTATS_UID")) {
                recordApiCall(ApiCall.SET_DEFAULT_TRAFFICSTATS_UID);
                mSharedStatics.setDefaultTrafficStatsUid(uid);
            }
        }

        @Override
        public /* SharedArrayBufferBoundaryInterface */ InvocationHandler createSharedArrayBuffer(
                @Nullable String name, long size) throws ErrnoException {
            try (TraceEvent event =
                    TraceEvent.scoped("WebView.APICall.AndroidX.CREATE_SHARED_ARRAY_BUFFER")) {
                recordApiCall(ApiCall.CREATE_SHARED_ARRAY_BUFFER);
                if (size <= 0 || size > Integer.MAX_VALUE) {
                    throw new IllegalArgumentException(
                            "SharedArrayBuffer size must be in the range [1, "
                                    + Integer.MAX_VALUE
                                    + "] bytes, but was "
                                    + size
                                    + ".");
                }
                SharedArrayBuffer sab = SharedArrayBuffer.allocate(name, (int) size);
                return SupportLibSharedArrayBufferAdapter.getInvocationHandler(sab);
            }
        }
    }

    @Override
    public InvocationHandler getStatics() {
        try (TraceEvent event = TraceEvent.scoped("WebView.APICall.AndroidX.GET_STATICS")) {
            recordApiCall(ApiCall.GET_STATICS);
            return mStatics;
        }
    }

    @VisibleForTesting
    public static String[] assembleSupportedFeatures() {
        List<String> features = new ArrayList<>();
        Collections.addAll(features, sWebViewSupportedFeatures);

        WebViewCachedFlags cachedFlags = WebViewCachedFlags.get();
        for (Map.Entry<String, String> entry :
                sWebViewSupportedFeaturesWithCachedFlagConditions.entrySet()) {
            if (cachedFlags.isCachedFeatureEnabled(entry.getValue())) {
                features.add(entry.getKey());
            }
        }
        return features.toArray(new String[0]);
    }

    @Override
    public String[] getSupportedFeatures() {
        synchronized (mAwInit.getLazyInitLock()) {
            if (mSupportedFeaturesCache == null) {
                mSupportedFeaturesCache = assembleSupportedFeatures();
            }
            return mSupportedFeaturesCache;
        }
    }

    @Override
    public InvocationHandler getServiceWorkerController() {
        try (TraceEvent event =
                TraceEvent.scoped("WebView.APICall.AndroidX.GET_SERVICE_WORKER_CONTROLLER")) {
            recordApiCall(ApiCall.GET_SERVICE_WORKER_CONTROLLER);
            AwServiceWorkerController serviceWorkerController =
                    mAwInit.getDefaultProfile(StartupCallSite.GET_DEFAULT_SERVICE_WORKER_CONTROLLER)
                            .getBrowserContext()
                            .getServiceWorkerController();
            synchronized (mAwInit.getLazyInitLock()) {
                if (mServiceWorkerController == null) {
                    mServiceWorkerController =
                            BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                                    new SupportLibServiceWorkerControllerAdapter(
                                            serviceWorkerController));
                }

                return mServiceWorkerController;
            }
        }
    }

    @Override
    public InvocationHandler getTracingController() {
        try (TraceEvent event =
                TraceEvent.scoped("WebView.APICall.AndroidX.GET_TRACING_CONTROLLER")) {
            recordApiCall(ApiCall.GET_TRACING_CONTROLLER);
            AwTracingController tracingController = mAwInit.getAwTracingController();
            synchronized (mAwInit.getLazyInitLock()) {
                if (mTracingController == null) {
                    mTracingController =
                            BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                                    new SupportLibTracingControllerAdapter(
                                            new SharedTracingControllerAdapter(
                                                    mAwInit.getRunQueue(), tracingController)));
                }

                return mTracingController;
            }
        }
    }

    @Override
    public InvocationHandler getProxyController() {
        try (TraceEvent event =
                TraceEvent.scoped("WebView.APICall.AndroidX.GET_PROXY_CONTROLLER")) {
            recordApiCall(ApiCall.GET_PROXY_CONTROLLER);
            mAwInit.getStartupController()
                    .triggerAndWaitForChromiumStarted(StartupCallSite.GET_AW_PROXY_CONTROLLER);
            synchronized (mAwInit.getLazyInitLock()) {
                if (mProxyController == null) {
                    mProxyController =
                            BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                                    new SupportLibProxyControllerAdapter(mAwInit.getRunQueue()));
                }

                return mProxyController;
            }
        }
    }

    @Override
    public InvocationHandler getDropDataProvider() {
        try (TraceEvent event =
                TraceEvent.scoped("WebView.APICall.AndroidX.GET_IMAGE_DRAG_DROP_IMPLEMENTATION")) {
            recordApiCall(ApiCall.GET_IMAGE_DRAG_DROP_IMPLEMENTATION);
            synchronized (mAwInit.getLazyInitLock()) {
                if (mDropDataProvider == null) {
                    mDropDataProvider =
                            BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                                    new SupportLibDropDataContentProviderAdapter());
                }
                return mDropDataProvider;
            }
        }
    }

    @Override
    public InvocationHandler getProfileStore() {
        try (TraceEvent event = TraceEvent.scoped("WebView.APICall.AndroidX.GET_PROFILE_STORE")) {
            recordApiCall(ApiCall.GET_PROFILE_STORE);
            ProfileStore profileStore = mAwInit.getProfileStore();
            synchronized (mAwInit.getLazyInitLock()) {
                if (mProfileStore == null) {
                    mProfileStore =
                            BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                                    new SupportLibProfileStore(profileStore));
                }

                return mProfileStore;
            }
        }
    }

    @Override
    public void startUpWebView(
            Consumer<BiConsumer<@StartUpConfigField Integer, Object>> config,
            Consumer<Consumer<BiConsumer<@StartUpResultField Integer, Object>>> onSuccess,
            Consumer<Consumer<BiConsumer<@StartupErrorType Integer, Object>>> onFailure) {
        try (TraceEvent event = TraceEvent.scoped("WebView.APICall.AndroidX.START_UP_WEBVIEW")) {
            recordApiCall(ApiCall.START_UP_WEBVIEW);

            StartUpConfig startUpConfig = new StartUpConfig(config);

            StartupDiagnostics.Callback chromiumCallback =
                    result -> handleStartupResult(onSuccess, result);

            WebkitToSharedGlueConverter.startUpWebView(
                    chromiumCallback,
                    startUpConfig.mShouldRunUiThreadStartUpTasks,
                    startUpConfig.mProfileNamesToLoad);
        }
    }

    private static void handleStartupResult(
            Consumer<Consumer<BiConsumer<@StartUpResultField Integer, Object>>> callbackProvider,
            StartupDiagnostics result) {
        // This is the "resultStream" consumer that we pass to the caller.
        // Its job is to receive the final result-handling BiConsumer.
        Consumer<BiConsumer<@StartUpResultField Integer, Object>> resultStream =
                (finalResultHandler) -> {
                    // Once we have the final handler, stream the results.
                    StartupTasksRunner.StartupTimings timings = result.getStartupTimings();
                    if (timings != null) {
                        finalResultHandler.accept(
                                StartUpResultField.TOTAL_TIME_UI_THREAD_MILLIS,
                                timings.totalTimeTakenMs);
                        finalResultHandler.accept(
                                StartUpResultField.MAX_TIME_PER_TASK_UI_THREAD_MILLIS,
                                timings.longestUiBlockingTaskTimeMs);
                    }

                    Throwable syncLoc = result.getSynchronousChromiumInitLocationOrNull();
                    if (syncLoc != null) {
                        finalResultHandler.accept(
                                StartUpResultField.BLOCKING_START_UP_LOCATION, syncLoc);
                    }

                    Throwable providerLoc = result.getProviderInitOnMainLooperLocationOrNull();
                    if (providerLoc != null) {
                        finalResultHandler.accept(
                                StartUpResultField.BLOCKING_START_UP_LOCATION, providerLoc);
                    }

                    Throwable asyncLoc = result.getAsynchronousChromiumInitLocationOrNull();
                    if (asyncLoc != null) {
                        finalResultHandler.accept(
                                StartUpResultField.ASYNC_START_UP_LOCATION, List.of(asyncLoc));
                    }
                };

        callbackProvider.accept(resultStream);
    }

    private static class StartUpConfig implements BiConsumer<@StartUpConfigField Integer, Object> {
        private boolean mShouldRunUiThreadStartUpTasks = true;
        private @Nullable Set<String> mProfileNamesToLoad;

        public StartUpConfig(Consumer<BiConsumer<@StartUpConfigField Integer, Object>> consumer) {
            consumer.accept(this);
        }

        @Override
        @SuppressWarnings("unchecked") // Values cross the AndroidX boundary as raw Object.
        public void accept(@StartUpConfigField Integer key, Object value) {
            switch (key) {
                case StartUpConfigField.BACKGROUND_EXECUTOR:
                    // We don't use this value yet.
                    break;
                case StartUpConfigField.UI_THREAD_START_UP_TASKS:
                    mShouldRunUiThreadStartUpTasks = (boolean) value;
                    break;
                case StartUpConfigField.PROFILE_NAMES_TO_LOAD:
                    mProfileNamesToLoad = (Set<String>) value;
                    break;
                default:
                    if (key < 0) {
                        throw new UnsupportedOperationException(
                                "The current WebView version doesn't support this config: " + key);
                    }
                    // If we get here then it means that there's an optional operation that the
                    // current WebView version doesn't support and it's safe to ignore.
            }
        }
    }

    @Override
    public void startUpWebView(
            /* WebViewStartUpConfig */ InvocationHandler configInvoHandler,
            /* WebViewStartUpCallback */ InvocationHandler callbackInvoHandler) {
        try (TraceEvent event = TraceEvent.scoped("WebView.APICall.AndroidX.START_UP_WEBVIEW")) {
            recordApiCall(ApiCall.START_UP_WEBVIEW);
            final WebViewStartUpConfigBoundaryInterface webViewStartUpConfig =
                    BoundaryInterfaceReflectionUtil.castToSuppLibClass(
                            WebViewStartUpConfigBoundaryInterface.class, configInvoHandler);
            final WebViewStartUpCallbackBoundaryInterface webViewStartUpCallback =
                    BoundaryInterfaceReflectionUtil.castToSuppLibClass(
                            WebViewStartUpCallbackBoundaryInterface.class, callbackInvoHandler);
            StartupDiagnostics.Callback callback =
                    result -> {
                        SupportLibStartUpResult supportLibResult = new SupportLibStartUpResult();
                        StartupTasksRunner.StartupTimings timings = result.getStartupTimings();
                        if (timings != null) {
                            supportLibResult.setTotalTimeInUiThreadMillis(timings.totalTimeTakenMs);
                            supportLibResult.setMaxTimePerTaskInUiThreadMillis(
                                    timings.longestUiBlockingTaskTimeMs);
                        }
                        Throwable syncChromiumInitLocation =
                                result.getSynchronousChromiumInitLocationOrNull();
                        if (syncChromiumInitLocation != null) {
                            supportLibResult.addBlockingStartUpLocation(syncChromiumInitLocation);
                        }
                        Throwable providerInitOnMainLooperLocation =
                                result.getProviderInitOnMainLooperLocationOrNull();
                        if (providerInitOnMainLooperLocation != null) {
                            supportLibResult.addBlockingStartUpLocation(
                                    providerInitOnMainLooperLocation);
                        }
                        Throwable asyncChromiumInitLocation =
                                result.getAsynchronousChromiumInitLocationOrNull();
                        if (asyncChromiumInitLocation != null) {
                            supportLibResult.addAsyncStartUpLocation(asyncChromiumInitLocation);
                        }
                        webViewStartUpCallback.onSuccess(
                                BoundaryInterfaceReflectionUtil.createInvocationHandlerFor(
                                        supportLibResult));
                    };

            WebkitToSharedGlueConverter.startUpWebView(
                    callback,
                    webViewStartUpConfig.shouldRunUiThreadStartUpTasks(),
                    getProfilesToLoad(webViewStartUpConfig));
        }
    }

    // TODO(crbug.com/431984603): Remove and use the get method directly when any breaking change is
    // done to startUpWebView API.
    @Nullable
    private static Set<String> getProfilesToLoad(
            WebViewStartUpConfigBoundaryInterface webViewStartUpConfig) {
        Set<String> profilesToLoad = null;
        try {
            profilesToLoad = webViewStartUpConfig.getProfileNamesToLoad();
        } catch (RuntimeException e) {
            // This is an ugly fix to make sure that we don't crash with older BoundaryInterface in
            // AndroidX older versions. We should ideally fix that by making the
            // WebViewStartUpCallbackBoundaryInterface implements FeatureFlagHolderBoundaryInterface
            // or convert the Proxy way to use BiConsumer similar to WebViewBuilder.
        }
        return profilesToLoad;
    }

    @Override
    public long getWGPUProcGetProcAddress(int majorVersion, long minorVersion) {
        try (TraceEvent event =
                TraceEvent.scoped("WebView.APICall.AndroidX.GET_WGPU_PROC_GET_PROC_ADDRESS")) {
            recordApiCall(ApiCall.GET_WGPU_PROC_GET_PROC_ADDRESS);
            return AwDawnLoader.getWGPUProcGetProcAddress(majorVersion, minorVersion);
        }
    }
}
