// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.graphics.RectF;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.annotation.Px;

import org.chromium.base.TraceEvent;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsStateProvider;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.resources.AndroidResourceType;
import org.chromium.ui.resources.ResourceManager;

/** Adjusts {@link CompositorViewHolder} content and viewport to accommodate browser controls. */
@NullMarked
final class CompositorAdjusterForBrowserControls {
    /**
     * Contains functionality that needs to be delegated to {@link CompositorViewHolder}.
     *
     * <p>Only {@link CompositorViewHolder} should contain an implementation of this interface.
     */
    interface CompositorViewHolderDelegate {
        /** Returns the {@link CompositorView} of {@link CompositorViewHolder}. */
        CompositorView getCompositorView();

        /** Returns the foreground tab holders array of {@link CompositorViewHolder}. */
        ForegroundTabHolder[] getForegroundTabHolders();

        /** Returns whether a touch gesture is currently active on {@link CompositorViewHolder}. */
        boolean isInGesture();

        /** Notifies {@link CompositorViewHolder} that the viewport changed. */
        void notifyViewportChanged();

        /** Asks {@link CompositorViewHolder} to request a new compositor frame. */
        void requestRender();

        /**
         * Asks {@link CompositorViewHolder} to resize the {@link WebContents} of every foreground
         * tab.
         */
        void updateWebContentsSize();
    }

    private final BrowserControlsStateProvider.Observer mBrowserControlsObserver =
            new BrowserControlsObserverImpl();

    private final CompositorViewHolderDelegate mCompositorViewHolderDelegate;

    private @Nullable BrowserControlsManager mBrowserControlsManager;

    /** See {@link #controlsResizeBlinkView()}. */
    private boolean mControlsResizeBlinkView;

    CompositorAdjusterForBrowserControls(CompositorViewHolderDelegate delegate) {
        mCompositorViewHolderDelegate = delegate;
    }

    /** Initializes this adjuster. */
    void init(BrowserControlsManager manager) {
        mBrowserControlsManager = manager;
        mBrowserControlsManager.addObserver(mBrowserControlsObserver);

        // Before init(), insetViewport() is a no-op. Notify CompositorViewHolder now that browser
        // controls heights and offsets apply.
        mCompositorViewHolderDelegate.notifyViewportChanged();
    }

    /** Cleans up this adjuster. */
    void destroy() {
        if (mBrowserControlsManager != null) {
            mBrowserControlsManager.removeObserver(mBrowserControlsObserver);
        }
    }

    /**
     * Adjusts the children of every foreground tab's content view so they do not overlap browser
     * controls, then calls {@link #trySyncWebContentsSize()} if any content view is present.
     */
    void adjustContentViewChildren() {
        // Keep the trace name unchanged; referenced by base/tracing/stdlib/chrome/tasks.sql.
        TraceEvent.begin("CompositorViewHolder:updateContentViewChildrenDimension");

        boolean hasContentView = false;
        for (ForegroundTabHolder holder : mCompositorViewHolderDelegate.getForegroundTabHolders()) {
            ViewGroup view = holder.getContentView();
            if (view == null) continue;

            hasContentView = true;
            assert mBrowserControlsManager != null;

            float topMargin = mBrowserControlsManager.getTopVisibleContentOffset();
            float bottomMargin =
                    BrowserControlsUtils.getBottomContentOffset(mBrowserControlsManager);
            applyMarginsToFullHeightChildViews(view, topMargin, bottomMargin);
        }

        if (hasContentView) trySyncWebContentsSize();

        TraceEvent.end("CompositorViewHolder:updateContentViewChildrenDimension");
    }

    /**
     * Returns whether browser controls currently shrink the Blink view ({@link WebContents})
     * height.
     */
    boolean controlsResizeBlinkView() {
        return mControlsResizeBlinkView;
    }

    /** Returns the {@link BrowserControlsManager} set via {@link #init(BrowserControlsManager)}. */
    BrowserControlsManager getBrowserControlsManager() {
        return assertNonNull(mBrowserControlsManager);
    }

    /**
     * Returns the total height of top and bottom browser controls affecting {@link WebContents}
     * sizing, or 0 before {@link #init(BrowserControlsManager)}.
     */
    @Px
    int getControlsHeightForWebContents() {
        if (mBrowserControlsManager == null) return 0;

        int controlsMinHeight =
                mBrowserControlsManager.getTopControlsMinHeight()
                        + mBrowserControlsManager.getBottomControlsMinHeight();
        int controlsHeight =
                mBrowserControlsManager.getTopControlsHeight()
                        + mBrowserControlsManager.getBottomControlsHeight();
        return mControlsResizeBlinkView ? controlsHeight : controlsMinHeight;
    }

    /** Returns the {@link FullscreenManager} owned by the {@link BrowserControlsManager}. */
    FullscreenManager getFullscreenManager() {
        assumeNonNull(mBrowserControlsManager);
        return mBrowserControlsManager.getFullscreenManager();
    }

    /**
     * Insets {@code outRect} vertically to exclude top and bottom browser controls.
     *
     * @param outRect The viewport rectangle to inset.
     * @param useFullControlsHeight Whether to inset by the full browser controls height; otherwise
     *     insets by the currently visible height.
     */
    void insetViewport(RectF outRect, boolean useFullControlsHeight) {
        if (mBrowserControlsManager == null) return;

        if (useFullControlsHeight) {
            outRect.top += mBrowserControlsManager.getTopControlsHeight();
            outRect.bottom -= mBrowserControlsManager.getBottomControlsHeight();
        } else {
            outRect.top += mBrowserControlsManager.getTopVisibleContentOffset();
            outRect.bottom -= BrowserControlsUtils.getBottomContentOffset(mBrowserControlsManager);
        }
    }

    /**
     * Resizes visible {@link WebContents} ahead of showing browser controls when early resize or a
     * view transition opt-in applies.
     */
    void prepareForShowingBrowserControls(boolean viewTransitionOptIn) {
        // TODO(bokan): Flag guarding potential new behavior
        // https://crbug.com/332331777.
        if (!viewTransitionOptIn && !ChromeFeatureList.sBrowserControlsEarlyResize.isEnabled()) {
            return;
        }

        if (mControlsResizeBlinkView) return;

        // Let observers know the controls will be shown, resize the web content
        // immediately rather than waiting for the controls animation to finish. This
        // helps make the resize more predictable, in particular, when capturing
        // snapshots of outgoing content for a view transition.
        mControlsResizeBlinkView = true;
        mCompositorViewHolderDelegate.updateWebContentsSize();
        notifyControlsResizeBlinkViewChanged();
    }

    /**
     * Syncs {@link #controlsResizeBlinkView()} and updates foreground {@link WebContents} sizes.
     * No-op while a touch gesture, content view scroll, or browser controls transition is active.
     */
    void trySyncWebContentsSize() {
        if (mCompositorViewHolderDelegate.isInGesture() || isAnyContentViewScrolling()) return;

        boolean controlsResizeBlinkViewChanged = false;
        if (mBrowserControlsManager != null) {
            // Update content viewport size only if the browser controls are not moving, i.e. not
            // scrolling or animating.
            if (!BrowserControlsUtils.areBrowserControlsIdle(mBrowserControlsManager)) return;

            boolean controlsResizeBlinkView =
                    BrowserControlsUtils.controlsResizeView(mBrowserControlsManager);
            if (controlsResizeBlinkView != mControlsResizeBlinkView) {
                mControlsResizeBlinkView = controlsResizeBlinkView;
                controlsResizeBlinkViewChanged = true;
            }
        }

        // Reflect the changes that may have happened in view/control size.
        mCompositorViewHolderDelegate.updateWebContentsSize();

        if (controlsResizeBlinkViewChanged) {
            // Send this after updateWebContentsSize, so that RenderWidgetHost doesn't
            // SynchronizeVisualProperties in a partly-updated state.
            notifyControlsResizeBlinkViewChanged();
        }
    }

    BrowserControlsStateProvider.Observer getBrowserControlsObserverForTesting() {
        return mBrowserControlsObserver;
    }

    private boolean hasForegroundTab() {
        for (ForegroundTabHolder holder : mCompositorViewHolderDelegate.getForegroundTabHolders()) {
            if (holder.getTab() != null) return true;
        }
        return false;
    }

    private boolean isAnyContentViewScrolling() {
        for (ForegroundTabHolder holder : mCompositorViewHolderDelegate.getForegroundTabHolders()) {
            if (holder.isContentViewScrolling()) return true;
        }
        return false;
    }

    /**
     * Tells the {@link WebContents} of every foreground tab the updated {@link
     * #mControlsResizeBlinkView} state.
     */
    private void notifyControlsResizeBlinkViewChanged() {
        CompositorView compositorView = mCompositorViewHolderDelegate.getCompositorView();
        for (ForegroundTabHolder holder : mCompositorViewHolderDelegate.getForegroundTabHolders()) {
            WebContents webContents = holder.getWebContents();
            if (webContents != null) {
                compositorView.onControlsResizeViewChanged(webContents, mControlsResizeBlinkView);
            }
        }
    }

    /**
     * Updates top and bottom margins on {@link FrameLayout.LayoutParams#MATCH_PARENT}-height child
     * views of {@code parentView} so they do not overlap top or bottom browser controls.
     */
    private static void applyMarginsToFullHeightChildViews(
            ViewGroup parentView, float topMargin, float bottomMargin) {
        for (int i = 0; i < parentView.getChildCount(); i++) {
            View child = parentView.getChildAt(i);
            if (!(child.getLayoutParams() instanceof FrameLayout.LayoutParams layoutParams)) {
                continue;
            }

            if (layoutParams.height == FrameLayout.LayoutParams.MATCH_PARENT
                    && (layoutParams.topMargin != (int) topMargin
                            || layoutParams.bottomMargin != (int) bottomMargin)) {
                layoutParams.topMargin = (int) topMargin;
                layoutParams.bottomMargin = (int) bottomMargin;
                ViewUtils.requestLayout(
                        child, "CompositorViewHolder.applyMarginToFullscreenChildViews");
                TraceEvent.instant("FullscreenManager:child.requestLayout()");
            }
        }
    }

    /** {@link BrowserControlsStateProvider.Observer} reacting to browser controls updates. */
    private final class BrowserControlsObserverImpl
            implements BrowserControlsStateProvider.Observer {
        @Override
        public void onBottomControlsHeightChanged(
                int bottomControlsHeight, int bottomControlsMinHeight) {
            onBrowserControlsHeightChanged();
        }

        @Override
        public void onControlsOffsetChanged(
                int topOffset,
                int topControlsMinHeightOffset,
                boolean topControlsMinHeightChanged,
                int bottomOffset,
                int bottomControlsMinHeightOffset,
                boolean bottomControlsMinHeightChanged,
                boolean requestNewFrame,
                boolean isVisibilityForced) {
            if (!isVisibilityForced) {
                ResourceManager resourceManager =
                        mCompositorViewHolderDelegate.getCompositorView().getResourceManager();
                if (resourceManager != null) {
                    resourceManager.assertResourceExists(
                            AndroidResourceType.DYNAMIC, R.id.control_container);
                }
            }

            mCompositorViewHolderDelegate.notifyViewportChanged();

            // TODO(crbug.com/415825206): Revisit when requestNewFrame is set to true, it currently
            // depends on the controls' hidden ratio, but I don't think that's right.
            boolean scrollingWithBciv =
                    mCompositorViewHolderDelegate.isInGesture() || isAnyContentViewScrolling();
            if ((requestNewFrame || topControlsMinHeightChanged || bottomControlsMinHeightChanged)
                    && !scrollingWithBciv) {
                mCompositorViewHolderDelegate.requestRender();
            }

            adjustContentViewChildren();
        }

        @Override
        public void onTopControlsHeightChanged(int topControlsHeight, int topControlsMinHeight) {
            onBrowserControlsHeightChanged();
        }

        /** Updates every foreground tab and the viewport when browser controls heights change. */
        private void onBrowserControlsHeightChanged() {
            if (!hasForegroundTab()) return;

            // Explicitly notify each WebContents so it syncs the new browser controls heights even
            // when updateWebContentsSize() computes the same size and becomes a no-op (e.g. when
            // controls don't resize the view or only min-height changes).
            for (ForegroundTabHolder holder :
                    mCompositorViewHolderDelegate.getForegroundTabHolders()) {
                WebContents webContents = holder.getWebContents();
                if (webContents != null) webContents.notifyBrowserControlsHeightChanged();
            }

            mCompositorViewHolderDelegate.updateWebContentsSize();
            mCompositorViewHolderDelegate.notifyViewportChanged();
        }
    }
}
