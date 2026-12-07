// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import android.view.View;
import android.view.ViewGroup;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.ui.base.EventOffsetHandler;

/**
 * Holds the states that {@link CompositorViewHolder} keeps for one foreground tab. A foreground tab
 * is a tab whose view {@link CompositorViewHolder} shows.
 *
 * <p>Only states that belong to one foreground tab live here. States that belong to {@link
 * CompositorViewHolder} as a whole stay in that class. Split View shows two tabs at once, so the
 * states in this class are needed once per foreground tab. See
 * //chrome/browser/ui/android/split_view/README.md.
 *
 * <p>{@link CompositorViewHolder} keeps a holder for as long as it lives. It calls {@link
 * #setTab(Tab)} when the foreground tab changes. The holder has no tab while {@link
 * CompositorViewHolder} shows none.
 */
@NullMarked
final class ForegroundTabHolder {
    private final TabObserver mTabObserver;
    private final ViewGroup.OnHierarchyChangeListener mHierarchyChangeListener;
    private final EventOffsetHandler mEventOffsetHandler;

    /** The foreground tab, or null while {@link CompositorViewHolder} shows no tab. */
    private @Nullable Tab mTab;

    /**
     * The view of {@link #mTab} that {@link CompositorViewHolder} last tracked to attach as its
     * child. Stored separately from {@link Tab#getView()} because a tab can swap its view in place,
     * e.g. from a native page to a ContentView. The previously attached view then stays a child of
     * {@link CompositorViewHolder} until {@link CompositorViewHolder} removes it.
     */
    private @Nullable View mTrackedTabView;

    /**
     * The ContentView that has {@link #mHierarchyChangeListener}, {@link #mEventOffsetHandler} and
     * the keep-screen-on deferral state. Stored separately from {@link Tab#getContentView()} so
     * that these can still be cleaned up if the ContentView of {@link #mTab} is cleared or replaced
     * first.
     */
    private @Nullable ContentView mTrackedContentView;

    /**
     * Creates a holder that has no tab.
     *
     * @param tabObserver Observes the foreground tab.
     * @param hierarchyChangeListener Notified when a view is added to or removed from the
     *     ContentView of the foreground tab.
     * @param eventOffsetHandler Handles the offsets of drag events for the ContentView of the
     *     foreground tab.
     */
    ForegroundTabHolder(
            TabObserver tabObserver,
            ViewGroup.OnHierarchyChangeListener hierarchyChangeListener,
            EventOffsetHandler eventOffsetHandler) {
        mTabObserver = tabObserver;
        mHierarchyChangeListener = hierarchyChangeListener;
        mEventOffsetHandler = eventOffsetHandler;
    }

    /**
     * Sets the foreground tab. Moves the tab observer from the previous tab to {@code tab}. Removes
     * the listeners from the ContentView of the previous tab and stops deferring its keep-screen-on
     * changes. Then tracks the view of {@code tab} and, if the tab has a ContentView, adds the
     * listeners to it.
     *
     * @param tab The new foreground tab, or null if no tab is shown.
     */
    void setTab(@Nullable Tab tab) {
        if (mTab != null) mTab.removeObserver(mTabObserver);
        if (tab != null) tab.addObserver(mTabObserver);
        clearViewStateListener();
        mTab = tab;
        mTrackedTabView = tab != null ? tab.getView() : null;
        setViewStateListener();
    }

    /** Returns the foreground tab that this holder keeps states for, or null if it has none. */
    @Nullable Tab getTab() {
        return mTab;
    }

    /** Returns the tracked view of the tab. See {@link #mTrackedTabView}. */
    @Nullable View getTrackedTabView() {
        return mTrackedTabView;
    }

    /** Tracks the view that the tab has now. Call this after the tab swapped its view. */
    void updateTrackedTabView() {
        mTrackedTabView = mTab != null ? mTab.getView() : null;
    }

    /**
     * Removes the listeners from the tracked ContentView and stops deferring its keep-screen-on
     * changes.
     */
    private void clearViewStateListener() {
        if (mTrackedContentView == null) return;
        mTrackedContentView.removeOnHierarchyChangeListener(mHierarchyChangeListener);
        mTrackedContentView.setDeferKeepScreenOnChanges(false);
        mTrackedContentView.setEventOffsetHandlerForDragDrop(null);
        mTrackedContentView = null;
    }

    /** See {@link ContentView#setDeferKeepScreenOnChanges(boolean)}. */
    void setDeferKeepScreenOnChanges(boolean deferKeepScreenOnChanges) {
        if (mTrackedContentView == null) return;
        mTrackedContentView.setDeferKeepScreenOnChanges(deferKeepScreenOnChanges);
    }

    /** Adds the listeners to the tab's ContentView, if it has one, and tracks that ContentView. */
    private void setViewStateListener() {
        assert mTrackedContentView == null;
        if (mTab == null) return;
        ContentView contentView = mTab.getContentView();
        if (contentView == null) return;
        contentView.addOnHierarchyChangeListener(mHierarchyChangeListener);
        contentView.setEventOffsetHandlerForDragDrop(mEventOffsetHandler);
        mTrackedContentView = contentView;
    }
}
