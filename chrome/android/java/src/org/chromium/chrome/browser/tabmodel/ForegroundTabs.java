// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.chromium.build.NullUtil.assumeNonNull;

import androidx.annotation.IntDef;

import com.google.errorprone.annotations.RestrictedApi;

import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.LookAheadObservableSupplier;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.split_tabs.SplitTabId;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.Collections;
import java.util.List;

/**
 * Tracks the foreground tab(s) in a {@link TabModel}.
 *
 * <p>Foreground tabs are the tab(s) shown in the foreground when the {@link TabModel} is active (as
 * opposed to background tabs in the tab strip).
 *
 * <p>In single-tab mode, there is at most one foreground tab, which is the active (current) tab.
 *
 * <p>With Split View, all tabs in the active tab's Split View are in the foreground while only one
 * of them is the active (current) tab.
 *
 * <p>This class is an internal helper for {@link TabCollectionTabModelImpl} (external callers
 * should observe {@link TabModel} directly). It is a separate package-private top-level class
 * rather than a nested class of {@link TabCollectionTabModelImpl} so that {@link
 * TabCollectionTabModelImpl} cannot directly access its {@code private} fields and bypass its
 * update invariants.
 */
@NullMarked
final class ForegroundTabs {
    /** Result of {@link #updateNow(Tab, boolean)}. */
    @IntDef({
        UpdateResult.MULTI_SELECTION_UNCHANGED,
        UpdateResult.MULTI_SELECTION_CLEARED,
    })
    @Target(ElementType.TYPE_USE)
    @Retention(RetentionPolicy.SOURCE)
    @interface UpdateResult {
        /** Multi-selection was not cleared during the update. */
        int MULTI_SELECTION_UNCHANGED = 0;

        /** Multi-selection was silently cleared during the update. */
        int MULTI_SELECTION_CLEARED = 1;
    }

    /**
     * Callback interface to enforce the invariant that any non-empty multi-selection set always
     * includes the foreground tab(s).
     *
     * <p>TODO(crbug.com/585322252): Check all foreground tabs in a Split View once Split View
     * multi-selection is supported (currently only checks the active tab).
     */
    @FunctionalInterface
    interface MultiSelectionClearer {
        /**
         * Clears multi-selection silently if {@code tab} is not in it.
         *
         * @param tab The tab to check for membership in the multi-selection set.
         * @return Whether multi-selection was cleared.
         */
        boolean clearUnlessContains(@Nullable Tab tab);
    }

    /** Callback interface to look up {@link SplitTabData} for a {@link SplitTabId}. */
    @FunctionalInterface
    interface SplitTabDataProvider {
        /**
         * Returns the {@link SplitTabData} for {@code splitTabId}, or {@code null} if not found.
         *
         * @param splitTabId The {@link SplitTabId} to look up.
         */
        @Nullable SplitTabData get(SplitTabId splitTabId);
    }

    private final MultiSelectionClearer mMultiSelectionClearer;
    private final SplitTabDataProvider mSplitTabDataProvider;
    private final SettableLookAheadObservableSupplier<Tab> mActiveTabSupplier =
            new SettableLookAheadObservableSupplier<>();
    private final SettableNonNullObservableSupplier<List<Tab>> mForegroundTabsSupplier =
            ObservableSuppliers.createNonNull(Collections.emptyList());

    @RestrictedApi(
            explanation = "Should only be instantiated by TabCollectionTabModelImpl.",
            allowedOnPath = ".*/TabCollectionTabModelImpl\\.java$")
    ForegroundTabs(
            MultiSelectionClearer multiSelectionClearer,
            SplitTabDataProvider splitTabDataProvider) {
        mMultiSelectionClearer = multiSelectionClearer;
        mSplitTabDataProvider = splitTabDataProvider;
    }

    @Nullable Tab getActiveTab() {
        return mActiveTabSupplier.get();
    }

    LookAheadObservableSupplier<Tab> getActiveTabSupplier() {
        return mActiveTabSupplier;
    }

    NonNullObservableSupplier<List<Tab>> getForegroundTabsSupplier() {
        return mForegroundTabsSupplier;
    }

    /**
     * Notifies look-ahead observers that the foreground tab(s) is/are about to change.
     *
     * <p>Currently, only the active tab supports look-ahead observers.
     *
     * @param nextActiveTab The tab that will become the active tab.
     */
    void willUpdate(@Nullable Tab nextActiveTab) {
        mActiveTabSupplier.willSet(nextActiveTab);
    }

    /** Calls {@link #updateNow(Tab, boolean)} with {@code allowClearingMultiSelection = true}. */
    @UpdateResult
    int updateNow(@Nullable Tab activeTab) {
        return updateNow(activeTab, /* allowClearingMultiSelection= */ true);
    }

    /**
     * Immediately updates the foreground tabs.
     *
     * @param activeTab The active tab.
     * @param allowClearingMultiSelection Whether to silently clear multi-selection first if {@code
     *     activeTab} is not in it. See {@link MultiSelectionClearer}.
     * @return An {@link UpdateResult} indicating whether multi-selection was cleared because of the
     *     update.
     */
    @UpdateResult
    int updateNow(@Nullable Tab activeTab, boolean allowClearingMultiSelection) {
        boolean cleared =
                allowClearingMultiSelection
                        && mMultiSelectionClearer.clearUnlessContains(activeTab);
        mActiveTabSupplier.set(activeTab);
        updateForegroundTabs();
        return cleared
                ? UpdateResult.MULTI_SELECTION_CLEARED
                : UpdateResult.MULTI_SELECTION_UNCHANGED;
    }

    private void updateForegroundTabs() {
        Tab activeTab = mActiveTabSupplier.get();
        SplitTabId splitTabId = activeTab != null ? activeTab.getSplitTabId() : null;

        List<Tab> foregroundTabs;
        if (activeTab == null) {
            foregroundTabs = Collections.emptyList();
        } else if (splitTabId == null) {
            foregroundTabs = List.of(activeTab);
        } else {
            SplitTabData splitTabData = assumeNonNull(mSplitTabDataProvider.get(splitTabId));
            assert splitTabData.tabs.size() == 2;
            assert splitTabData.tabs.contains(activeTab);
            foregroundTabs = splitTabData.tabs;
        }

        // Check equality before calling set() so we do not replace mForegroundTabsSupplier's value
        // with a different List instance that has identical contents.
        if (!mForegroundTabsSupplier.get().equals(foregroundTabs)) {
            mForegroundTabsSupplier.set(foregroundTabs);
        }
    }
}
