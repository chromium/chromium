// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;

import java.util.ArrayList;
import java.util.List;

/** Test observer for {@link TabModel#getForegroundTabsSupplier()}. */
@NullMarked
final class TestForegroundTabObserver implements Callback<List<Tab>> {
    private final TabModel mTabModel;

    /**
     * Recorded foreground-tab lists in notification order. Each outer element corresponds to one
     * {@link #onResult(List)} callback, and the inner {@code List<Tab>} is the list of foreground
     * tabs supplied by that callback.
     */
    private final List<List<Tab>> mObservedForegroundTabs = new ArrayList<>();

    /**
     * Recorded values of {@link TabModel#getCurrentTabSupplier()} captured during each {@link
     * #onResult(List)} callback, in notification order (may contain {@code null} when no tab is
     * active).
     */
    private final List<@Nullable Tab> mObservedCurrentTabs = new ArrayList<>();

    /** Optional callback invoked during {@link #onResult(List)} to let tests assert live state. */
    private final @Nullable Runnable mOnForegroundTabsChangedCallback;

    TestForegroundTabObserver(TabModel tabModel) {
        this(tabModel, /* onForegroundTabsChangedCallback= */ null);
    }

    TestForegroundTabObserver(
            TabModel tabModel, @Nullable Runnable onForegroundTabsChangedCallback) {
        mTabModel = tabModel;
        mOnForegroundTabsChangedCallback = onForegroundTabsChangedCallback;
    }

    @Override
    public void onResult(List<Tab> foregroundTabs) {
        mObservedForegroundTabs.add(foregroundTabs);
        mObservedCurrentTabs.add(mTabModel.getCurrentTabSupplier().get());
        if (mOnForegroundTabsChangedCallback != null) {
            mOnForegroundTabsChangedCallback.run();
        }
    }

    /**
     * Returns the recorded foreground-tab lists in notification order (each outer element is one
     * {@link #onResult(List)} callback's list of foreground tabs).
     */
    List<List<Tab>> getObservedForegroundTabs() {
        return mObservedForegroundTabs;
    }

    /**
     * Returns the {@link TabModel#getCurrentTabSupplier()} values recorded during each {@link
     * #onResult(List)} callback, in notification order.
     */
    List<@Nullable Tab> getObservedCurrentTabs() {
        return mObservedCurrentTabs;
    }
}
