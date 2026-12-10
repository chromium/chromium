// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.UserData;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsSnapHintAction;
import org.chromium.ui.base.WindowAndroid;

/**
 * Helper that coordinates the browser controls offsets from the perspective of a particular Tab.
 *
 * <p>The offsets come from the renderer, which positions the browser controls. With CIB, the
 * browser positions the controls instead, so the offsets come from BrowserControlsManager and
 * reflect the position of the Android controls.
 */
@NullMarked
public class TabBrowserControlsOffsetHelper implements TabObserver, UserData {
    @VisibleForTesting
    public static final Class<TabBrowserControlsOffsetHelper> USER_DATA_KEY =
            TabBrowserControlsOffsetHelper.class;

    private static @Nullable TabBrowserControlsOffsetHelper sInstanceForTesting;

    private final TabImpl mTab;

    private int mTopControlsOffset;
    private int mBottomControlsOffset;
    private int mContentOffset;
    private int mTopControlsMinHeightOffset;
    private int mBottomControlsMinHeightOffset;

    /** {@code true} if offset was changed by compositor. */
    private boolean mOffsetInitialized;

    /**
     * Get (or lazily create) the offset helper for a particular Tab.
     *
     * @param tab The tab whose helper is being retrieved.
     * @return The offset helper for a given tab.
     */
    public static TabBrowserControlsOffsetHelper get(Tab tab) {
        if (sInstanceForTesting != null) return sInstanceForTesting;
        TabBrowserControlsOffsetHelper helper = tab.getUserDataHost().getUserData(USER_DATA_KEY);
        if (helper == null) {
            helper = new TabBrowserControlsOffsetHelper(tab);
            tab.getUserDataHost().setUserData(USER_DATA_KEY, helper);
        }
        return helper;
    }

    public static void setInstanceForTesting(TabBrowserControlsOffsetHelper instance) {
        sInstanceForTesting = instance;
        ResettersForTesting.register(() -> sInstanceForTesting = null);
    }

    private TabBrowserControlsOffsetHelper(Tab tab) {
        mTab = (TabImpl) tab;
        tab.addObserver(this);
    }

    @Override
    public void destroy() {
        mTab.removeObserver(this);
    }

    /**
     * Sets new top control, content, and min-height offset, from the renderer, or with CIB from
     * BrowserControlsManager.
     *
     * @param topControlsOffset Top control offset.
     * @param contentOffset Content offset.
     * @param topControlsMinHeightOffset Current min-height offset for the top controls that may be
     *     changing as a result of an in-progress min-height change animation.
     * @param bottomControlsOffset Bottom control offset.
     * @param bottomControlsMinHeightOffset Current min-height offset for the bottom controls that
     *     may be changing as a result of an in-progress min-height change animation.
     */
    public void setOffsets(
            int topControlsOffset,
            int contentOffset,
            int topControlsMinHeightOffset,
            int bottomControlsOffset,
            int bottomControlsMinHeightOffset) {
        if (mOffsetInitialized
                && topControlsOffset == mTopControlsOffset
                && mContentOffset == contentOffset
                && mTopControlsMinHeightOffset == topControlsMinHeightOffset
                && mBottomControlsOffset == bottomControlsOffset
                && mBottomControlsMinHeightOffset == bottomControlsMinHeightOffset) {
            return;
        }
        mTopControlsOffset = topControlsOffset;
        mContentOffset = contentOffset;
        mTopControlsMinHeightOffset = topControlsMinHeightOffset;
        mBottomControlsOffset = bottomControlsOffset;
        mBottomControlsMinHeightOffset = bottomControlsMinHeightOffset;
        notifyControlsOffsetChanged();
    }

    /**
     * Forwards a browser controls snap hint from the renderer to the tab observers.
     *
     * @param action Whether the controls must show, can show, or can hide.
     * @param slowness How long animating the controls would take at the current scroll velocity,
     *     relative to the maximum animation duration, in [0, 1].
     * @param isScrollEndOrInertial Whether the user has lifted their finger.
     */
    void notifyControlsSnapHintChanged(
            @BrowserControlsSnapHintAction int action,
            float slowness,
            boolean isScrollEndOrInertial) {
        for (TabObserver observer : mTab.getTabObservers()) {
            observer.onBrowserControlsSnapHintChanged(
                    mTab, action, slowness, isScrollEndOrInertial);
        }
    }

    private void notifyControlsOffsetChanged() {
        mOffsetInitialized = true;
        for (TabObserver observer : mTab.getTabObservers()) {
            observer.onBrowserControlsOffsetChanged(
                    mTab,
                    mTopControlsOffset,
                    mBottomControlsOffset,
                    mContentOffset,
                    mTopControlsMinHeightOffset,
                    mBottomControlsMinHeightOffset);
        }
    }

    @Override
    public void onCrash(Tab tab) {
        mTopControlsOffset = 0;
        mBottomControlsOffset = 0;
        mContentOffset = 0;
        mOffsetInitialized = false;
    }

    @Override
    public void onActivityAttachmentChanged(Tab tab, @Nullable WindowAndroid window) {
        // Intentionally do nothing to prevent automatic observer removal on detachment.
    }

    /** Returns the top control offset. */
    public int topControlsOffset() {
        return mTopControlsOffset;
    }

    /** Returns the bottom control offset. */
    public int bottomControlsOffset() {
        return mBottomControlsOffset;
    }

    /** Returns the content offset. */
    public int contentOffset() {
        return mContentOffset;
    }

    /** Returns the top controls min-height offset. */
    public int topControlsMinHeightOffset() {
        return mTopControlsMinHeightOffset;
    }

    /** Returns the bottom controls min-height offset. */
    public int bottomControlsMinHeightOffset() {
        return mBottomControlsMinHeightOffset;
    }

    /** Returns whether the control offset is initialized by compositor. */
    public boolean offsetInitialized() {
        return mOffsetInitialized;
    }
}
