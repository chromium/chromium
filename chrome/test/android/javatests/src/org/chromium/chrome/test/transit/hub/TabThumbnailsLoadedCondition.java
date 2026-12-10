// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.hub;

import android.graphics.drawable.BitmapDrawable;
import android.view.View;

import androidx.recyclerview.widget.LinearLayoutManager;
import androidx.recyclerview.widget.RecyclerView;
import androidx.recyclerview.widget.RecyclerView.LayoutManager;

import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.UiThreadCondition;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.tab_ui.TabThumbnailView;

import java.util.function.Supplier;

/**
 * Checks that all visible tab cards in the tab switcher RecyclerView have loaded non-placeholder
 * thumbnail bitmaps.
 */
@NullMarked
public class TabThumbnailsLoadedCondition extends UiThreadCondition {
    private final Supplier<RecyclerView> mRecyclerViewSupplier;

    public TabThumbnailsLoadedCondition(Supplier<RecyclerView> recyclerViewSupplier) {
        mRecyclerViewSupplier = dependOnSupplier(recyclerViewSupplier, "RecyclerView");
    }

    @Override
    protected ConditionStatus checkWithSuppliers() {
        return checkThumbnailsLoaded(mRecyclerViewSupplier.get());
    }

    /**
     * Checks that all visible tab cards in {@code recyclerView} have loaded non-placeholder
     * thumbnail bitmaps.
     */
    public static ConditionStatus checkThumbnailsLoaded(RecyclerView recyclerView) {
        return checkThumbnailsLoaded(recyclerView, /* position= */ null);
    }

    /**
     * Checks that the tab card at {@code position} in {@code recyclerView} has loaded a
     * non-placeholder thumbnail bitmap.
     */
    public static ConditionStatus checkThumbnailLoadedAtPosition(
            RecyclerView recyclerView, int position) {
        return checkThumbnailsLoaded(recyclerView, position);
    }

    private static ConditionStatus checkThumbnailsLoaded(
            RecyclerView recyclerView, @Nullable Integer position) {
        LayoutManager rawLayoutManager = recyclerView.getLayoutManager();
        if (!(rawLayoutManager instanceof LinearLayoutManager layoutManager)) {
            return notFulfilled("LayoutManager is null or not a LinearLayoutManager");
        }

        int start;
        int end;
        boolean requireThumbnail;
        if (position != null) {
            start = position;
            end = position;
            requireThumbnail = true;
        } else {
            start = layoutManager.findFirstVisibleItemPosition();
            end = layoutManager.findLastVisibleItemPosition();
            if (start == RecyclerView.NO_POSITION || end == RecyclerView.NO_POSITION) {
                return notFulfilled("No visible tab cards in RecyclerView");
            }
            requireThumbnail = false;
        }

        int checkedCount = 0;
        for (int i = start; i <= end; i++) {
            View itemView = layoutManager.findViewByPosition(i);
            if (itemView == null) {
                return notFulfilled("View at position %d is null", i);
            }

            TabThumbnailView thumbnailView = itemView.findViewById(R.id.tab_thumbnail);
            if (thumbnailView == null) {
                if (requireThumbnail) {
                    return notFulfilled("TabThumbnailView at position %d is null", i);
                }
                continue;
            }

            checkedCount++;
            boolean hasValidBitmap =
                    !thumbnailView.isPlaceholder()
                            && thumbnailView.getDrawable() instanceof BitmapDrawable bitmapDrawable
                            && bitmapDrawable.getBitmap() != null;
            if (!hasValidBitmap) {
                return notFulfilled("TabThumbnailView at position %d not yet loaded", i);
            }
        }

        if (checkedCount == 0) {
            return notFulfilled("No TabThumbnailView found in visible cards");
        }
        return fulfilled("All %d visible tab thumbnails loaded", checkedCount);
    }

    @Override
    public String buildDescription() {
        return "All visible tab thumbnails loaded";
    }
}
