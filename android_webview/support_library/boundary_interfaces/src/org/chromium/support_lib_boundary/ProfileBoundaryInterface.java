// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.support_lib_boundary;

import android.os.CancellationSignal;
import android.webkit.CookieManager;
import android.webkit.GeolocationPermissions;
import android.webkit.ServiceWorkerController;
import android.webkit.WebResourceRequest;
import android.webkit.WebStorage;

import androidx.annotation.IntDef;

import org.jspecify.annotations.NullMarked;
import org.jspecify.annotations.Nullable;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.lang.reflect.InvocationHandler;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.Executor;
import java.util.function.BiConsumer;
import java.util.function.Consumer;
import java.util.function.Function;

/** Boundary interface for Profile. */
@NullMarked
public interface ProfileBoundaryInterface {
    String getName();

    CookieManager getCookieManager();

    WebStorage getWebStorage();

    GeolocationPermissions getGeoLocationPermissions();

    ServiceWorkerController getServiceWorkerController();

    void prefetchUrl(
            String url,
            @Nullable CancellationSignal cancellationSignal,
            Executor callbackExecutor,
            /* PrefetchOperationCallback */ InvocationHandler callback);

    void prefetchUrl(
            String url,
            @Nullable CancellationSignal cancellationSignal,
            Executor callbackExecutor,
            /* SpeculativeLoadingParameters */ InvocationHandler speculativeLoadingParams,
            /* PrefetchOperationCallback */ InvocationHandler callback);

    @Deprecated
    void clearPrefetch(
            String url,
            Executor callbackExecutor,
            /* PrefetchOperationCallback */ InvocationHandler callback);

    void setMaxPrerenders(int maxPrerenders);

    // Kept for compatibility. `int` version is going to be used moving forward.
    void setMaxPrerenders(@Nullable Integer maxPrerenders);

    void clearMaxPrerenders();

    // Kept for compatibility. `int` version is going to be used moving forward.
    void setMaxPrefetches(@Nullable Integer maxPrefetches);

    // Kept for compatibility. `int` version is going to be used moving forward.
    void setPrefetchTtlSeconds(@Nullable Integer prefetchTtlSeconds);

    void setMaxPrefetches(int maxPrefetches);

    void setPrefetchTtlSeconds(int prefetchTtlSeconds);

    void clearMaxPrefetches();

    void clearPrefetchTtl();

    int getMaxPrerenders();

    int getMaxPrefetches();

    int getPrefetchTtlSeconds();

    void setSpeculativeLoadingConfig(/* SpeculativeLoadingConfig */ InvocationHandler config);

    void warmUpRendererProcess();

    /**
     * @deprecated Can be removed along with {@link
     *     org.chromium.support_lib_boundary.util.Features#EXTRA_HEADER_FOR_ORIGINS}
     */
    @Deprecated
    void setOriginMatchedHeader(String headerName, String headerValue, Set<String> originRules);

    void addOriginMatchedHeader(String name, String value, Set<String> rules);

    boolean hasOriginMatchedHeader(String headerName);

    /* List<OriginMatchedBoundaryInterface> */
    List<InvocationHandler> getOriginMatchedHeaders(
            @Nullable String headerName, @Nullable String headerValue);

    /**
     * @deprecated Can be removed along with {@link
     *     org.chromium.support_lib_boundary.util.Features#EXTRA_HEADER_FOR_ORIGINS}
     */
    @Deprecated
    void clearOriginMatchedHeader(String headerName);

    void clearOriginMatchedHeader(String headerName, @Nullable String headerValue);

    void clearAllOriginMatchedHeaders();

    Runnable addHeaderInterceptor(
            Consumer<BiConsumer<@RequestMatcherConfig Integer, Object>> buildRequestMatcherConfig,
            Function<WebResourceRequest, Map<String, @Nullable String>> headerInterceptor);

    void preconnect(String url);

    /**
     * Asynchronously enqueues a preconnect request for the given URL.
     *
     * <p>This method is non-blocking and does not force native Chromium startup. The request is
     * queued and executed once native initialization completes.
     */
    void enqueuePreconnect(String url);

    void addQuicHints(Set<String> origins);

    /* HttpCacheBoundaryInterface */ InvocationHandler getHttpCache();

    void setCrossOriginIsolatedAllowList(Set<String> originPatterns);

    Set<String> getCrossOriginIsolatedAllowList();

    void configureIsolatedSites(Set<String> sites);

    boolean canConfigureIsolatedSites();

    boolean canConfigureSiteIsolationPolicy();

    /** Use negative numbers for features that are mandatory and shouldn't be ignored. */
    @Target(ElementType.TYPE_USE)
    @IntDef({
        SiteIsolationPolicyConfigField.SITE_ISOLATION_MODE,
        SiteIsolationPolicyConfigField.ISOLATED_SITES,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface SiteIsolationPolicyConfigField {
        int SITE_ISOLATION_MODE = 0; /* Integer (SiteIsolationMode) */
        int ISOLATED_SITES = 1; /* Set<String> */
    }

    @IntDef({
        SiteIsolationMode.NONE,
        SiteIsolationMode.PARTIAL,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface SiteIsolationMode {
        int NONE = 0;
        int PARTIAL = 1;
    }

    void configureSiteIsolationPolicy(
            Consumer<BiConsumer<@SiteIsolationPolicyConfigField Integer, Object>> policy);
}
