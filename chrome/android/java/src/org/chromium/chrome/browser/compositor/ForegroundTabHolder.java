// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import android.view.View;
import android.view.ViewGroup;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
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
 * <p>{@link CompositorViewHolder} creates a holder when a tab becomes a foreground tab. When the
 * tab stops being one, it calls {@link #clearViewStateListener()} and drops the holder.
 */
@NullMarked
final class ForegroundTabHolder {
    private final Tab mTab;
    private final ViewGroup.OnHierarchyChangeListener mHierarchyChangeListener;
    private final EventOffsetHandler mEventOffsetHandler;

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
     * Tracks the view of {@code tab} and, if the tab has a ContentView, adds the listeners to it.
     *
     * @param tab The foreground tab.
     * @param hierarchyChangeListener Notified when a view is added to or removed from the tab's
     *     ContentView.
     * @param eventOffsetHandler Handles the offsets of drag events for the tab's ContentView.
     */
    ForegroundTabHolder(
            Tab tab,
            ViewGroup.OnHierarchyChangeListener hierarchyChangeListener,
            EventOffsetHandler eventOffsetHandler) {
        mTab = tab;
        mHierarchyChangeListener = hierarchyChangeListener;
        mEventOffsetHandler = eventOffsetHandler;
        mTrackedTabView = mTab.getView();
        setViewStateListener();
    }

    /** Returns the foreground tab that this holder keeps states for. */
    Tab getTab() {
        return mTab;
    }

    /** Returns the tracked view of the tab. See {@link #mTrackedTabView}. */
    @Nullable View getTrackedTabView() {
        return mTrackedTabView;
    }

    /** Tracks the view that the tab has now. Call this after the tab swapped its view. */
    void updateTrackedTabView() {
        mTrackedTabView = mTab.getView();
    }

    /**
     * Removes the listeners from the tracked ContentView and stops deferring its keep-screen-on
     * changes. Call this when the tab stops being a foreground tab.
     */
    void clearViewStateListener() {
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
        ContentView contentView = mTab.getContentView();
        if (contentView == null) return;
        contentView.addOnHierarchyChangeListener(mHierarchyChangeListener);
        contentView.setEventOffsetHandlerForDragDrop(mEventOffsetHandler);
        mTrackedContentView = contentView;
    }
}
