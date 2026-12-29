// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.view.View;

import androidx.annotation.Px;
import androidx.core.view.WindowInsetsAnimationCompat;
import androidx.core.view.WindowInsetsCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.ViewportInsets;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.mojom.VirtualKeyboardMode;

import java.util.List;
import java.util.function.IntSupplier;

/**
 * Handles virtual keyboard (VK) state and events for {@link CompositorViewHolder} (CVH).
 *
 * <p>Specifically, this handler:
 *
 * <ul>
 *   <li>Defers applying {@link ViewportInsets#webContentsHeightInset} changes when the window
 *       insets for VK and CVH's height are not in sync (see {@link WebContentsHeightInsetState}).
 *   <li>Tracks IME insets animations and updates per-tab {@link VirtualKeyboardState}.
 *   <li>Dispatches JavaScript {@code geometrychange} events to a web page when appropriate.
 * </ul>
 */
@NullMarked
final class CompositorVirtualKeyboardHandler {
    /**
     * Contains functionality that needs to be delegated to {@link CompositorViewHolder}.
     *
     * <p>Only {@link CompositorViewHolder} should contain an implementation of this interface.
     */
    interface CompositorViewHolderDelegate {
        /** Returns the {@link CompositorView} of {@link CompositorViewHolder}. */
        CompositorView getCompositorView();

        /** Returns the foreground tab holders of {@link CompositorViewHolder}. */
        ForegroundTabHolder[] getForegroundTabHolders();

        /** Returns the Android {@link View} of {@link CompositorViewHolder}. */
        View getView();

        /** Returns {@link CompositorViewHolder}'s viewport height in px. */
        @Px
        int getViewportHeight();

        /** Returns the current {@link ViewportInsets}, or {@code null} if unavailable. */
        @Nullable ViewportInsets getViewportInsets();

        /** Returns the current {@link VirtualKeyboardMode} in {@link CompositorViewHolder}. */
        @VirtualKeyboardMode.EnumType
        int getVirtualKeyboardMode();

        /** Returns whether {@link CompositorViewHolder} is currently fullscreen. */
        boolean isFullscreen();

        /**
         * Asks {@link CompositorViewHolder} to resize the {@link WebContents} of every foreground
         * tab.
         */
        void updateWebContentsSize();
    }

    private final CompositorViewHolderDelegate mCompositorViewHolderDelegate;

    private final WebContentsHeightInsetState mWebContentsHeightInsetState;

    private final KeyboardAnimationListenerImpl mKeyboardAnimationListener =
            new KeyboardAnimationListenerImpl();

    private final VirtualKeyboardState.KeyboardStateProvider mKeyboardStateProvider =
            new KeyboardStateProviderImpl();

    private @Nullable InsetObserver mInsetObserver;

    CompositorVirtualKeyboardHandler(CompositorViewHolderDelegate delegate) {
        mCompositorViewHolderDelegate = delegate;
        mWebContentsHeightInsetState = new WebContentsHeightInsetState(delegate::getViewportHeight);
    }

    /**
     * Clamps {@code webContentsHeight} for {@code tab} based on virtual keyboard state.
     *
     * @return The adjusted {@link WebContents} height.
     */
    @Px
    int clampWebContentsHeight(Tab tab, @Px int webContentsHeight) {
        if (mCompositorViewHolderDelegate.getViewportInsets() == null) {
            return webContentsHeight;
        }

        return getVirtualKeyboardState(tab)
                .clampWebContentsHeight(
                        mCompositorViewHolderDelegate.getVirtualKeyboardMode(),
                        webContentsHeight,
                        mKeyboardStateProvider);
    }

    /** Cleans up this handler. */
    void destroy() {
        if (mInsetObserver != null) {
            mInsetObserver.removeWindowInsetsAnimationListener(mKeyboardAnimationListener);
            mInsetObserver = null;
        }
        mKeyboardAnimationListener.reset();
    }

    /**
     * Dispatches the JavaScript {@code geometrychange} event to every foreground tab's {@link
     * WebContents}. Must only be called when the current {@link VirtualKeyboardMode} is {@code
     * OVERLAYS_CONTENT}. No-op when the overlay rect remains empty.
     */
    void dispatchJavaScriptGeometryChangeEvent(int viewportWidth, int viewportHeight) {
        assert mCompositorViewHolderDelegate.getVirtualKeyboardMode()
                == VirtualKeyboardMode.OVERLAYS_CONTENT;

        for (ForegroundTabHolder holder : mCompositorViewHolderDelegate.getForegroundTabHolders()) {
            WebContents webContents = holder.getWebContents();
            if (webContents == null) continue;

            dispatchJavaScriptGeometryChangeEvent(
                    holder.getVirtualKeyboardState(), viewportWidth, viewportHeight, webContents);
        }
    }

    /**
     * Dispatches the JavaScript {@code geometrychange} event to {@code tab}'s {@link WebContents}.
     * Must only be called when the current {@link VirtualKeyboardMode} is {@code OVERLAYS_CONTENT}.
     * No-op when {@code tab} has no {@link WebContents} or the overlay rect remains empty.
     */
    void dispatchJavaScriptGeometryChangeEvent(Tab tab, int viewportWidth, int viewportHeight) {
        assert mCompositorViewHolderDelegate.getVirtualKeyboardMode()
                == VirtualKeyboardMode.OVERLAYS_CONTENT;

        WebContents webContents = tab.getWebContents();
        if (webContents == null) return;

        dispatchJavaScriptGeometryChangeEvent(
                getVirtualKeyboardState(tab), viewportWidth, viewportHeight, webContents);
    }

    /**
     * Returns the {@link WebContentsHeightInsetState} tracking window-level height inset deferral.
     */
    WebContentsHeightInsetState getWebContentsHeightInsetState() {
        return mWebContentsHeightInsetState;
    }

    /**
     * Handles a {@link CompositorViewHolder} size change by updating each {@link
     * ForegroundTabHolder}'s {@link VirtualKeyboardState}.
     *
     * <p>Does not update {@link WebContentsHeightInsetState}.
     *
     * @param newWidth The new {@link CompositorViewHolder} width in px.
     * @param oldWidth The previous {@link CompositorViewHolder} width in px.
     */
    void handleCompositorViewHolderSizeChanged(int newWidth, int oldWidth) {
        // Tell the virtual keyboard state whether the keyboard can be the reason for this size
        // change.
        //
        // During active virtual keyboard transitions, width is invariant (newWidth == oldWidth) and
        // either isKeyboardObscuring() is true or webContentsHeightInset is non-zero.
        View view = mCompositorViewHolderDelegate.getView();
        ViewportInsets viewportInsets = mCompositorViewHolderDelegate.getViewportInsets();
        boolean isKeyboardTransition =
                newWidth == oldWidth
                        && (KeyboardVisibilityDelegate.getInstance().isKeyboardObscuring(view)
                                || (viewportInsets != null
                                        && viewportInsets.webContentsHeightInset != 0));

        for (ForegroundTabHolder holder : mCompositorViewHolderDelegate.getForegroundTabHolders()) {
            VirtualKeyboardState virtualKeyboardState = holder.getVirtualKeyboardState();
            virtualKeyboardState.onViewportSizeChanged(isKeyboardTransition);

            // Sizing a tab refreshes its stable WebContents heights. A ForegroundTabHolder without
            // a tab is not sized, so its heights would stay at the values for the old size.
            if (holder.getTab() == null && !isKeyboardTransition) {
                virtualKeyboardState.clearStableWebContentsHeights();
            }
        }
    }

    /** Resets {@link WebContentsHeightInsetState} and clears per-tab stable heights. */
    void resetForViewportInsets(ViewportInsets initialViewportInsets) {
        mWebContentsHeightInsetState.reset(initialViewportInsets);

        for (ForegroundTabHolder holder : mCompositorViewHolderDelegate.getForegroundTabHolders()) {
            holder.getVirtualKeyboardState().clearStableWebContentsHeights();
        }
    }

    /** Sets the {@link InsetObserver} used to track IME insets animations. */
    void setInsetObserver(InsetObserver insetObserver) {
        assert mInsetObserver == null;
        if (!isLiveHeightOnceSettledEnabled()) return;

        mInsetObserver = insetObserver;
        mInsetObserver.addWindowInsetsAnimationListener(mKeyboardAnimationListener);
    }

    /**
     * Dispatches the JavaScript {@code geometrychange} event to {@code webContents}.
     *
     * @param virtualKeyboardState The virtual keyboard state of the tab of {@code webContents}.
     * @param viewportWidth Width of the viewport in px.
     * @param viewportHeight Height of the viewport in px.
     * @param webContents {@link WebContents} for which the {@code geometrychange} event needs to be
     *     fired.
     */
    private void dispatchJavaScriptGeometryChangeEvent(
            VirtualKeyboardState virtualKeyboardState,
            int viewportWidth,
            int viewportHeight,
            WebContents webContents) {
        View rootView = mCompositorViewHolderDelegate.getView().getRootView();
        int keyboardHeight =
                KeyboardVisibilityDelegate.getInstance().calculateTotalKeyboardHeight(rootView);

        // Fullscreen viewports extend behind system bars. In this state, the keyboard height
        // reported by KeyboardVisibilityDelegate may not match the actual IME inset. Retrieve the
        // raw IME inset from WindowInsets to ensure we have the correct keyboard height, which also
        // correctly accounts for different navigation bar modes (e.g., 3-button vs gesture).
        if (mCompositorViewHolderDelegate.isFullscreen()
                && rootView.getRootWindowInsets() != null) {
            WindowInsetsCompat windowInsetsCompat =
                    WindowInsetsCompat.toWindowInsetsCompat(
                            rootView.getRootWindowInsets(), rootView);
            int imeHeight = windowInsetsCompat.getInsets(WindowInsetsCompat.Type.ime()).bottom;
            if (imeHeight > 0) {
                keyboardHeight = imeHeight;
            }
        }

        boolean keyboardVisible = keyboardHeight > 0;
        if (!keyboardVisible && virtualKeyboardState.isLastOverlayRectEmpty()) {
            return;
        }

        virtualKeyboardState.setIsLastOverlayRectEmpty(!keyboardVisible);
        CompositorView compositorView = mCompositorViewHolderDelegate.getCompositorView();
        if (keyboardVisible) {
            // The virtual keyboard rectangle is specified relative to the application viewport's
            // origin. Assuming a bottom-docked keyboard, y is the top edge from that origin.
            int keyboardTop = Math.max(0, viewportHeight - keyboardHeight);
            compositorView.notifyVirtualKeyboardOverlayRect(
                    webContents, 0, keyboardTop, viewportWidth, keyboardHeight);
        } else {
            // Keyboard has hidden.
            compositorView.notifyVirtualKeyboardOverlayRect(webContents, 0, 0, 0, 0);
        }
    }

    /**
     * Returns the {@link VirtualKeyboardState} to size {@code tab} with.
     *
     * <p>Note: If {@code tab} isn't in any {@link ForegroundTabHolder}, the {@link
     * VirtualKeyboardState} in the first {@link ForegroundTabHolder} is returned.
     *
     * <p>TODO(crbug.com/595677809): Fix the special case above.
     */
    private VirtualKeyboardState getVirtualKeyboardState(Tab tab) {
        ForegroundTabHolder[] holders = mCompositorViewHolderDelegate.getForegroundTabHolders();
        for (ForegroundTabHolder holder : holders) {
            if (holder.getTab() == tab) return holder.getVirtualKeyboardState();
        }
        return holders[0].getVirtualKeyboardState();
    }

    private static boolean isLiveHeightOnceSettledEnabled() {
        return ChromeFeatures.VirtualKeyboardTransientInnerHeightFix.isEnabled()
                && ChromeFeatureList.sVirtualKeyboardLiveHeightOnceSettled.isEnabled();
    }

    /**
     * Holds and updates the window-level height inset deferral state when applying {@link
     * ViewportInsets#webContentsHeightInset} (WebContentsHeightInset) in {@link
     * CompositorViewHolder} (CVH).
     *
     * <p>This excludes browser controls and side UI, and defers applying changes only for the
     * virtual keyboard (VK) transitions described below.
     *
     * <p><b>Why applying WebContentsHeightInset may need to be deferred</b>
     *
     * <pre>
     * - For simplicity, assume CVH only needs to be inset for VK:
     *     - CVH height: 1000px
     *     - VK height: 300px
     * - When the VK opens in {@link VirtualKeyboardMode#RESIZES_VISUAL} or
     *   {@link VirtualKeyboardMode#OVERLAYS_CONTENT}, the WebContents must keep its 1000px height
     *   so the page does not reflow:
     *     - {@code RESIZES_VISUAL} shrinks only the visual viewport.
     *     - {@code OVERLAYS_CONTENT} lets the VK overlay the page.
     * - However, Android still shrinks CVH's height from 1000px to 700px during a layout pass. To
     *   cancel that out:
     *     - {@link org.chromium.ui.base.ApplicationViewportInsetTracker} sets
     *       WebContentsHeightInset to -300px.
     *     - When CVH sizes WebContents, it subtracts WebContentsHeightInset from CVH's height,
     *       restoring 1000px (700px - (-300px) = 1000px).
     * - The WebContentsHeightInset change and CVH's height change arrive through separate paths:
     *     - (a) The WebContentsHeightInset change is detected when Android dispatches window insets
     *       to the root view.
     *     - (b) CVH's height changes during an Android layout pass.
     * - The two changes do not take effect atomically, i.e., CVH can size WebContents between (a)
     *   and (b).
     *     - In this case, computing WebContents height immediately would temporarily inflate it to
     *       1300px (1000px - (-300px)).
     * </pre>
     *
     * <p>To avoid that temporary jump, this class tracks three values:
     *
     * <ul>
     *   <li><b>Applied inset</b>: Tracks the effective WebContents height inset currently applied
     *       while keyboard and Android layout transitions are in progress.
     *   <li><b>Deferred inset</b>: Deferred inset value to apply once Android finishes the
     *       keyboard-driven layout transition.
     *   <li><b>Last viewport height for WebContents sizing</b>: Last viewport height seen when CVH
     *       sizes WebContents. Used to determine whether Android layout has already applied a
     *       keyboard transition when insets are delivered.
     * </ul>
     *
     * <p>Example (VK opening with 300px height when {@link ViewportInsets} updates first):
     *
     * <pre>
     *   1. Before the VK opens:
     *        CVH height = 1000px
     *        WebContentsHeightInset = 0px
     *        applied inset = 0px
     *        deferred inset = none
     *        last viewport height for WebContents sizing = 1000px
     *        WebContents height = 1000px - 0px = 1000px
     *
     *   2. Window insets arrive before Android's layout pass shrinks CVH
     *      (CVH height still equals last viewport height for WebContents sizing, so -300px is
     *      deferred):
     *        CVH height = 1000px
     *        WebContentsHeightInset = -300px
     *        applied inset = 0px
     *        deferred inset = -300px
     *        last viewport height for WebContents sizing = 1000px
     *        WebContents height = 1000px - 0px = 1000px
     *
     *   3. Android's layout pass shrinks CVH's height to 700px
     *      (deferred inset is promoted on the layout change, next sizing pass, or animation end):
     *        CVH height = 700px
     *        WebContentsHeightInset = -300px
     *        applied inset = -300px
     *        deferred inset = none
     *        last viewport height for WebContents sizing = 700px
     *        WebContents height = 700px - (-300px) = 1000px
     * </pre>
     *
     * <p>To preserve the invariants between its fields, the outer {@link
     * CompositorVirtualKeyboardHandler} class must not access {@code private} fields of this class
     * directly.
     */
    static final class WebContentsHeightInsetState {
        /** Supplies {@link CompositorViewHolder}'s current viewport height in px. */
        private final IntSupplier mViewportHeightSupplier;

        /** The applied height inset (see class doc for details). */
        @Px private int mAppliedHeightInset;

        /** The deferred height inset (see class doc for details). */
        @Px private @Nullable Integer mDeferredHeightInset;

        /**
         * The last viewport height seen when {@link CompositorViewHolder} sizes WebContents (see
         * class doc for details).
         */
        @Px private @Nullable Integer mLastViewportHeightForWebContentsSizing;

        private WebContentsHeightInsetState(IntSupplier viewportHeightSupplier) {
            mViewportHeightSupplier = viewportHeightSupplier;
        }

        /**
         * Returns the window-level WebContents height inset that should actually be applied, or
         * {@code 0} if {@code viewportInsets} is {@code null}.
         *
         * @param viewportInsets The current {@link ViewportInsets}, or {@code null} if unavailable.
         */
        @Px
        int getEffectiveHeightInset(@Nullable ViewportInsets viewportInsets) {
            if (viewportInsets == null) return 0;

            if (!ChromeFeatures.VirtualKeyboardTransientInnerHeightFix.isEnabled()) {
                return viewportInsets.webContentsHeightInset;
            }

            return mDeferredHeightInset != null
                    ? mAppliedHeightInset
                    : viewportInsets.webContentsHeightInset;
        }

        /**
         * Moves the deferred inset to become the applied inset without triggering a WebContents
         * resize. No-op if none is deferred.
         *
         * <p>See class doc for details on deferred/applied inset.
         */
        void promoteDeferredInset() {
            if (mDeferredHeightInset == null) return;

            mAppliedHeightInset = mDeferredHeightInset;
            mDeferredHeightInset = null;
        }

        /**
         * Updates the applied or deferred inset based on the current {@link ViewportInsets} and
         * virtual keyboard mode.
         *
         * <p>See class doc for details on deferred/applied inset.
         *
         * @param viewportInsets The current {@link ViewportInsets}.
         * @param virtualKeyboardMode The active {@link VirtualKeyboardMode} for the window.
         */
        void updateAppliedOrDeferredInset(
                ViewportInsets viewportInsets,
                @VirtualKeyboardMode.EnumType int virtualKeyboardMode) {
            int newHeightInset = viewportInsets.webContentsHeightInset;
            if (!ChromeFeatures.VirtualKeyboardTransientInnerHeightFix.isEnabled()
                    || !VirtualKeyboardState.isOutsetWebContentsMode(virtualKeyboardMode)) {
                mAppliedHeightInset = newHeightInset;
                mDeferredHeightInset = null;
                return;
            }

            // In overlays/resizes-visual modes, WebContents uses a negative keyboard inset to
            // counter the transient view resize. If this compensation flips while Android has not
            // yet laid out the view hierarchy, applying it immediately can produce transient
            // oversized/undersized innerHeight values. Defer transitions in/out of negative
            // compensation until the next layout pass.
            boolean transitionsKeyboardCompensation =
                    (mAppliedHeightInset < 0 || newHeightInset < 0)
                            && newHeightInset != mAppliedHeightInset;
            if (transitionsKeyboardCompensation
                    && mLastViewportHeightForWebContentsSizing != null) {
                boolean viewportHeightChanged =
                        mViewportHeightSupplier.getAsInt()
                                != mLastViewportHeightForWebContentsSizing;
                if (!viewportHeightChanged) {
                    mDeferredHeightInset = newHeightInset;
                    return;
                }
            }

            mAppliedHeightInset = newHeightInset;
            mDeferredHeightInset = null;
        }

        /**
         * Records {@code viewportHeight} as the last viewport height seen when {@link
         * CompositorViewHolder} sizes WebContents.
         *
         * <p>Also promotes any deferred inset if {@code viewportHeight} changed since the previous
         * call. See {@link #promoteDeferredInset()}.
         */
        void updateLastViewportHeightForWebContentsSizing(@Px int viewportHeight) {
            if (ChromeFeatures.VirtualKeyboardTransientInnerHeightFix.isEnabled()
                    && mDeferredHeightInset != null
                    && mLastViewportHeightForWebContentsSizing != null
                    && viewportHeight != mLastViewportHeightForWebContentsSizing) {
                promoteDeferredInset();
            }

            mLastViewportHeightForWebContentsSizing = viewportHeight;
        }

        /**
         * Returns whether the height inset state is in transition to the given {@link
         * ViewportInsets}.
         *
         * <p>See class doc for details on the height inset state.
         */
        private boolean isTransitionInProgress(ViewportInsets viewportInsets) {
            return mDeferredHeightInset != null
                    || viewportInsets.webContentsHeightInset != mAppliedHeightInset;
        }

        /**
         * Resets the applied inset to {@link ViewportInsets#webContentsHeightInset} from {@code
         * initialViewportInsets} and clears other states.
         *
         * <p>See class doc for details on the height inset state.
         */
        private void reset(ViewportInsets initialViewportInsets) {
            mAppliedHeightInset = initialViewportInsets.webContentsHeightInset;
            mDeferredHeightInset = null;
            mLastViewportHeightForWebContentsSizing = null;
        }
    }

    /**
     * {@link InsetObserver.WindowInsetsAnimationListener} tracking active IME animations.
     *
     * <p>The outer {@link CompositorVirtualKeyboardHandler} class must not access {@code private}
     * fields of this class directly.
     */
    private final class KeyboardAnimationListenerImpl
            implements InsetObserver.WindowInsetsAnimationListener {
        /** The keyboard insets animation that is running, if any. */
        private @Nullable WindowInsetsAnimationCompat mRunningKeyboardAnimation;

        /** Viewport height when {@link #mRunningKeyboardAnimation} was prepared. */
        private int mViewportHeightAtKeyboardAnimationStart;

        @Override
        public void onPrepare(WindowInsetsAnimationCompat animation) {
            if (!isImeAnimation(animation)) return;

            // Keyboard insets animations aren't expected to overlap. If one ever starts before the
            // previous one has ended, follow the newer one: the height is held until it ends, and
            // the older one's end is ignored.
            if (mRunningKeyboardAnimation == null) {
                mViewportHeightAtKeyboardAnimationStart =
                        mCompositorViewHolderDelegate.getViewportHeight();
            }

            mRunningKeyboardAnimation = animation;
        }

        @Override
        public void onStart(
                WindowInsetsAnimationCompat animation,
                WindowInsetsAnimationCompat.BoundsCompat bounds) {}

        @Override
        public void onProgress(
                WindowInsetsCompat windowInsetsCompat,
                List<WindowInsetsAnimationCompat> runningAnimations) {}

        @Override
        public void onEnd(WindowInsetsAnimationCompat animation) {
            if (animation != mRunningKeyboardAnimation) return;

            mRunningKeyboardAnimation = null;
            onKeyboardAnimationEnded();
        }

        boolean isRunning() {
            return mRunningKeyboardAnimation != null;
        }

        void reset() {
            mRunningKeyboardAnimation = null;
        }

        private static boolean isImeAnimation(WindowInsetsAnimationCompat animation) {
            return (animation.getTypeMask() & WindowInsetsCompat.Type.ime()) != 0;
        }

        private void onKeyboardAnimationEnded() {
            if (!isLiveHeightOnceSettledEnabled()
                    || !VirtualKeyboardState.isOutsetWebContentsMode(
                            mCompositorViewHolderDelegate.getVirtualKeyboardMode())) {
                return;
            }

            // Android lays out the views with the end-state insets before an insets animation
            // starts, so any view resize caused by the keyboard has happened by now. A keyboard
            // inset that arrived after that resize is still deferred, waiting for a resize, so
            // apply it. If the view didn't resize, keep the inset deferred rather than outsetting a
            // view that the keyboard doesn't shrink.
            if (mCompositorViewHolderDelegate.getViewportHeight()
                    != mViewportHeightAtKeyboardAnimationStart) {
                mWebContentsHeightInsetState.promoteDeferredInset();
            }

            mCompositorViewHolderDelegate.updateWebContentsSize();
        }
    }

    /**
     * {@link VirtualKeyboardState.KeyboardStateProvider} backed by this handler. Only use while
     * {@link CompositorViewHolderDelegate#getViewportInsets()} is non-null.
     */
    private final class KeyboardStateProviderImpl
            implements VirtualKeyboardState.KeyboardStateProvider {
        @Override
        public boolean isKeyboardAnimationRunning() {
            return mKeyboardAnimationListener.isRunning();
        }

        @Override
        public boolean isKeyboardCompensationActive() {
            ViewportInsets viewportInsets =
                    assumeNonNull(mCompositorViewHolderDelegate.getViewportInsets());
            return mWebContentsHeightInsetState.getEffectiveHeightInset(viewportInsets) < 0
                    || viewportInsets.webContentsHeightInset < 0;
        }

        @Override
        public boolean isKeyboardInsetTransitionInProgress() {
            ViewportInsets viewportInsets =
                    assertNonNull(mCompositorViewHolderDelegate.getViewportInsets());
            return mWebContentsHeightInsetState.isTransitionInProgress(viewportInsets);
        }

        @Override
        public boolean isKeyboardVisible() {
            return KeyboardVisibilityDelegate.getInstance()
                    .isKeyboardObscuring(mCompositorViewHolderDelegate.getView());
        }
    }
}
