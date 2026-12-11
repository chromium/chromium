// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.support_lib_glue;

import static org.chromium.support_lib_glue.SupportLibWebViewChromiumFactory.recordApiCall;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import org.chromium.android_webview.AwQuotaManagerBridge;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.support_lib_boundary.WebStorageBoundaryInterface;
import org.chromium.support_lib_glue.SupportLibWebViewChromiumFactory.ApiCall;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Objects;
import java.util.Set;
import java.util.concurrent.Executor;
import java.util.function.BiConsumer;
import java.util.function.Consumer;

public class SupportLibWebStorageAdapter implements WebStorageBoundaryInterface {

    private final AwQuotaManagerBridge mWebStorageImpl;

    public SupportLibWebStorageAdapter(AwQuotaManagerBridge webStorageImpl) {
        this.mWebStorageImpl = webStorageImpl;
    }

    @Override
    public void deleteBrowsingData(
            @NonNull Executor callbackExecutor, @NonNull Runnable doneCallback) {
        recordApiCall(ApiCall.WEB_STORAGE_DELETE_BROWSING_DATA);
        mWebStorageImpl.deleteBrowsingData(ignored -> callbackExecutor.execute(doneCallback));
    }

    @Override
    public String deleteBrowsingDataForSite(
            @NonNull String domainOrUrl,
            @NonNull Executor callbackExecutor,
            @NonNull Runnable doneCallback) {
        recordApiCall(ApiCall.WEB_STORAGE_DELETE_BROWSING_DATA_FOR_SITE);
        return mWebStorageImpl.deleteBrowsingDataForSite(
                domainOrUrl, ignored -> callbackExecutor.execute(doneCallback));
    }

    @Override
    public void deleteBrowsingData(
            @NonNull Consumer<BiConsumer<@DeleteBrowsingDataOptionsField Integer, Object>> options,
            @NonNull Executor callbackExecutor,
            @NonNull Runnable doneCallback) {
        ThreadUtils.checkUiThread();
        Objects.requireNonNull(options, "options must not be null");
        Objects.requireNonNull(callbackExecutor, "callbackExecutor must not be null");
        Objects.requireNonNull(doneCallback, "doneCallback must not be null");
        try (TraceEvent event =
                TraceEvent.scoped(
                        "WebView.APICall.AndroidX.WEB_STORAGE_DELETE_BROWSING_DATA_WITH_OPTIONS")) {
            recordApiCall(ApiCall.WEB_STORAGE_DELETE_BROWSING_DATA_WITH_OPTIONS);

            DeleteBrowsingDataOptionsConfig config = new DeleteBrowsingDataOptionsConfig(options);
            boolean hasIncluded = config.mIncludedSites != null && !config.mIncludedSites.isEmpty();
            boolean hasExcluded = config.mExcludedSites != null && !config.mExcludedSites.isEmpty();
            if (hasIncluded && hasExcluded) {
                throw new IllegalStateException("Cannot specify both included and excluded sites.");
            }

            Set<String> sites;
            boolean isPreserveMode;
            if (hasIncluded) {
                sites = config.mIncludedSites;
                isPreserveMode = false;
            } else if (hasExcluded) {
                sites = config.mExcludedSites;
                isPreserveMode = true;
            } else {
                sites = Collections.emptySet();
                isPreserveMode = true;
            }

            mWebStorageImpl.deleteBrowsingDataWithOptions(
                    sites,
                    isPreserveMode,
                    config.mStartTimeMillis,
                    config.mEndTimeMillis,
                    ignored -> callbackExecutor.execute(doneCallback));
        }
    }

    @Override
    public void getBrowsingDataSites(
            @NonNull Executor callbackExecutor,
            @NonNull
                    Consumer<List<Consumer<BiConsumer<@BrowsingDataSiteField Integer, Object>>>>
                            callback) {
        ThreadUtils.checkUiThread();
        Objects.requireNonNull(callbackExecutor, "callbackExecutor must not be null");
        Objects.requireNonNull(callback, "callback must not be null");
        try (TraceEvent event =
                TraceEvent.scoped("WebView.APICall.AndroidX.WEB_STORAGE_GET_BROWSING_DATA_SITES")) {
            recordApiCall(ApiCall.WEB_STORAGE_GET_BROWSING_DATA_SITES);
            mWebStorageImpl.getBrowsingDataSites(
                    sites -> {
                        List<Consumer<BiConsumer<@BrowsingDataSiteField Integer, Object>>>
                                serializedSites = new ArrayList<>(sites.size());
                        for (AwQuotaManagerBridge.BrowsingDataSite site : sites) {
                            serializedSites.add(
                                    fieldConsumer -> {
                                        fieldConsumer.accept(
                                                BrowsingDataSiteField.SITE, site.getSite());
                                        fieldConsumer.accept(
                                                BrowsingDataSiteField.STORAGE_SIZE_BYTES,
                                                site.getStorageSizeBytes());
                                    });
                        }
                        callbackExecutor.execute(() -> callback.accept(serializedSites));
                    });
        }
    }

    private static class DeleteBrowsingDataOptionsConfig
            implements BiConsumer<@DeleteBrowsingDataOptionsField Integer, Object> {
        private @Nullable Set<String> mIncludedSites;
        private @Nullable Set<String> mExcludedSites;
        private long mStartTimeMillis;
        private long mEndTimeMillis = Long.MAX_VALUE;

        DeleteBrowsingDataOptionsConfig(
                Consumer<BiConsumer<@DeleteBrowsingDataOptionsField Integer, Object>> options) {
            options.accept(this);
        }

        @Override
        @SuppressWarnings("unchecked") // Values cross the AndroidX boundary as raw Object.
        public void accept(@DeleteBrowsingDataOptionsField Integer key, Object value) {
            switch (key) {
                case DeleteBrowsingDataOptionsField.INCLUDED_SITES:
                    if (!(value instanceof Set<?>)) {
                        throw new IllegalArgumentException(
                                "The value for INCLUDED_SITES must be a Set<String>");
                    }
                    mIncludedSites = (Set<String>) value;
                    break;
                case DeleteBrowsingDataOptionsField.EXCLUDED_SITES:
                    if (!(value instanceof Set<?>)) {
                        throw new IllegalArgumentException(
                                "The value for EXCLUDED_SITES must be a Set<String>");
                    }
                    mExcludedSites = (Set<String>) value;
                    break;
                case DeleteBrowsingDataOptionsField.START_TIME_MILLIS:
                    if (!(value instanceof Long)) {
                        throw new IllegalArgumentException(
                                "The value for START_TIME_MILLIS must be a Long");
                    }
                    mStartTimeMillis = (Long) value;
                    break;
                case DeleteBrowsingDataOptionsField.END_TIME_MILLIS:
                    if (!(value instanceof Long)) {
                        throw new IllegalArgumentException(
                                "The value for END_TIME_MILLIS must be a Long");
                    }
                    mEndTimeMillis = (Long) value;
                    break;
                default:
                    if (key < 0) {
                        throw new UnsupportedOperationException(
                                "The current WebView version doesn't support this config: " + key);
                    }
                    // Optional field unsupported by this WebView version; safe to ignore.
            }
        }
    }
}
