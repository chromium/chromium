// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Bundle;
import android.view.View;
import android.view.accessibility.AccessibilityEvent;

import androidx.core.view.accessibility.AccessibilityNodeInfoCompat;
import androidx.customview.widget.ExploreByTouchHelper;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.compositor.layouts.LayoutManagerImpl;
import org.chromium.chrome.browser.layouts.components.VirtualView;
import org.chromium.chrome.browser.layouts.components.VirtualView.VirtualViewPriority;
import org.chromium.ui.util.MotionEventUtils;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;

/**
 * Class used to provide a virtual view hierarchy to the Accessibility framework for {@link
 * CompositorViewHolder} and its contained items.
 */
@NullMarked
final class CompositorAccessibilityProvider extends ExploreByTouchHelper {
    private static final String PLACE_HOLDER_STRING = "";

    private final float mDpToPx;
    private final Supplier<@Nullable LayoutManagerImpl> mLayoutManagerSupplier;
    private final List<VirtualView> mVirtualViews = new ArrayList<>();
    private final Rect mPlaceHolderRect = new Rect(0, 0, 1, 1);
    private final RectF mTouchTarget = new RectF();
    private final Rect mPixelRect = new Rect();

    CompositorAccessibilityProvider(
            View forView, Supplier<@Nullable LayoutManagerImpl> layoutManagerSupplier) {
        super(forView);
        mDpToPx = forView.getContext().getResources().getDisplayMetrics().density;
        mLayoutManagerSupplier = layoutManagerSupplier;
    }

    @Override
    protected int getVirtualViewAt(float x, float y) {
        int id = INVALID_ID;
        @VirtualViewPriority int priority = VirtualViewPriority.INVALID;
        for (int i = 0; i < mVirtualViews.size(); i++) {
            final VirtualView view = mVirtualViews.get(i);
            if (view.getVirtualViewPriority() > priority
                    && view.checkClickedOrHovered(x / mDpToPx, y / mDpToPx)) {
                id = i;
                priority = view.getVirtualViewPriority();

                // If the maximum priority is found, we can stop iterating.
                if (priority == VirtualViewPriority.HIGH) break;
            }
        }

        return id;
    }

    @Override
    protected void getVisibleVirtualViews(List<Integer> virtualViewIds) {
        LayoutManagerImpl layoutManager = mLayoutManagerSupplier.get();
        if (layoutManager == null) return;
        mVirtualViews.clear();
        layoutManager.getVirtualViews(mVirtualViews);
        for (int i = 0; i < mVirtualViews.size(); i++) {
            virtualViewIds.add(i);
        }
    }

    @Override
    protected boolean onPerformActionForVirtualView(
            int virtualViewId, int action, @Nullable Bundle arguments) {
        switch (action) {
            case AccessibilityNodeInfoCompat.ACTION_CLICK:
                mVirtualViews
                        .get(virtualViewId)
                        .handleClick(
                                LayoutManagerImpl.time(),
                                MotionEventUtils.MOTION_EVENT_BUTTON_NONE,
                                0);
                return true;
            case AccessibilityNodeInfoCompat.ACTION_LONG_CLICK:
                VirtualView view = mVirtualViews.get(virtualViewId);
                if (view.hasLongClickAction()) {
                    return view.handleLongClick();
                }
                return false;
        }
        return false;
    }

    @Override
    protected void onPopulateEventForVirtualView(int virtualViewId, AccessibilityEvent event) {
        if (mVirtualViews.size() <= virtualViewId) {
            // TODO(clholgat): Remove this work around when the Android bug is fixed.
            // crbug.com/40387595
            event.setContentDescription(PLACE_HOLDER_STRING);
            return;
        }
        VirtualView view = mVirtualViews.get(virtualViewId);

        event.setContentDescription(getAccessibilityDescription(view));
        event.setClassName(CompositorViewHolder.class.getName());

        if (event.getEventType() == AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED) {
            // TODO(crbug.com/522892476): This is not the "proper" place to respond to a11y
            // events. It's intended to be a place to augment the AccessibilityEvent before it's
            // actually fired. We listen here, since ExploreByTouchHelper does not emit
            // #onPerformActionForVirtualView events on a11y focus. If we refactor to instead
            // use an AccessibilityNodeProvider, we likely can listen to this event in the
            // "proper" location.
            view.onAccessibilityFocused();
        }
    }

    @Override
    protected void onPopulateNodeForVirtualView(
            int virtualViewId, AccessibilityNodeInfoCompat node) {
        if (mVirtualViews.size() <= virtualViewId) {
            // TODO(clholgat): Remove this work around when the Android bug is fixed.
            // crbug.com/40387595
            node.setBoundsInParent(mPlaceHolderRect);
            node.setContentDescription(PLACE_HOLDER_STRING);
            return;
        }
        VirtualView view = mVirtualViews.get(virtualViewId);
        view.getTouchTarget(mTouchTarget);

        node.setBoundsInParent(rectToPx(mTouchTarget));
        node.setContentDescription(getAccessibilityDescription(view));
        node.setEnabled(view.isEnabled());
        node.setClassName(view.getAccessibilityClassName());
        if (view.hasClickAction()) {
            node.addAction(AccessibilityNodeInfoCompat.ACTION_CLICK);
            node.setClickable(true);
        }
        node.addAction(AccessibilityNodeInfoCompat.ACTION_FOCUS);
        if (view.hasLongClickAction()) {
            node.addAction(AccessibilityNodeInfoCompat.ACTION_LONG_CLICK);
            node.setLongClickable(true);
        }
    }

    private String getAccessibilityDescription(VirtualView view) {
        String accessibilityDescription = view.getAccessibilityDescription();
        // TODO(crbug.com/456622040): Prevent this from being null. It's unclear when that might
        //  be the case, so add an assert and fallback logic to prevent crashes in the meantime.
        if (accessibilityDescription == null) {
            assert false
                    : String.format(
                            "VirtualView of type %s unexpectedly had a null a11y description.",
                            view.getClass().getName());
            return PLACE_HOLDER_STRING;
        }
        return accessibilityDescription;
    }

    private Rect rectToPx(RectF rect) {
        RectF rectInPx =
                new RectF(
                        rect.left * mDpToPx,
                        rect.top * mDpToPx,
                        rect.right * mDpToPx,
                        rect.bottom * mDpToPx);

        rectInPx.roundOut(mPixelRect);

        // Ensure the Rect has a valid size to prevent an exception in ExploreByTouchHelper. See
        // crbug.com/559728348.
        if (mPixelRect.width() <= 0) {
            mPixelRect.right = mPixelRect.left + 1;
        }
        if (mPixelRect.height() <= 0) {
            mPixelRect.bottom = mPixelRect.top + 1;
        }
        return mPixelRect;
    }
}
