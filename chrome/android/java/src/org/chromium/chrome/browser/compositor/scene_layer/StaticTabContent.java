// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.scene_layer;

import androidx.annotation.ColorInt;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.compositor.layouts.components.LayoutTab;
import org.chromium.chrome.browser.tab.TabId;

import java.util.Objects;

/**
 * The tab that {@link StaticTabSceneLayer} draws in a {@link StaticTabPane}. It only has what is
 * specific to the tab. It does not know where the tab is drawn, or which other tabs are drawn.
 */
@NullMarked
public final class StaticTabContent {
    /** The id of the tab to draw. */
    public final @TabId int tabId;

    /**
     * The tab's background color, used as a fallback fill behind the tab for any area of the pane
     * not covered by its live layer or thumbnail (for example, while loading or resizing).
     *
     * <p>This color is drawn by panes with bounds, not by panes without bounds (see {@link
     * StaticTabSceneProperties#BACKGROUND_COLOR}).
     */
    public final @ColorInt int backgroundColor;

    /**
     * Whether the live layer of the tab can be drawn. If not, a cached static thumbnail is drawn,
     * for example for a native page or a sad tab.
     */
    public final boolean canUseLiveTexture;

    /**
     * @param tabId The id of the tab to draw.
     * @param backgroundColor The color of the background of the tab.
     * @param canUseLiveTexture Whether the live layer of the tab can be drawn.
     */
    public StaticTabContent(
            @TabId int tabId, @ColorInt int backgroundColor, boolean canUseLiveTexture) {
        this.tabId = tabId;
        this.backgroundColor = backgroundColor;
        this.canUseLiveTexture = canUseLiveTexture;
    }

    /** Returns the {@link StaticTabContent} for the tab that {@code layoutTab} describes. */
    public static StaticTabContent fromLayoutTab(LayoutTab layoutTab) {
        return new StaticTabContent(
                layoutTab.getId(), layoutTab.getBackgroundColor(), layoutTab.canUseLiveTexture());
    }

    @Override
    public boolean equals(@Nullable Object other) {
        if (this == other) return true;
        if (!(other instanceof StaticTabContent that)) return false;
        return tabId == that.tabId
                && backgroundColor == that.backgroundColor
                && canUseLiveTexture == that.canUseLiveTexture;
    }

    @Override
    public int hashCode() {
        return Objects.hash(tabId, backgroundColor, canUseLiveTexture);
    }
}
