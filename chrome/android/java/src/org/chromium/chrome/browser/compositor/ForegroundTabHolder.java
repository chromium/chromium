// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import android.graphics.RectF;
import android.view.View;
import android.view.ViewGroup;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.EventForwarder;
import org.chromium.ui.base.EventOffsetHandler;
import org.chromium.ui.mojom.VirtualKeyboardMode;

/**
 * Holds the states that {@link CompositorViewHolder} keeps for one foreground tab. A foreground tab
 * is a tab whose view {@link CompositorViewHolder} shows.
 *
 * <p>Only states that belong to one foreground tab live here. States that belong to {@link
 * CompositorViewHolder} as a whole stay in that class. Split View shows two tabs at once, so the
 * states in this class are needed once per foreground tab. See
 * //chrome/browser/ui/android/split_view/README.md.
 *
 * <p>{@link CompositorViewHolder} keeps its holders for as long as it lives. It calls {@link
 * #setTab(Tab)} on a holder when the foreground tab of that holder changes. A holder has no tab
 * while {@link CompositorViewHolder} shows no tab for it.
 *
 * <p>The holder observes its tab. It tells its {@link Listener} about the events that {@link
 * CompositorViewHolder} acts on.
 */
@NullMarked
final class ForegroundTabHolder {
    /** Notified of the events of the foreground tab that {@link CompositorViewHolder} acts on. */
    interface Listener {
        /** See {@link TabObserver#onContentChanged(Tab)}. */
        void onContentChanged();

        /**
         * See {@link TabObserver#onWillShowBrowserControls(Tab, boolean)}. {@code tab} is the
         * foreground tab that this call is for. A listener of more than one ForegroundTabHolder
         * needs it to tell the tabs apart.
         */
        void onWillShowBrowserControls(Tab tab, boolean viewTransitionOptIn);

        /**
         * Called when the page of the foreground tab changes its virtual keyboard mode, and when a
         * navigation to a new document commits in the foreground tab.
         *
         * @param tab The foreground tab that this call is for. A listener of more than one
         *     ForegroundTabHolder needs it to tell the tabs apart.
         * @param mode The virtual keyboard mode of {@code tab}.
         */
        void onVirtualKeyboardModeChanged(Tab tab, @VirtualKeyboardMode.EnumType int mode);

        /**
         * Called when the foreground tab is hidden. The holder has cleared its scrolling and touch
         * state before this call.
         */
        void onHidden();

        /**
         * Called when the content of the foreground tab starts or stops scrolling, and when a touch
         * on it starts or ends.
         */
        void onMotionStateChanged();

        /**
         * Called when the content of the foreground tab stops scrolling, after {@link
         * #onMotionStateChanged()}.
         */
        void onContentViewScrollingStopped();
    }

    /**
     * Provides the viewport that the holder offsets the touch, hover and drag events for the
     * foreground tab by.
     */
    @FunctionalInterface
    interface ViewportProvider {
        /**
         * Gets the viewport of the layout that {@link CompositorViewHolder} shows, in pixels.
         *
         * @param outRect Receives the viewport. Stays as it is if there is no viewport yet.
         */
        void getViewportPixel(RectF outRect);
    }

    private final Listener mListener;
    private final ViewGroup.OnHierarchyChangeListener mHierarchyChangeListener;
    private final ViewportProvider mViewportProvider;

    /**
     * Observes the foreground tab. Keeps {@link #mContentViewScrolling} and {@link #mInTouch} up to
     * date, and tells {@link #mListener} about the events that {@link CompositorViewHolder} acts
     * on.
     */
    private final TabObserver mTabObserver =
            new TabObserver() {
                @Override
                public void onContentChanged(Tab tab) {
                    mListener.onContentChanged();
                }

                @Override
                public void onContentViewScrollingStateChanged(boolean scrolling) {
                    mContentViewScrolling = scrolling;
                    mListener.onMotionStateChanged();
                    if (!scrolling) mListener.onContentViewScrollingStopped();
                }

                @Override
                public void onWillShowBrowserControls(Tab tab, boolean viewTransitionOptIn) {
                    mListener.onWillShowBrowserControls(tab, viewTransitionOptIn);
                }

                @Override
                public void onVirtualKeyboardModeChanged(
                        Tab tab, @VirtualKeyboardMode.EnumType int mode) {
                    mListener.onVirtualKeyboardModeChanged(tab, mode);
                }

                @Override
                public void onDidFinishNavigationInPrimaryMainFrame(
                        Tab tab, NavigationHandle navigation) {
                    if (!navigation.isSameDocument() && navigation.hasCommitted()) {
                        WebContents webContents = tab.getWebContents();
                        assert webContents != null;
                        mListener.onVirtualKeyboardModeChanged(
                                tab, webContents.getVirtualKeyboardMode());
                    }
                }

                @Override
                public void onTouchDown() {
                    mInTouch = true;
                    mListener.onMotionStateChanged();
                }

                @Override
                public void onTouchUp() {
                    mInTouch = false;
                    mListener.onMotionStateChanged();
                }

                @Override
                public void onHidden(Tab tab, @TabHidingType int reason) {
                    resetMotionState();
                    mListener.onHidden();
                }
            };

    /**
     * Offsets the touch, hover and drag events for the foreground tab by the left and top of the
     * viewport. It sets the offsets on the EventForwarder of the foreground tab.
     */
    private final EventOffsetHandler mEventOffsetHandler =
            new EventOffsetHandler(
                    new EventOffsetHandler.EventOffsetHandlerDelegate() {
                        // Cache objects that should not be created frequently.
                        private final RectF mCacheViewport = new RectF();

                        @Override
                        public float getLeft() {
                            mViewportProvider.getViewportPixel(mCacheViewport);
                            return mCacheViewport.left;
                        }

                        @Override
                        public float getTop() {
                            mViewportProvider.getViewportPixel(mCacheViewport);
                            return mCacheViewport.top;
                        }

                        @Override
                        public void setCurrentTouchEventOffsets(float left, float top) {
                            EventForwarder forwarder = getEventForwarder();
                            if (forwarder != null) {
                                forwarder.setCurrentTouchOffsetX(left);
                                forwarder.setCurrentTouchOffsetY(top);
                            }
                        }

                        @Override
                        public void setCurrentDragEventOffsets(float dx, float dy) {
                            EventForwarder forwarder = getEventForwarder();
                            if (forwarder != null) forwarder.setDragDispatchingOffset(dx, dy);
                        }

                        private @Nullable EventForwarder getEventForwarder() {
                            if (mTab == null) return null;
                            WebContents webContents = mTab.getWebContents();
                            if (webContents == null) return null;
                            return webContents.getEventForwarder();
                        }
                    });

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

    /** Whether the content of the foreground tab is scrolling. */
    private boolean mContentViewScrolling;

    /** Whether a touch on the content of the foreground tab is in progress. */
    private boolean mInTouch;

    /**
     * The virtual keyboard state of the foreground tab. {@link #setTab(Tab)} tells it when the
     * foreground tab changes.
     */
    private final VirtualKeyboardState mVirtualKeyboardState = new VirtualKeyboardState();

    /**
     * Creates a holder that has no tab.
     *
     * @param listener Notified of the events of the foreground tab.
     * @param hierarchyChangeListener Notified when a view is added to or removed from the
     *     ContentView of the foreground tab.
     * @param viewportProvider Provides the viewport that the events for the foreground tab are
     *     offset by.
     */
    ForegroundTabHolder(
            Listener listener,
            ViewGroup.OnHierarchyChangeListener hierarchyChangeListener,
            ViewportProvider viewportProvider) {
        mListener = listener;
        mHierarchyChangeListener = hierarchyChangeListener;
        mViewportProvider = viewportProvider;
    }

    /**
     * Sets the foreground tab. Moves the tab observer from the previous tab to {@code tab} and
     * resets the scrolling and touch state. Removes the listeners from the ContentView of the
     * previous tab and stops deferring its keep-screen-on changes. Then tracks the view of {@code
     * tab} and, if the tab has a ContentView, adds the listeners to it.
     *
     * <p>Also tells the {@link VirtualKeyboardState} that the foreground tab changed.
     *
     * @param tab The new foreground tab, or null if no tab is shown.
     */
    void setTab(@Nullable Tab tab) {
        if (mTab != null) mTab.removeObserver(mTabObserver);
        if (tab != null) tab.addObserver(mTabObserver);
        resetMotionState();
        mVirtualKeyboardState.onTabChanged();
        clearViewStateListener();
        mTab = tab;
        mTrackedTabView = tab != null ? tab.getView() : null;
        setViewStateListener();
    }

    /** Returns the foreground tab that this holder keeps states for, or null if it has none. */
    @Nullable Tab getTab() {
        return mTab;
    }

    /** Returns the ContentView of the foreground tab, or null if there is none. */
    @Nullable ContentView getContentView() {
        return mTab != null ? mTab.getContentView() : null;
    }

    /** Returns the WebContents of the foreground tab, or null if there is none. */
    @Nullable WebContents getWebContents() {
        return mTab != null ? mTab.getWebContents() : null;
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
     * Returns the handler that offsets events for the foreground tab, or null if the holder has no
     * tab. {@link CompositorViewHolder} passes the touch, hover and drag events that it gets to
     * this handler.
     */
    @Nullable EventOffsetHandler getEventOffsetHandler() {
        return mTab != null ? mEventOffsetHandler : null;
    }

    /** Returns whether the content of the foreground tab is scrolling. */
    boolean isContentViewScrolling() {
        return mContentViewScrolling;
    }

    /** Returns whether the content of the foreground tab is scrolling or being touched. */
    boolean isInMotion() {
        return mContentViewScrolling || mInTouch;
    }

    /**
     * Clears the scrolling and touch state. Does not call {@link Listener#onMotionStateChanged()},
     * so the caller has to handle the change.
     */
    void resetMotionState() {
        mContentViewScrolling = false;
        mInTouch = false;
    }

    void setContentViewScrollingForTesting(boolean scrolling) {
        mContentViewScrolling = scrolling;
    }

    /** Returns the virtual keyboard state of the foreground tab. */
    VirtualKeyboardState getVirtualKeyboardState() {
        return mVirtualKeyboardState;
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
