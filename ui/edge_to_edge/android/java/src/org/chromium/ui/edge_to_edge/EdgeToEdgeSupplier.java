// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.edge_to_edge;

import androidx.annotation.IntDef;
import androidx.annotation.Px;

import org.chromium.build.annotations.MockedInTests;
import org.chromium.build.annotations.NullMarked;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** A supplier notifying of whether edge to edge is on and the value of the bottom inset. */
@NullMarked
@MockedInTests
public interface EdgeToEdgeSupplier {

    /**
     * Represents how web or native content should draw edge-to-edge (into the system bar insets).
     */
    @IntDef({
        EdgeToEdgeDrawMode.NONE,
        EdgeToEdgeDrawMode.SCROLLABLE,
        EdgeToEdgeDrawMode.FULL,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface EdgeToEdgeDrawMode {
        /** Content does not draw edge-to-edge. */
        int NONE = 0;

        /** Content may conditionally draw edge-to-edge when the user scrolls. */
        int SCROLLABLE = 1;

        /** Content draws edge-to-edge fully by default. */
        int FULL = 2;
    }

    /**
     * Notifies that a change has occurred that may require an update, and supplies the new bottom
     * inset in pixels.
     */
    interface ChangeObserver {

        /**
         * Notifies that a change has been made in the bottom inset and supplies the new inset. Note
         * that this inset may differ from the bottom inset passed to {@link EdgeToEdgePadAdjuster}s
         * (e.g. when browser controls are present but scrolled off).
         *
         * @param bottomInset The new bottom inset. This represents the height of the bottom
         *     navigation bar, regardless of whether the page is drawing edge-to-edge.
         * @param isDrawingToEdge Whether the Chrome is drawing edge-to-edge.
         * @param isPageOptInToEdge Whether the current web page is opted in edge-to-edge.
         * @deprecated Use {@link #onToEdgeChange(int, boolean, int)} instead.
         */
        @Deprecated
        void onToEdgeChange(
                @Px int bottomInset, boolean isDrawingToEdge, boolean isPageOptInToEdge);

        /**
         * Notifies that a change has been made in the bottom inset and supplies the new inset. Note
         * that this inset may differ from the bottom inset passed to {@link EdgeToEdgePadAdjuster}s
         * (e.g. when browser controls are present but scrolled off).
         *
         * @param bottomInset The new bottom inset. This represents the height of the bottom
         *     navigation bar, regardless of whether any content is drawn into the inset.
         * @param drawWindowToEdge Whether the app is drawing into the full window, including
         *     insets.
         * @param drawContentToEdge The {@link EdgeToEdgeDrawMode} for drawing content edge-to-edge.
         */
        default void onToEdgeChange(
                @Px int bottomInset,
                boolean drawWindowToEdge,
                @EdgeToEdgeDrawMode int drawContentToEdge) {
            onToEdgeChange(
                    bottomInset, drawWindowToEdge, drawContentToEdge == EdgeToEdgeDrawMode.FULL);
        }

        /**
         * Whether any constraint exists to retain web content to within the safe area.
         *
         * @param hasConstraint Whether to retain the web content within the safe area.
         */
        // TODO(https://crbug.com/385221500): Consider add hasConstraint to #onToEdgeChange.
        default void onSafeAreaConstraintChanged(boolean hasConstraint) {}
    }

    /** Registers an automatic adjuster of padding for a view. See {@link EdgeToEdgePadAdjuster}. */
    void registerAdjuster(EdgeToEdgePadAdjuster adjuster);

    void unregisterAdjuster(EdgeToEdgePadAdjuster adjuster);

    /**
     * Registers an observer to be called any time the system changes ToEdge or back.
     *
     * @param changeObserver a {@link ChangeObserver} that provides the new bottom inset.
     */
    void registerObserver(ChangeObserver changeObserver);

    void unregisterObserver(ChangeObserver changeObserver);
}
