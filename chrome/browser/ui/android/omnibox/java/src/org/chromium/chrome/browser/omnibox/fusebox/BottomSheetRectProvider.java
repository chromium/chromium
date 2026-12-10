// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.fusebox;

import android.graphics.Rect;
import android.view.View;
import android.view.View.OnLayoutChangeListener;

import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.ui.util.CommonOnLayoutChangeListeners;
import org.chromium.ui.widget.RectProvider;

/**
 * A {@link RectProvider} that dynamically tracks the Activity window's bottom bounds via its root
 * view.
 */
@NullMarked
class BottomSheetRectProvider extends RectProvider {
    private final View mRootView;
    private final OnLayoutChangeListener mOnLayoutChangeListener =
            CommonOnLayoutChangeListeners.createSizeChangedListener(
                    () -> PostTask.postTask(TaskTraits.UI_DEFAULT, this::updateRect));

    /**
     * @param rootView The Activity's root view whose dimensions define the window bounds.
     */
    BottomSheetRectProvider(View rootView) {
        mRootView = rootView;
        mRootView.addOnLayoutChangeListener(mOnLayoutChangeListener);
        updateRect();
    }

    /** Destroy this object. */
    public void destroy() {
        mRootView.removeOnLayoutChangeListener(mOnLayoutChangeListener);
    }

    /**
     * Calculates the target coordinates for the bottom sheet popup in window-relative coordinates
     * (origin at the top-left of the Activity's window).
     */
    private void updateRect() {
        int width = mRootView.getWidth();
        int height = mRootView.getHeight();
        Rect bounds = new Rect(0, height, width, height);

        // Apply maximum width constraint and center horizontally.
        int maxWidth =
                mRootView
                        .getResources()
                        .getDimensionPixelSize(R.dimen.fusebox_bottom_sheet_max_width);
        if (width > maxWidth) {
            int centerX = width / 2;
            int halfWidth = maxWidth / 2;
            bounds.left = centerX - halfWidth;
            bounds.right = centerX + halfWidth;
        }

        if (!bounds.equals(getRect())) {
            setRect(bounds);
        }
    }
}
