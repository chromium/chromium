// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.edge_to_edge;

import androidx.annotation.ColorInt;

import org.chromium.base.lifetime.Destroyable;
import org.chromium.build.annotations.NullMarked;

/** Interface for setting system bar color. */
@NullMarked
public interface SystemBarColorHelper extends Destroyable {

    /**
     * Whether this color helper can handle status bar colors. Default to true if not implemented.
     */
    default boolean canSetStatusBarColor() {
        return true;
    }

    /** Set the status bar color. */
    void setStatusBarColor(@ColorInt int color);

    /**
     * Set the status bar color.
     *
     * @param color The status bar color.
     * @param forceLightIconColor whether to use light status bar icon color without checking the
     *     new status bar color.
     */
    default void setStatusBarColor(@ColorInt int color, boolean forceLightIconColor) {
        setStatusBarColor(color);
    }

    /**
     * Set the status bar color while specifying a separate background color to compute status bar
     * icon contrast from (e.g., when a scrollable system bar background has scrolled off-screen and
     * underlying content is visible behind the status bar icons).
     *
     * @param color The status bar color.
     * @param iconContrastColor The background color behind the status bar icons used to determine
     *     icon contrast when {@code forceLightIconColor} is false.
     * @param forceLightIconColor Whether to use light status bar icon color without checking {@code
     *     iconContrastColor}.
     */
    default void setStatusBarColor(
            @ColorInt int color, @ColorInt int iconContrastColor, boolean forceLightIconColor) {
        setStatusBarColor(color, forceLightIconColor);
    }

    /** Set the navigation bar color. */
    void setNavigationBarColor(@ColorInt int color);

    /** Set the navigation bar color. */
    void setNavigationBarDividerColor(@ColorInt int dividerColor);
}
