// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.url.GURL;

import java.util.List;

/**
 * Supports {@code browsing_history_bridge_unittest.cc} by wrapping a real Java {@link
 * BrowsingHistoryBridge} and {@link TestBrowsingHistoryObserver} behind typed JNI methods.
 */
@NullMarked
final class BrowsingHistoryBridgeNativeUnitTestSupport {
    private final BrowsingHistoryBridge mBridge;
    private final TestBrowsingHistoryObserver mObserver = new TestBrowsingHistoryObserver();

    @CalledByNativeForTesting
    private BrowsingHistoryBridgeNativeUnitTestSupport(Profile profile) {
        mBridge = new BrowsingHistoryBridge(profile);
        mBridge.setObserver(mObserver);
    }

    @CalledByNativeForTesting
    private void destroy() {
        mBridge.destroy();
    }

    @CalledByNativeForTesting
    private void queryHistory(
            @JniType("std::u16string") String query,
            @JniType("std::optional<std::string>") @Nullable String appId,
            @JniType("std::optional<std::string>") @Nullable String hostName,
            @JniType("std::vector<std::string>") List<String> clientIds,
            boolean includeUserVisits,
            boolean includeActorVisits,
            long beginTimeMs,
            long endTimeMs) {
        QueryOptions options =
                new QueryOptions(
                        appId,
                        hostName,
                        clientIds,
                        includeUserVisits,
                        includeActorVisits,
                        beginTimeMs,
                        endTimeMs);
        mBridge.queryHistory(query, options);
    }

    @CalledByNativeForTesting
    private int getResultCount() {
        List<HistoryItem> items = mObserver.getHistoryQueryResults();
        return items == null ? 0 : items.size();
    }

    @CalledByNativeForTesting
    private @JniType("GURL") GURL getUrl(int index) {
        return getItem(index).getUrl();
    }

    @CalledByNativeForTesting
    private @JniType("std::u16string") String getTitle(int index) {
        return getItem(index).getTitle();
    }

    @CalledByNativeForTesting
    private @JniType("std::optional<std::string>") @Nullable String getAppId(int index) {
        return getItem(index).getAppId();
    }

    @CalledByNativeForTesting
    private boolean isActorVisit(int index) {
        return getItem(index).isActorVisit();
    }

    private HistoryItem getItem(int index) {
        List<HistoryItem> items = mObserver.getHistoryQueryResults();
        assert items != null;
        return items.get(index);
    }
}
