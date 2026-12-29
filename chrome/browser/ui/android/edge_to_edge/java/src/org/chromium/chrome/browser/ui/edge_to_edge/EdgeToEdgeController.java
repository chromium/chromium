// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.edge_to_edge;

import org.chromium.base.lifetime.Destroyable;
import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.edge_to_edge.EdgeToEdgePadAdjuster;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSupplier;

/**
 * Control drawing using the Android Edge to Edge Feature. This allows drawing under Android System
 * Bars.
 */
@NullMarked
// TODO(crbug.com/498302496): Long term, consolidate EdgeToEdgeSupplier and TopInsetProvider
// into a single interface.
public interface EdgeToEdgeController extends Destroyable, EdgeToEdgeSupplier, TopInsetProvider {
    /**
     * Returns the inset in DPs needed for the bottom UI to adjust views to draw below the Bottom
     * Nav Bar. Returns 0 when Edge To Edge is not enabled or when the controller is drawing the
     * page ToNormal. Note that this inset may differ from the bottom inset passed to {@link
     * EdgeToEdgePadAdjuster}s (e.g. when browser controls are present but scrolled off).
     */
    int getBottomInset();

    /**
     * Returns the inset in pixels needed for the bottom UI to adjust views to draw below the Bottom
     * Nav Bar. Returns 0 when Edge To Edge is not enabled or when the controller is drawing the
     * page ToNormal. Note that this inset may differ from the bottom inset passed to {@link
     * EdgeToEdgePadAdjuster}s (e.g. when browser controls are present but scrolled off).
     */
    int getBottomInsetPx();

    /**
     * Returns the inset in pixels needed for the bottom UI to adjust views to draw below the Bottom
     * Nav Bar. This value will persist even if the controller is not drawing the page ToEdge.
     */
    // TODO(crbug.com/367426935) Fold into the getBottomInset* methods
    int getSystemBottomInsetPx();

    /**
     * Returns the inset in pixels representing the system top inset (e.g. status bar height). This
     * value will persist even if the controller is not currently drawing the page to the top edge.
     */
    default int getSystemTopInsetPx() {
        return 0;
    }

    /**
     * Whether the system is drawing "toEdge" (i.e. the edge-to-edge wrapper has no bottom padding).
     * This could be due to the current page being opted into edge-to-edge, or a partial
     * edge-to-edge with the bottom chin present.
     */
    boolean isDrawingToEdge();

    /** Whether the system is drawing edge-to-edge at the top (under the status bar). */
    default boolean isDrawingToTopEdge() {
        return false;
    }

    /**
     * Returns whether the current webpage (via opt-in) or native page is drawing edge to edge to on
     * initial page load. Note that a page may still draw beneath the OS navigation bar without this
     * being true if the bottom chin ({@link EdgeToEdgeBottomChinCoordinator}) is enabled and has
     * been fully scrolled off.
     *
     * @deprecated Use {@link #getEdgeToEdgeDrawMode()} instead.
     */
    @Deprecated
    boolean isPageOptedIntoEdgeToEdge();

    /**
     * Returns the {@link EdgeToEdgeDrawMode} for drawing content edge-to-edge on the bottom
     * navigation bar inset.
     */
    default @EdgeToEdgeDrawMode int getEdgeToEdgeDrawMode() {
        // This is a transitional default implementation that bakes in assumptions from the impl
        // classes to avoid functional changes. Clean up once all classes implement this new method.
        if (!isDrawingToEdge()) {
            return EdgeToEdgeDrawMode.NONE;
        }
        return isPageOptedIntoEdgeToEdge()
                ? EdgeToEdgeDrawMode.FULL
                : EdgeToEdgeDrawMode.SCROLLABLE;
    }

    /**
     * Returns whether the current tab should draw top edge-to-edge with no top scalp (e.g. a native
     * page that supports top edge-to-edge). Returns false whenever {@link #isDrawingToTopEdge()} is
     * false (such as on unsupported configurations or while the status indicator is visible so the
     * top scalp is shown above the status indicator).
     */
    boolean tabShouldDrawFullTopEdgeToEdge();

    @Override
    default void addObserver(TopInsetProvider.Observer observer) {}

    @Override
    default void removeObserver(TopInsetProvider.Observer observer) {}

    /**
     * Sets whether the status indicator (e.g. offline indicator) is currently visible. When
     * visible, edge-to-edge on top is disabled to avoid the status indicator being obscured by the
     * status bar.
     *
     * <p>TODO(crbug.com/498302496): Ported from TopInsetCoordinator to maintain parity. In the long
     * term, replace this with a general top-control / TopControlsStacker locking mechanism.
     *
     * @param visible Whether the status indicator is visible.
     */
    default void setStatusIndicatorVisible(boolean visible) {}
}
