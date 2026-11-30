// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.text.TextUtils;

import org.chromium.base.Callback;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.critical_actions.OpenConversationResult;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;
import java.util.Locale;

/** Stubs out the backends used by the native Android browsing history manager. */
@NullMarked
public class StubbedHistoryProvider implements HistoryProvider {
    public final CallbackHelper markItemForRemovalCallback = new CallbackHelper();
    public final CallbackHelper removeItemsCallback = new CallbackHelper();
    public final CallbackHelper openCriticalActionConversationCallback = new CallbackHelper();

    private @Nullable BrowsingHistoryObserver mObserver;
    private final List<HistoryItem> mItems = new ArrayList<>();
    private final List<HistoryItem> mSearchItems = new ArrayList<>();
    private final List<HistoryItem> mRemovedItems = new ArrayList<>();

    /** The exclusive end position for the last query. */
    private int mLastQueryEndPosition;

    private @Nullable String mLastQuery;
    private int mPaging = 5;

    private boolean mQueryAppsTriggered;
    private @Nullable QueryOptions mLastQueryOptions;
    private @OpenConversationResult int mOpenConversationResult = OpenConversationResult.SUCCESS;
    private @Nullable String mLastOpenedCriticalActionId;
    private @Nullable Tab mLastOpenedCriticalActionTab;

    @Override
    public void setObserver(BrowsingHistoryObserver observer) {
        mObserver = observer;
    }

    @Override
    public void queryHistory(String query, QueryOptions options) {
        mLastQueryOptions = options;
        mLastQueryEndPosition = 0;
        mLastQuery = options.hostName != null ? options.hostName : query;
        queryHistoryContinuation();
    }

    /** Returns the options passed to the last {@link #queryHistory} call. */
    public @Nullable QueryOptions getLastQueryOptions() {
        return mLastQueryOptions;
    }

    @Override
    public void queryHistoryContinuation() {
        // Simulate basic paging to facilitate testing loading more items.

        boolean isSearch = !TextUtils.isEmpty(mLastQuery);
        if (!isSearch) {
            mSearchItems.clear();
        } else if (mLastQueryEndPosition == 0) {
            mSearchItems.clear();
            // Start a new search; simulate basic search.
            String lastQuery = assumeNonNull(mLastQuery).toLowerCase(Locale.getDefault());
            mLastQuery = lastQuery;
            for (HistoryItem item : mItems) {
                if (mLastQueryOptions != null && mLastQueryOptions.hostName != null) {
                    if (item.getUrl()
                            .getHost()
                            .toLowerCase(Locale.getDefault())
                            .equals(lastQuery)) {
                        mSearchItems.add(item);
                    }
                } else if (item.getUrl()
                                .getSpec()
                                .toLowerCase(Locale.getDefault())
                                .contains(lastQuery)
                        || item.getTitle().toLowerCase(Locale.getDefault()).contains(lastQuery)) {
                    mSearchItems.add(item);
                }
            }
        }

        int queryStartPosition = mLastQueryEndPosition;
        int queryStartPositionPlusPaging = mLastQueryEndPosition + mPaging;

        List<HistoryItem> targetItems = isSearch ? mSearchItems : mItems;
        boolean hasMoreItems = queryStartPositionPlusPaging < targetItems.size();
        int queryEndPosition = hasMoreItems ? queryStartPositionPlusPaging : targetItems.size();

        mLastQueryEndPosition = queryEndPosition;

        List<HistoryItem> items = targetItems.subList(queryStartPosition, queryEndPosition);
        assumeNonNull(mObserver).onQueryHistoryComplete(items, hasMoreItems);
    }

    @Override
    public void queryApps() {
        mQueryAppsTriggered = true;
    }

    public boolean isQueryAppsTriggered() {
        return mQueryAppsTriggered;
    }

    @Override
    public void queryClients() {}

    @Override
    public void queryTimePeriodOptions() {}

    @Override
    public void getLastVisitToHostBeforeRecentNavigations(
            String hostName, Callback<Long> callback) {
        long timestamp = 0;
        if (mItems.size() > 0) {
            Collections.sort(
                    mItems,
                    new Comparator<>() {
                        @Override
                        public int compare(HistoryItem lhs, HistoryItem rhs) {
                            long timeDelta = lhs.getTimestamp() - rhs.getTimestamp();
                            if (timeDelta > 0) {
                                return -1;
                            } else if (timeDelta == 0) {
                                return 0;
                            } else {
                                return 1;
                            }
                        }
                    });
            timestamp = mItems.get(0).getTimestamp();
        }
        callback.onResult(Long.valueOf(timestamp));
    }

    @Override
    public void markItemForRemoval(HistoryItem item) {
        mRemovedItems.add(item);
        markItemForRemovalCallback.notifyCalled();
    }

    @Override
    public void removeItems() {
        for (HistoryItem item : mRemovedItems) {
            mItems.remove(item);
        }
        mRemovedItems.clear();
        removeItemsCallback.notifyCalled();
        assumeNonNull(mObserver).onHistoryDeleted();
    }

    @Override
    public void openCriticalActionConversation(
            String criticalActionId,
            @Nullable Tab tab,
            Callback<@OpenConversationResult Integer> callback) {
        mLastOpenedCriticalActionId = criticalActionId;
        mLastOpenedCriticalActionTab = tab;
        callback.onResult(mOpenConversationResult);
        openCriticalActionConversationCallback.notifyCalled();
    }

    public void setOpenConversationResult(@OpenConversationResult int result) {
        mOpenConversationResult = result;
    }

    public @Nullable String getLastOpenedCriticalActionId() {
        return mLastOpenedCriticalActionId;
    }

    public @Nullable Tab getLastOpenedCriticalActionTab() {
        return mLastOpenedCriticalActionTab;
    }

    @Override
    public void destroy() {}

    public void addItem(HistoryItem item) {
        mItems.add(item);
    }

    public void removeItem(HistoryItem item) {
        mItems.remove(item);
    }

    public void setPaging(int paging) {
        mPaging = paging;
    }

    public int getPaging() {
        return mPaging;
    }

    public static HistoryItem createHistoryItem(int which, long timestamp) {
        return createHistoryItem(which, timestamp, which == 5, false);
    }

    /**
     * @param which Which history item to create.
     * @param timestamp The timestamp for the item.
     * @param blockedVisit Whether the visit was blocked.
     * @param isActorVisit Whether the visit was actor initiated.
     * @return A new HistoryItem.
     */
    public static HistoryItem createHistoryItem(
            int which, long timestamp, boolean blockedVisit, boolean isActorVisit) {
        long[] nativeTimestamps = {timestamp * 1000};
        String appId = null;
        return switch (which) {
            case 0 ->
                    new HistoryItem(
                            JUnitTestGURLs.SEARCH_URL,
                            "www.google.com",
                            "Google",
                            appId,
                            timestamp,
                            nativeTimestamps,
                            blockedVisit,
                            isActorVisit);
            case 1 ->
                    new HistoryItem(
                            JUnitTestGURLs.EXAMPLE_URL,
                            "www.example.com",
                            "Foo",
                            appId,
                            timestamp,
                            nativeTimestamps,
                            blockedVisit,
                            isActorVisit);
            case 2 ->
                    new HistoryItem(
                            JUnitTestGURLs.URL_1,
                            "www.one.com",
                            "Bar",
                            appId,
                            timestamp,
                            nativeTimestamps,
                            blockedVisit,
                            isActorVisit);
            case 3 ->
                    new HistoryItem(
                            JUnitTestGURLs.URL_2,
                            "www.two.com",
                            "News",
                            appId,
                            timestamp,
                            nativeTimestamps,
                            blockedVisit,
                            isActorVisit);
            case 4 ->
                    new HistoryItem(
                            JUnitTestGURLs.URL_3,
                            "www.three.com",
                            "Engineering",
                            appId,
                            timestamp,
                            nativeTimestamps,
                            blockedVisit,
                            isActorVisit);
            case 5 ->
                    new HistoryItem(
                            JUnitTestGURLs.INITIAL_URL,
                            "initial.com",
                            "Cannot Visit",
                            appId,
                            timestamp,
                            nativeTimestamps,
                            blockedVisit,
                            isActorVisit);
            default -> throw new IllegalArgumentException("Unknown history item: " + which);
        };
    }
}
