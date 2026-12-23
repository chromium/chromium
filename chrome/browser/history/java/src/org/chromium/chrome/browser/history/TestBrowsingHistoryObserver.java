// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.history;

import org.chromium.base.test.util.CallbackHelper;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.history.HistoryProvider.BrowsingHistoryObserver;

import java.util.List;

/**
 * Testing class used to store history requests for further examination. For now only stores one
 * request at a time but is easily extensible.
 */
@NullMarked
public class TestBrowsingHistoryObserver implements BrowsingHistoryObserver {
    private @Nullable List<HistoryItem> mHistory;
    private boolean mHasMorePotentialMatches;
    private int mHistoryDeletedCount;
    private boolean mHasOtherFormsCalled;
    private boolean mHasOtherForms;
    private @Nullable List<String> mAppIds;
    private final CallbackHelper mQueryCallback;

    public TestBrowsingHistoryObserver() {
        mQueryCallback = new CallbackHelper();
    }

    @Override
    public void onQueryHistoryComplete(List<HistoryItem> items, boolean hasMorePotentialMatches) {
        mHistory = items;
        mHasMorePotentialMatches = hasMorePotentialMatches;
        mQueryCallback.notifyCalled();
    }

    @Override
    public void onHistoryDeleted() {
        mHistoryDeletedCount++;
    }

    @Override
    public void hasOtherFormsOfBrowsingData(boolean hasOtherForms) {
        mHasOtherFormsCalled = true;
        mHasOtherForms = hasOtherForms;
    }

    @Override
    public void onQueryAppsComplete(List<String> items) {
        mAppIds = items;
    }

    /**
     * Simple accessor to the internal CallbackHelper.
     *
     * @return The {@link CallbackHelper} notified when a query is completed.
     */
    public CallbackHelper getQueryCallback() {
        return mQueryCallback;
    }

    /**
     * Used to retrieve the results for the latest history query made.
     *
     * @return A list of {@link HistoryItem} ordered from latest to oldest.
     */
    public @Nullable List<HistoryItem> getHistoryQueryResults() {
        return mHistory;
    }

    /**
     * @return Whether the latest history query reported more potential matches.
     */
    public boolean hasMorePotentialMatches() {
        return mHasMorePotentialMatches;
    }

    /**
     * @return The number of times {@link #onHistoryDeleted()} has been called.
     */
    public int getHistoryDeletedCount() {
        return mHistoryDeletedCount;
    }

    /**
     * @return Whether {@link #hasOtherFormsOfBrowsingData(boolean)} has been called.
     */
    public boolean hasOtherFormsOfBrowsingDataCalled() {
        return mHasOtherFormsCalled;
    }

    /**
     * @return The latest value passed to {@link #hasOtherFormsOfBrowsingData(boolean)}.
     */
    public boolean getLastHasOtherForms() {
        return mHasOtherForms;
    }

    /**
     * @return The latest list of app IDs passed to {@link #onQueryAppsComplete(List)}.
     */
    public @Nullable List<String> getAppIds() {
        return mAppIds;
    }
}
