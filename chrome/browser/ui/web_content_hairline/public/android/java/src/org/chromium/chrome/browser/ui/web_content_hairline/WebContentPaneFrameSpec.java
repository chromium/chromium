// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.web_content_hairline;

import android.graphics.Rect;

import androidx.annotation.IntDef;
import androidx.annotation.Px;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.Objects;

/**
 * Immutable visual specification for a single WebContents pane frame rendered by {@code
 * WebContentPaneFrameView}.
 */
@NullMarked
public final class WebContentPaneFrameSpec {

    /** Stroke style for a pane frame outline. */
    @IntDef({
        OutlineStyle.DEFAULT,
        OutlineStyle.SPLIT_ACTIVE,
        OutlineStyle.SPLIT_INACTIVE,
        OutlineStyle.SPLIT_HIGHLIGHTED,
    })
    @Retention(RetentionPolicy.SOURCE)
    @Target(ElementType.TYPE_USE)
    public @interface OutlineStyle {
        /** Single-pane Side UI divider stroke (1dp). */
        int DEFAULT = 0;

        /** Active Split View pane outline stroke (1dp). */
        int SPLIT_ACTIVE = 1;

        /** Inactive Split View pane outline stroke (1dp). */
        int SPLIT_INACTIVE = 2;

        /** Highlighted active Split View pane outline stroke (3dp). */
        int SPLIT_HIGHLIGHTED = 3;
    }

    private final @Nullable Rect mBounds;
    private final boolean mDrawTopEdge;
    private final boolean mDrawLeftEdge;
    private final boolean mDrawRightEdge;
    private final boolean mDrawBottomEdge;
    private final @Px float mTopLeftRadiusPx;
    private final @Px float mTopRightRadiusPx;
    private final @Px float mBottomLeftRadiusPx;
    private final @Px float mBottomRightRadiusPx;
    private final boolean mUseRailSurfaceForBottomLeft;
    private final @OutlineStyle int mOutlineStyle;

    /* package */ WebContentPaneFrameSpec(
            @Nullable Rect bounds,
            boolean drawTopEdge,
            boolean drawLeftEdge,
            boolean drawRightEdge,
            boolean drawBottomEdge,
            @Px float topLeftRadiusPx,
            @Px float topRightRadiusPx,
            @Px float bottomLeftRadiusPx,
            @Px float bottomRightRadiusPx,
            boolean useRailSurfaceForBottomLeft,
            @OutlineStyle int outlineStyle) {
        mBounds = bounds == null ? null : new Rect(bounds);
        mDrawTopEdge = drawTopEdge;
        mDrawLeftEdge = drawLeftEdge;
        mDrawRightEdge = drawRightEdge;
        mDrawBottomEdge = drawBottomEdge;
        mTopLeftRadiusPx = sanitizeRadius(topLeftRadiusPx);
        mTopRightRadiusPx = sanitizeRadius(topRightRadiusPx);
        mBottomLeftRadiusPx = sanitizeRadius(bottomLeftRadiusPx);
        mBottomRightRadiusPx = sanitizeRadius(bottomRightRadiusPx);
        mUseRailSurfaceForBottomLeft = useRailSurfaceForBottomLeft;
        mOutlineStyle = outlineStyle;
    }

    /**
     * Creates a single-pane frame spec covering the full visible WebContents area for Side UI
     * hairlines and rounded corners.
     */
    public static WebContentPaneFrameSpec forSinglePane(
            boolean drawTopEdge,
            boolean drawLeftEdge,
            boolean drawRightEdge,
            @Px float topLeftRadiusPx,
            @Px float topRightRadiusPx,
            @Px float bottomLeftRadiusPx,
            boolean useRailSurfaceForBottomLeft) {
        return new WebContentPaneFrameSpec(
                /* bounds= */ null,
                drawTopEdge,
                drawLeftEdge,
                drawRightEdge,
                /* drawBottomEdge= */ false,
                topLeftRadiusPx,
                topRightRadiusPx,
                bottomLeftRadiusPx,
                /* bottomRightRadiusPx= */ 0f,
                useRailSurfaceForBottomLeft,
                OutlineStyle.DEFAULT);
    }

    /**
     * Creates a Split View pane frame spec with all four edges and uniform rounded corners.
     *
     * @param bounds Physical (non-RTL-mirrored) pixel bounds for this split pane relative to the
     *     top-left of the visible WebContents area (below visible top controls and to the right of
     *     any left-anchored Side UI).
     * @param cornerRadiusPx Uniform corner radius in pixels for all four corners.
     * @param outlineStyle The {@link OutlineStyle} for this split pane.
     */
    public static WebContentPaneFrameSpec forSplitPane(
            Rect bounds, @Px float cornerRadiusPx, @OutlineStyle int outlineStyle) {
        return new WebContentPaneFrameSpec(
                bounds,
                /* drawTopEdge= */ true,
                /* drawLeftEdge= */ true,
                /* drawRightEdge= */ true,
                /* drawBottomEdge= */ true,
                cornerRadiusPx,
                cornerRadiusPx,
                cornerRadiusPx,
                cornerRadiusPx,
                /* useRailSurfaceForBottomLeft= */ false,
                outlineStyle);
    }

    /**
     * Returns a copy of the pane bounds in physical (non-RTL-mirrored) pixels relative to the
     * top-left of the visible WebContents area (below visible top controls and to the right of any
     * left-anchored Side UI), or {@code null} when the pane covers the entire visible WebContents
     * area.
     */
    public @Nullable Rect getBounds() {
        return mBounds == null ? null : new Rect(mBounds);
    }

    /** Returns whether the top hairline edge should be drawn. */
    public boolean shouldDrawTopEdge() {
        return mDrawTopEdge;
    }

    /** Returns whether the left hairline edge should be drawn. */
    public boolean shouldDrawLeftEdge() {
        return mDrawLeftEdge;
    }

    /** Returns whether the right hairline edge should be drawn. */
    public boolean shouldDrawRightEdge() {
        return mDrawRightEdge;
    }

    /** Returns whether the bottom hairline edge should be drawn. */
    public boolean shouldDrawBottomEdge() {
        return mDrawBottomEdge;
    }

    /** Returns the top-left corner radius in pixels. */
    public @Px float getTopLeftRadiusPx() {
        return mTopLeftRadiusPx;
    }

    /** Returns the top-right corner radius in pixels. */
    public @Px float getTopRightRadiusPx() {
        return mTopRightRadiusPx;
    }

    /** Returns the bottom-left corner radius in pixels. */
    public @Px float getBottomLeftRadiusPx() {
        return mBottomLeftRadiusPx;
    }

    /** Returns the bottom-right corner radius in pixels. */
    public @Px float getBottomRightRadiusPx() {
        return mBottomRightRadiusPx;
    }

    /**
     * Returns whether the bottom-left exterior corner mask uses the Vertical Tabs rail surface
     * color (and omits the bottom-left stroke).
     */
    public boolean shouldUseRailSurfaceForBottomLeft() {
        return mUseRailSurfaceForBottomLeft;
    }

    /** Returns the {@link OutlineStyle} for this pane frame. */
    public @OutlineStyle int getOutlineStyle() {
        return mOutlineStyle;
    }

    /** Returns {@code true} if no edges and no rounded corners are drawn by this spec. */
    public boolean isEmpty() {
        return !mDrawTopEdge
                && !mDrawLeftEdge
                && !mDrawRightEdge
                && !mDrawBottomEdge
                && mTopLeftRadiusPx == 0f
                && mTopRightRadiusPx == 0f
                && mBottomLeftRadiusPx == 0f
                && mBottomRightRadiusPx == 0f;
    }

    @Override
    public boolean equals(@Nullable Object obj) {
        if (this == obj) return true;
        if (!(obj instanceof WebContentPaneFrameSpec other)) return false;
        return Objects.equals(mBounds, other.mBounds)
                && mDrawTopEdge == other.mDrawTopEdge
                && mDrawLeftEdge == other.mDrawLeftEdge
                && mDrawRightEdge == other.mDrawRightEdge
                && mDrawBottomEdge == other.mDrawBottomEdge
                && Float.compare(mTopLeftRadiusPx, other.mTopLeftRadiusPx) == 0
                && Float.compare(mTopRightRadiusPx, other.mTopRightRadiusPx) == 0
                && Float.compare(mBottomLeftRadiusPx, other.mBottomLeftRadiusPx) == 0
                && Float.compare(mBottomRightRadiusPx, other.mBottomRightRadiusPx) == 0
                && mUseRailSurfaceForBottomLeft == other.mUseRailSurfaceForBottomLeft
                && mOutlineStyle == other.mOutlineStyle;
    }

    @Override
    public int hashCode() {
        return Objects.hash(
                mBounds,
                mDrawTopEdge,
                mDrawLeftEdge,
                mDrawRightEdge,
                mDrawBottomEdge,
                mTopLeftRadiusPx,
                mTopRightRadiusPx,
                mBottomLeftRadiusPx,
                mBottomRightRadiusPx,
                mUseRailSurfaceForBottomLeft,
                mOutlineStyle);
    }

    private static @Px float sanitizeRadius(float radiusPx) {
        return radiusPx > 0f ? radiusPx : 0f;
    }
}
