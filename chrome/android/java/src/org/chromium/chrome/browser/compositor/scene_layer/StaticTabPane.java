// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.scene_layer;

import android.graphics.Rect;

import androidx.annotation.Px;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Objects;

/**
 * A box in which {@link StaticTabSceneLayer} draws one tab. The box has the geometry, and its
 * {@link StaticTabContent} has what is specific to the tab. The panes of a scene are listed in
 * {@link StaticTabSceneProperties#PANES}.
 *
 * <p>A box has optional bounds. If the bounds exist, a tab will be clipped to the bounds.
 * Otherwise, a tab will be drawn at its own size.
 */
@NullMarked
public final class StaticTabPane {
    /**
     * The x-position of the box in px, relative to {@link
     * StaticTabSceneProperties#CONTENT_OFFSET_X}.
     */
    public final @Px float x;

    /**
     * The y-position of the box in px, relative to {@link
     * StaticTabSceneProperties#CONTENT_OFFSET_Y}.
     */
    public final @Px float y;

    /** The width of the box in px, or 0 if the box has no bounds. */
    public final @Px int width;

    /** The height of the box in px, or 0 if the box has no bounds. */
    public final @Px int height;

    /** The tab to draw in the box. */
    public final StaticTabContent content;

    private StaticTabPane(
            @Px float x, @Px float y, @Px int width, @Px int height, StaticTabContent content) {
        assert width >= 0 && height >= 0;
        this.x = x;
        this.y = y;
        this.width = width;
        this.height = height;
        this.content = content;
    }

    /**
     * Returns a pane without bounds for {@code content}.
     *
     * <p>The pane's top-left corner starts at ({@link StaticTabSceneProperties#CONTENT_OFFSET_X},
     * {@link StaticTabSceneProperties#CONTENT_OFFSET_Y}) in {@link StaticTabSceneLayer}'s
     * coordinate space.
     *
     * <p>This is the pane of a tab that is shown alone.
     */
    public static StaticTabPane unbounded(StaticTabContent content) {
        // TODO(crbug.com/598628688): Give this pane the real size of the content area, and remove
        // the convention that a size of 0 means a pane without bounds.
        return new StaticTabPane(
                /* x= */ 0.0f, /* y= */ 0.0f, /* width= */ 0, /* height= */ 0, content);
    }

    /**
     * Returns a pane with the position and size of {@code bounds} for {@code content}.
     *
     * @param bounds The pane bounds in px, in {@link StaticTabSceneLayer}'s coordinate space
     *     relative to ({@link StaticTabSceneProperties#CONTENT_OFFSET_X}, {@link
     *     StaticTabSceneProperties#CONTENT_OFFSET_Y}), so its top-left corner starts at {@code
     *     (CONTENT_OFFSET_X + bounds.left, CONTENT_OFFSET_Y + bounds.top)}. The bounds must not be
     *     empty: a size of 0 means a pane without bounds.
     * @param content The tab to draw in the pane.
     */
    public static StaticTabPane forBounds(Rect bounds, StaticTabContent content) {
        assert !bounds.isEmpty() : "A pane with bounds needs a size.";
        return new StaticTabPane(bounds.left, bounds.top, bounds.width(), bounds.height(), content);
    }

    /** Returns a pane with the same box and {@code newContent}. */
    public StaticTabPane withContent(StaticTabContent newContent) {
        return new StaticTabPane(x, y, width, height, newContent);
    }

    @Override
    public boolean equals(@Nullable Object other) {
        if (this == other) return true;
        if (!(other instanceof StaticTabPane that)) return false;
        return Float.compare(x, that.x) == 0
                && Float.compare(y, that.y) == 0
                && width == that.width
                && height == that.height
                && content.equals(that.content);
    }

    @Override
    public int hashCode() {
        return Objects.hash(x, y, width, height, content);
    }
}
