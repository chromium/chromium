// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.bubble;

import android.graphics.Rect;
import android.view.View;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.RectProvider;

/**
 * Describes where a bubble should attach.
 *
 * <p>Supports three modes:
 *
 * <ul>
 *   <li>Semantic browser-UI slot ({@link BubbleAnchorSlot}), resolved lazily by an
 *       embedder-supplied {@link Resolver} so both pure-Java and C++ features avoid tight coupling
 *       to toolbar {@link View} references. May be replaced by or bridged to {@link
 *       org.chromium.ui.interaction.ElementTracker} once browser UI elements are widely tracked on
 *       Android.
 *   <li>Explicit rectangle in DP relative to the top-left of the window (e.g. for web-content
 *       triggers from C++).
 *   <li>Direct Java {@link View} or {@link RectProvider} for custom Java-owned triggers.
 * </ul>
 */
@NullMarked
public final class BubbleAnchor {
    /** Resolves a {@link BubbleAnchor} into a live {@link RectProvider}. */
    @FunctionalInterface
    public interface Resolver {
        /**
         * Resolves {@code anchor} to a {@link RectProvider} in window coordinates (matching {@link
         * AnchoredPopupWindow}).
         *
         * <p>Because non-slot factory methods default {@link #getSlot()} to {@link
         * BubbleAnchorSlot#TOP_CENTER}, implementations should check anchor fields in precedence
         * order: {@link #getView()} -> {@link #getRectProvider()} -> {@link #getWindowRectDp()} ->
         * {@link #getSlot()}. Implementations should always return a valid provider, falling back
         * to a top-center viewport rect when a requested slot is unavailable.
         */
        RectProvider resolve(BubbleAnchor anchor);
    }

    private final @BubbleAnchorSlot int mSlot;
    private final @Nullable Rect mWindowRectDp;
    private final @Nullable View mView;
    private final @Nullable RectProvider mRectProvider;

    private BubbleAnchor(
            @BubbleAnchorSlot int slot,
            @Nullable Rect windowRectDp,
            @Nullable View view,
            @Nullable RectProvider rectProvider) {
        mSlot = slot;
        mWindowRectDp = windowRectDp != null ? new Rect(windowRectDp) : null;
        mView = view;
        mRectProvider = rectProvider;
    }

    /** Creates an anchor referencing a semantic browser-UI slot. */
    public static BubbleAnchor fromSlot(@BubbleAnchorSlot int slot) {
        return new BubbleAnchor(slot, null, null, null);
    }

    /** Creates an anchor from a rectangle in DP measured relative to the top-left of the window. */
    public static BubbleAnchor fromWindowRectDp(Rect rectDp) {
        return new BubbleAnchor(BubbleAnchorSlot.TOP_CENTER, rectDp, null, null);
    }

    /**
     * Creates an anchor attached directly to a Java {@link View}. A fresh {@link RectProvider} is
     * created per shown bubble on resolution so this anchor can be safely reused across bubbles.
     */
    public static BubbleAnchor fromView(View view) {
        return new BubbleAnchor(BubbleAnchorSlot.TOP_CENTER, null, view, null);
    }

    /**
     * Creates an anchor backed directly by a custom {@link RectProvider}.
     *
     * <p>Note: Because each bubble independently starts and stops observation on its resolved
     * {@link RectProvider}, a caller-supplied {@code rectProvider} must not be shared across
     * concurrently visible bubbles.
     */
    public static BubbleAnchor fromRectProvider(RectProvider rectProvider) {
        return new BubbleAnchor(BubbleAnchorSlot.TOP_CENTER, null, null, rectProvider);
    }

    public @BubbleAnchorSlot int getSlot() {
        return mSlot;
    }

    public @Nullable Rect getWindowRectDp() {
        return mWindowRectDp != null ? new Rect(mWindowRectDp) : null;
    }

    public @Nullable View getView() {
        return mView;
    }

    public @Nullable RectProvider getRectProvider() {
        return mRectProvider;
    }
}
