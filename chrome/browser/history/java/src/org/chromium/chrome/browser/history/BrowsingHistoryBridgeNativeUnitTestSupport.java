// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JniType;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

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
    private void queryHistoryContinuation() {
        mBridge.queryHistoryContinuation();
    }

    @CalledByNativeForTesting
    private void markItemForRemoval(
            @JniType("GURL") GURL url,
            @JniType("std::vector<GURL>") List<GURL> entryUrls,
            @JniType("std::vector<int64_t>") long[] entryTimestamps) {
        assert entryUrls.size() == entryTimestamps.length;
        Map<GURL, long[]> allTimestamps = new HashMap<>();
        for (int i = 0; i < entryUrls.size(); i++) {
            allTimestamps.put(entryUrls.get(i), new long[] {entryTimestamps[i]});
        }
        HistoryItem item =
                new HistoryItem(
                        url,
                        /* domain= */ "",
                        /* title= */ "",
                        /* appId= */ null,
                        /* mostRecentJavaTimestamp= */ 0L,
                        allTimestamps,
                        /* blockedVisit= */ false,
                        /* isActorVisit= */ false);
        mBridge.markItemForRemoval(item);
    }

    @CalledByNativeForTesting
    private void removeItems() {
        mBridge.removeItems();
    }

    @CalledByNativeForTesting
    private void queryApps() {
        mBridge.queryApps();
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
    private @JniType("std::u16string") String getDomain(int index) {
        return getItem(index).getDomain();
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
    private long getTimestamp(int index) {
        return getItem(index).getTimestamp();
    }

    @CalledByNativeForTesting
    private @JniType("std::vector<GURL>") List<GURL> getTimestampUrls(int index) {
        return new ArrayList<>(getItem(index).getAllTimestamps().keySet());
    }

    @CalledByNativeForTesting
    private @JniType("std::vector<int64_t>") long[] getTimestampsForUrl(
            int index, @JniType("GURL") GURL url) {
        long[] timestamps = getItem(index).getAllTimestamps().get(url);
        return timestamps == null ? new long[0] : timestamps;
    }

    @CalledByNativeForTesting
    private boolean isActorVisit(int index) {
        return getItem(index).isActorVisit();
    }

    @CalledByNativeForTesting
    private int getQueryCompleteCount() {
        return mObserver.getQueryCallback().getCallCount();
    }

    @CalledByNativeForTesting
    private boolean hasMorePotentialMatches() {
        return mObserver.hasMorePotentialMatches();
    }

    @CalledByNativeForTesting
    private int getHistoryDeletedCount() {
        return mObserver.getHistoryDeletedCount();
    }

    @CalledByNativeForTesting
    private boolean hasOtherFormsOfBrowsingDataCalled() {
        return mObserver.hasOtherFormsOfBrowsingDataCalled();
    }

    @CalledByNativeForTesting
    private boolean getLastHasOtherForms() {
        return mObserver.getLastHasOtherForms();
    }

    @CalledByNativeForTesting
    private @JniType("std::optional<std::vector<std::string>>") @Nullable List<String> getAppIds() {
        return mObserver.getAppIds();
    }

    @CalledByNativeForTesting
    private void getLastVisitToHostBeforeRecentNavigations(
            @JniType("std::string") String hostName, Callback<Long> callback) {
        mBridge.getLastVisitToHostBeforeRecentNavigations(hostName, callback);
    }

    @CalledByNativeForTesting
    private void openCriticalActionConversation(
            @JniType("std::string") String criticalActionId, Callback<Integer> callback) {
        mBridge.openCriticalActionConversation(criticalActionId, /* tab= */ null, callback);
    }

    private HistoryItem getItem(int index) {
        List<HistoryItem> items = mObserver.getHistoryQueryResults();
        assert items != null;
        return items.get(index);
    }
}
