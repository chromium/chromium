// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.base.LocalizationUtils;

/**
 * A stacker that tells the {@link StripLayoutHelper} how to layer the views for tab strip. Tabs
 * will be stacked side by side and the entire strip will scroll. Tabs will never completely overlap
 * each other.
 */
@NullMarked
public class ScrollingStripStacker extends StripStacker {

    @Override
    public void pushDrawPropertiesToViews(
            StripLayoutView[] indexOrderedViews, float visibleLeftBound, float visibleRightBound) {
        for (int i = 0; i < indexOrderedViews.length; i++) {
            StripLayoutView view = indexOrderedViews[i];

            view.setDrawX(view.getIdealX() + view.getOffsetX());
            view.setDrawY(view.getOffsetY());
        }
        // Visibility is based on drawX - compute this after setting drawX / Y. Keep both halves of
        // a Split View renderable whenever either half is visible so the unified container never
        // clips out prematurely or evicts bitmaps mid-scroll.
        for (int i = 0; i < indexOrderedViews.length; i++) {
            StripLayoutView view = indexOrderedViews[i];
            boolean viewVisible = isVisible(view, visibleLeftBound, visibleRightBound);
            if (i + 1 < indexOrderedViews.length
                    && view instanceof StripLayoutTab firstTab
                    && indexOrderedViews[i + 1] instanceof StripLayoutTab secondTab
                    && StripLayoutUtils.areTabsInSameSplit(firstTab, secondTab)) {
                boolean anyVisible =
                        viewVisible || isVisible(secondTab, visibleLeftBound, visibleRightBound);
                firstTab.setVisible(anyVisible);
                secondTab.setVisible(anyVisible);
                i++;
            } else {
                view.setVisible(viewVisible);
            }
        }
    }

    private static boolean isVisible(
            StripLayoutView view, float visibleLeftBound, float visibleRightBound) {
        float drawXAccountingPadding = 0f;
        float width = 0f;
        if (view instanceof StripLayoutGroupTitle groupTitle) {
            float paddedX = groupTitle.getPaddedX();
            float paddedWidth = groupTitle.getPaddedWidth();
            float bottomIndicatorWidth = groupTitle.getBottomIndicatorWidth();

            drawXAccountingPadding = paddedX;
            if (LocalizationUtils.isLayoutRtl() && bottomIndicatorWidth > 0) {
                drawXAccountingPadding += paddedWidth - bottomIndicatorWidth;
            }
            width = Math.max(bottomIndicatorWidth, paddedWidth);
        } else if (view instanceof StripLayoutTab) {
            // Tabs do not have padding.
            drawXAccountingPadding = view.getDrawX();
            width = view.getWidth();
            if (width < StripLayoutTab.MIN_WIDTH) {
                // Hide the tab if its width is too small to properly display its favicon.
                return false;
            }
        } else {
            assert false : "Method should be invoked only for tabs and groups";
        }
        return (drawXAccountingPadding + width) >= visibleLeftBound
                && drawXAccountingPadding <= visibleRightBound;
    }
}
