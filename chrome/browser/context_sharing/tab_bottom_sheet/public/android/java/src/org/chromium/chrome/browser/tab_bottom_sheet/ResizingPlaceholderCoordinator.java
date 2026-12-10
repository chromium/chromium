// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_bottom_sheet;

import android.view.View;

import androidx.annotation.Px;

import org.chromium.build.annotations.NullMarked;

/** Coordinates the view and visual transitions of resizing placeholders in Tab Bottom Sheet. */
@NullMarked
public interface ResizingPlaceholderCoordinator {
    /** Returns the root view of the placeholder to display behind WebContents. */
    View getView();

    /**
     * Updates the visible height of the placeholder and recalculates internal animations or alpha.
     *
     * @param visibleHeight The visible height in pixels.
     */
    void updateVisibleHeight(@Px int visibleHeight);

    /**
     * Updates the bottom inset of the resizing placeholder view to avoid overlapping system bars.
     *
     * @param bottomInset The bottom inset in pixels.
     */
    default void updateBottomInset(@Px int bottomInset) {}

    /**
     * Updates the top inset of the resizing placeholder view to match the web UI's top safe-area.
     *
     * @param topInset The top inset in pixels.
     */
    default void updateTopInset(@Px int topInset) {}

    /**
     * Notifies the coordinator whether the sheet is actively in resizing mode.
     *
     * @param isResizing True if resizing mode is active, false otherwise.
     */
    default void setIsResizing(boolean isResizing) {}

    /** Destroys the coordinator and cleans up any observers or resources. */
    default void destroy() {}
}
