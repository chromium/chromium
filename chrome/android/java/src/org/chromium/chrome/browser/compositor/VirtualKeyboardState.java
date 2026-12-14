// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.ui.mojom.VirtualKeyboardMode;

/**
 * The virtual keyboard state that {@link CompositorViewHolder} keeps for one foreground tab. {@link
 * ForegroundTabHolder} owns it.
 *
 * <p>This state is per tab, because the page of a tab sets the virtual keyboard mode. Split View
 * shows two tabs at once, so it is needed once per foreground tab. State of the virtual keyboard
 * that belongs to the window, such as the keyboard insets, stays in {@link CompositorViewHolder}.
 * {@link CompositorViewHolder} provides it through {@link KeyboardStateProvider}.
 */
@NullMarked
final class VirtualKeyboardState {
    /**
     * Provides the state of the virtual keyboard that {@link #clampWebContentsHeight(int,
     * KeyboardStateProvider)} needs. {@link CompositorViewHolder} keeps this state, because its
     * window has one virtual keyboard.
     */
    interface KeyboardStateProvider {
        /**
         * Returns whether the virtual keyboard obscures the window. See {@code
         * KeyboardVisibilityDelegate#isKeyboardObscuring(View)}.
         */
        boolean isKeyboardVisible();

        /** Returns whether an insets animation of the virtual keyboard is running. */
        boolean isKeyboardAnimationRunning();

        /**
         * Returns whether the inset for the WebContents height is negative. This is true if the
         * inset that {@link CompositorViewHolder} applies now is negative, or if the latest inset
         * that it got is negative. A negative inset makes the WebContents taller than the view, to
         * counter the view resize that the virtual keyboard causes.
         */
        boolean isKeyboardCompensationActive();

        /**
         * Returns whether {@link CompositorViewHolder} has not applied the latest inset for the
         * WebContents height yet.
         */
        boolean isKeyboardInsetTransitionInProgress();
    }

    /**
     * Heights of the WebContents that are remembered, to keep the height steady while the virtual
     * keyboard shows or hides. A height is null until it is recorded.
     *
     * <p>Which heights are remembered depends on the virtual keyboard mode, so there is one
     * implementation for each group of modes. {@link #setMode(int)} creates a new one when the mode
     * changes, which also clears the heights.
     */
    private sealed interface StableWebContentsHeights
            permits StableWebContentsHeights.OutsetMode,
                    StableWebContentsHeights.ResizesContentMode {
        /** See {@link VirtualKeyboardState#clampWebContentsHeight(int, KeyboardStateProvider)}. */
        int clamp(int webContentsHeight, KeyboardStateProvider keyboardStateProvider);

        /** See {@link VirtualKeyboardState#onViewportSizeChanged(boolean)}. */
        void onViewportSizeChanged(boolean isKeyboardTransition);

        /** Clears all heights. */
        void clear();

        /**
         * The stable height for the modes of {@link
         * VirtualKeyboardState#isOutsetWebContentsMode()}.
         */
        final class OutsetMode implements StableWebContentsHeights {
            /**
             * A WebContents height that was recorded at a time when the virtual keyboard was not in
             * the middle of showing or hiding, so the height could be trusted.
             *
             * <p>In these modes the virtual keyboard must not change the WebContents height. But
             * while the keyboard shows or hides, Android resizes the view and reports the keyboard
             * inset at different times, so the height computed from them can be too large or too
             * small for a moment. This height is used instead when that can happen.
             */
            private @Nullable Integer mLastStableHeight;

            @Override
            public int clamp(int webContentsHeight, KeyboardStateProvider keyboardStateProvider) {
                if (!ChromeFeatureList.sVirtualKeyboardTransientInnerHeightFix.isEnabled()) {
                    return webContentsHeight;
                }

                if (ChromeFeatureList.sVirtualKeyboardLiveHeightOnceSettled.isEnabled()) {
                    // Once the keyboard has settled, the live height is right: it accounts for
                    // everything the keyboard changes, such as edge-to-edge padding that includes
                    // the navigation bar and browser controls that hide while the keyboard is
                    // showing. The renderer also learns about browser controls changes
                    // separately, so the height must follow them. Only hold the last settled
                    // height while a keyboard insets animation is running, when the keyboard inset
                    // and Android layout may be out of sync. See https://crbug.com/565837684.
                    if (keyboardStateProvider.isKeyboardAnimationRunning()
                            && mLastStableHeight != null) {
                        webContentsHeight = mLastStableHeight;
                    } else {
                        mLastStableHeight = webContentsHeight;
                    }
                } else if (!keyboardStateProvider.isKeyboardCompensationActive()
                        && !keyboardStateProvider.isKeyboardInsetTransitionInProgress()
                        && !keyboardStateProvider.isKeyboardVisible()) {
                    // Only refresh the baseline once keyboard state has fully settled.
                    mLastStableHeight = webContentsHeight;
                } else if (mLastStableHeight != null) {
                    // Clamp both directions while keyboard state is in flight.
                    webContentsHeight = mLastStableHeight;
                }
                return webContentsHeight;
            }

            @Override
            public void onViewportSizeChanged(boolean isKeyboardTransition) {
                // The last stable height is kept.
            }

            @Override
            public void clear() {
                mLastStableHeight = null;
            }
        }

        /** The stable heights for {@link VirtualKeyboardMode#RESIZES_CONTENT}. */
        final class ResizesContentMode implements StableWebContentsHeights {
            /**
             * The WebContents height from when the virtual keyboard was closed. While the keyboard
             * is open, the WebContents does not get a height above this one.
             */
            private @Nullable Integer mKeyboardClosedHeight;

            /**
             * The WebContents height from when the virtual keyboard was open. While the keyboard is
             * closed, the WebContents does not get a height below this one.
             */
            private @Nullable Integer mKeyboardOpenHeight;

            @Override
            public int clamp(int webContentsHeight, KeyboardStateProvider keyboardStateProvider) {
                if (!ChromeFeatureList.sVirtualKeyboardResizesContentTransientOvershootFix
                        .isEnabled()) {
                    return webContentsHeight;
                }

                if (keyboardStateProvider.isKeyboardVisible()) {
                    // Clamp transient height increases caused by browser controls hiding before
                    // the WindowAndroid layout has resized the view hierarchy for the opening
                    // keyboard.
                    if (mKeyboardClosedHeight != null) {
                        webContentsHeight = Math.min(webContentsHeight, mKeyboardClosedHeight);
                    }
                    // Track the open keyboard height. Using (< mKeyboardClosedHeight) as an upper
                    // bound ensures that intermediate IME animation frames are accommodated while
                    // rejecting transient spikes above the closed baseline.
                    if (webContentsHeight > 0
                            && (mKeyboardClosedHeight == null
                                    || webContentsHeight < mKeyboardClosedHeight)) {
                        mKeyboardOpenHeight = webContentsHeight;
                    }
                } else {
                    // Clamp transient height decreases caused by browser controls showing before
                    // the WindowAndroid layout has restored the view hierarchy for the closing
                    // keyboard.
                    if (mKeyboardOpenHeight != null) {
                        webContentsHeight = Math.max(webContentsHeight, mKeyboardOpenHeight);
                    }
                    // Track the closed page height. Using (> mKeyboardOpenHeight) as a lower bound
                    // ensures the baseline is updated only after window layout restoration
                    // completes.
                    if (webContentsHeight > 0
                            && (mKeyboardOpenHeight == null
                                    || webContentsHeight > mKeyboardOpenHeight)) {
                        mKeyboardClosedHeight = webContentsHeight;
                    }
                }
                return webContentsHeight;
            }

            @Override
            public void onViewportSizeChanged(boolean isKeyboardTransition) {
                // After a size change that does not come from the keyboard, the heights are for
                // the old size.
                if (!isKeyboardTransition) clear();
            }

            @Override
            public void clear() {
                mKeyboardClosedHeight = null;
                mKeyboardOpenHeight = null;
            }
        }
    }

    /**
     * The virtual keyboard mode that {@link CompositorViewHolder} uses for the tab. By default, the
     * virtual keyboard only resizes the visual viewport. Web content can use APIs that can change
     * this to cause the WebContents to be resized.
     */
    @VirtualKeyboardMode.EnumType private int mMode = VirtualKeyboardMode.RESIZES_VISUAL;

    /** The stable WebContents heights for {@link #mMode}. */
    private StableWebContentsHeights mStableWebContentsHeights =
            createStableWebContentsHeights(mMode);

    /**
     * Only used in {@link VirtualKeyboardMode#OVERLAYS_CONTENT} mode. In this mode, {@link
     * CompositorViewHolder} sends the overlay rect of the virtual keyboard to the WebContents of
     * the tab, which dispatches a geometrychange JavaScript event to the page. The rect is
     * non-empty while the keyboard is visible, and empty when the keyboard hides.
     *
     * <p>This flag is true if the last rect that was sent is empty, or if no rect was sent yet. It
     * makes sure that the empty rect is sent only once, and only to a WebContents that got a
     * non-empty rect before.
     *
     * <p>Reset to true when the foreground tab changes, because no rect was sent to the WebContents
     * of the new tab.
     */
    private boolean mIsLastOverlayRectEmpty = true;

    /** Returns the virtual keyboard mode. See {@link #mMode}. */
    @VirtualKeyboardMode.EnumType
    int getMode() {
        return mMode;
    }

    /**
     * Sets the virtual keyboard mode. If the mode changes, also clears the stable WebContents
     * heights.
     *
     * @param mode The new mode. Must not be {@link VirtualKeyboardMode#UNSET}.
     * @return Whether the mode changed.
     */
    boolean setMode(@VirtualKeyboardMode.EnumType int mode) {
        assert mode != VirtualKeyboardMode.UNSET;
        if (mMode == mode) return false;
        mMode = mode;
        mStableWebContentsHeights = createStableWebContentsHeights(mode);
        return true;
    }

    /**
     * Returns whether the mode is {@link VirtualKeyboardMode#OVERLAYS_CONTENT} or {@link
     * VirtualKeyboardMode#RESIZES_VISUAL}. In these modes the virtual keyboard does not resize the
     * WebContents, so {@link CompositorViewHolder} outsets the WebContents height to counter the
     * view resize that the keyboard causes.
     */
    boolean isOutsetWebContentsMode() {
        return isOutsetWebContentsMode(mMode);
    }

    /** See {@link #mIsLastOverlayRectEmpty}. */
    boolean isLastOverlayRectEmpty() {
        return mIsLastOverlayRectEmpty;
    }

    /** See {@link #mIsLastOverlayRectEmpty}. */
    void setIsLastOverlayRectEmpty(boolean isLastOverlayRectEmpty) {
        mIsLastOverlayRectEmpty = isLastOverlayRectEmpty;
    }

    /**
     * Called when the foreground tab changes. Resets {@link #mIsLastOverlayRectEmpty} to true.
     * Keeps the mode and the stable WebContents heights; {@link CompositorViewHolder} sets the mode
     * of the new tab afterwards.
     */
    void onTabChanged() {
        mIsLastOverlayRectEmpty = true;
    }

    /**
     * Called when the size of {@link CompositorViewHolder} changed.
     *
     * @param isKeyboardTransition Whether the virtual keyboard can be the reason for the change. If
     *     it is not, the stable WebContents heights for {@link VirtualKeyboardMode#RESIZES_CONTENT}
     *     are cleared.
     */
    void onViewportSizeChanged(boolean isKeyboardTransition) {
        mStableWebContentsHeights.onViewportSizeChanged(isKeyboardTransition);
    }

    /** Clears the stable WebContents heights. */
    void clearStableWebContentsHeights() {
        mStableWebContentsHeights.clear();
    }

    /**
     * Keeps the height of the WebContents of the tab steady while the virtual keyboard shows or
     * hides. In that time, the keyboard inset and the Android layout can be out of sync, and {@code
     * webContentsHeight} can be too large or too small for a moment.
     *
     * <p>Depending on the virtual keyboard mode and on the state of the keyboard, this method
     * records {@code webContentsHeight} as a stable height, or returns a stable height that it
     * recorded before.
     *
     * @param webContentsHeight The height computed from the size and the insets of {@link
     *     CompositorViewHolder}.
     * @param keyboardStateProvider Provides the state of the virtual keyboard.
     * @return The height to set on the WebContents.
     */
    int clampWebContentsHeight(int webContentsHeight, KeyboardStateProvider keyboardStateProvider) {
        return mStableWebContentsHeights.clamp(webContentsHeight, keyboardStateProvider);
    }

    private static boolean isOutsetWebContentsMode(@VirtualKeyboardMode.EnumType int mode) {
        return mode == VirtualKeyboardMode.OVERLAYS_CONTENT
                || mode == VirtualKeyboardMode.RESIZES_VISUAL;
    }

    private static StableWebContentsHeights createStableWebContentsHeights(
            @VirtualKeyboardMode.EnumType int mode) {
        if (isOutsetWebContentsMode(mode)) return new StableWebContentsHeights.OutsetMode();
        assert mode == VirtualKeyboardMode.RESIZES_CONTENT;
        return new StableWebContentsHeights.ResizesContentMode();
    }
}
