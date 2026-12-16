// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.web_content_hairline;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Rect;
import android.util.AttributeSet;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;

import com.google.errorprone.annotations.DoNotMock;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Custom container hosting pooled {@link WebContentPaneFrameView} overlays. */
@NullMarked
@DoNotMock
/* package */ final class WebContentHairlineContainer extends FrameLayout {
    // Pane bounds are in physical container coordinates, so Gravity.LEFT must be used rather than
    // Gravity.START to avoid RTL mirroring of leftMargin.
    @SuppressLint("RtlHardcoded")
    private static final int PANE_GRAVITY = Gravity.TOP | Gravity.LEFT;

    private static final int MAX_PANE_COUNT = 2;

    private final List<WebContentPaneFrameView> mFrameViews = new ArrayList<>();
    private boolean mIsIncognito;

    /** Constructor for inflating from XML. */
    public WebContentHairlineContainer(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
    }

    /* package */ void setPaneFrames(List<WebContentPaneFrameSpec> specs) {
        int count = specs.size();
        assert count <= MAX_PANE_COUNT;
        for (int i = 0; i < count; i++) {
            WebContentPaneFrameSpec spec = specs.get(i);
            boolean isEmpty = spec.isEmpty();

            WebContentPaneFrameView frameView;
            if (i < mFrameViews.size()) {
                frameView = mFrameViews.get(i);
                LayoutParams lp = (LayoutParams) frameView.getLayoutParams();
                if (!isEmpty && applyBoundsToLayoutParams(lp, spec.getBounds())) {
                    frameView.setLayoutParams(lp);
                }
            } else {
                frameView = new WebContentPaneFrameView(getContext());
                frameView.setIncognitoState(mIsIncognito);
                LayoutParams lp = new LayoutParams(0, 0, PANE_GRAVITY);
                applyBoundsToLayoutParams(lp, spec.getBounds());
                mFrameViews.add(frameView);
                addView(frameView, lp);
            }

            frameView.applySpec(spec);
            frameView.setVisibility(isEmpty ? View.GONE : View.VISIBLE);
        }

        for (int i = mFrameViews.size() - 1; i >= count; i--) {
            removeView(mFrameViews.remove(i));
        }
    }

    private static boolean applyBoundsToLayoutParams(LayoutParams lp, @Nullable Rect bounds) {
        int targetWidth = bounds == null ? LayoutParams.MATCH_PARENT : Math.max(0, bounds.width());
        int targetHeight =
                bounds == null ? LayoutParams.MATCH_PARENT : Math.max(0, bounds.height());
        int targetLeftMargin = bounds == null ? 0 : bounds.left;
        int targetTopMargin = bounds == null ? 0 : bounds.top;

        if (lp.width == targetWidth
                && lp.height == targetHeight
                && lp.leftMargin == targetLeftMargin
                && lp.topMargin == targetTopMargin) {
            return false;
        }
        lp.width = targetWidth;
        lp.height = targetHeight;
        lp.leftMargin = targetLeftMargin;
        lp.topMargin = targetTopMargin;
        return true;
    }

    /* package */ void setIncognitoState(boolean isIncognito) {
        if (mIsIncognito == isIncognito) return;
        mIsIncognito = isIncognito;
        for (int i = 0; i < mFrameViews.size(); i++) {
            mFrameViews.get(i).setIncognitoState(isIncognito);
        }
    }

    // ============================================================================================
    // Testing methods
    // ============================================================================================

    /* package */ List<WebContentPaneFrameView> getFrameViewsForTesting() {
        return Collections.unmodifiableList(mFrameViews);
    }

    /* package */ boolean isIncognitoForTesting() {
        return mIsIncognito;
    }
}
