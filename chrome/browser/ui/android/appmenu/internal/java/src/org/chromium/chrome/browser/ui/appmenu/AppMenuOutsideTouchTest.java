// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.appmenu;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup.LayoutParams;
import android.widget.FrameLayout;
import android.widget.PopupWindow;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ui.appmenu.AppMenu.AppMenuPopup;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController;
import org.chromium.ui.widget.AnchoredPopupWindow;

/** Unit tests for how {@link AppMenu} handles outside touches on its main popup on XR. */
@RunWith(BaseRobolectricTestRunner.class)
public class AppMenuOutsideTouchTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private AppMenu.AppMenuVisibilityDelegate mVisibilityDelegate;
    @Mock private HierarchicalMenuController<AppMenuPopup> mHierarchicalMenuController;
    @Mock private AnchoredPopupWindow mFlyoutPopup;
    @Mock private PopupWindow mMainPopup;

    private AppMenu mAppMenu;
    private View mMainPopupRootView;
    private View mFlyoutContentView;
    private MotionEvent mEvent;

    @Before
    public void setUp() {
        DeviceInfo.setIsXrForTesting(true);
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        mAppMenu =
                new AppMenu(
                        mVisibilityDelegate, activity.getResources(), mHierarchicalMenuController);

        FrameLayout container = new FrameLayout(activity);
        activity.setContentView(
                container, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        mMainPopupRootView = new View(activity);
        mFlyoutContentView = new View(activity);
        container.addView(mMainPopupRootView, new FrameLayout.LayoutParams(300, 600));
        container.addView(mFlyoutContentView, new FrameLayout.LayoutParams(100, 300));
        ShadowLooper.idleMainLooper();

        // Relative to the main popup, the flyout covers [300, 400) x [100, 400).
        mMainPopupRootView.layout(0, 0, 300, 600);
        mFlyoutContentView.layout(300, 100, 400, 400);
        when(mFlyoutPopup.getContentView()).thenReturn(mFlyoutContentView);
        when(mFlyoutPopup.isShowing()).thenReturn(true);
    }

    @After
    public void tearDown() {
        if (mEvent != null) mEvent.recycle();
    }

    /** Returns a touch event at a position relative to the main popup window. */
    private MotionEvent createEvent(int action, float x, float y) {
        mEvent = MotionEvent.obtain(/* downTime= */ 0, /* eventTime= */ 0, action, x, y, 0);
        return mEvent;
    }

    @Test
    public void testOutsideTouchOnFlyout_isConsumed() {
        mAppMenu.maybeTrackFlyoutPopup(mFlyoutPopup);

        assertTrue(
                mAppMenu.isOutsideTouchOnFlyout(
                        mMainPopupRootView, createEvent(MotionEvent.ACTION_OUTSIDE, 350, 150)));
    }

    @Test
    public void testOutsideTouchNotOnFlyout_isNotConsumed() {
        mAppMenu.maybeTrackFlyoutPopup(mFlyoutPopup);

        // (450, 150) is to the right of the flyout.
        assertFalse(
                mAppMenu.isOutsideTouchOnFlyout(
                        mMainPopupRootView, createEvent(MotionEvent.ACTION_OUTSIDE, 450, 150)));
    }

    @Test
    public void testOutsideTouchWithoutFlyout_isNotConsumed() {
        assertFalse(
                mAppMenu.isOutsideTouchOnFlyout(
                        mMainPopupRootView, createEvent(MotionEvent.ACTION_OUTSIDE, 350, 150)));
    }

    @Test
    public void testOutsideTouchOnHiddenFlyout_isNotConsumed() {
        when(mFlyoutPopup.isShowing()).thenReturn(false);
        mAppMenu.maybeTrackFlyoutPopup(mFlyoutPopup);

        assertFalse(
                mAppMenu.isOutsideTouchOnFlyout(
                        mMainPopupRootView, createEvent(MotionEvent.ACTION_OUTSIDE, 350, 150)));
    }

    @Test
    public void testOutsideTouchOnFlyoutWithoutContent_isNotConsumed() {
        when(mFlyoutPopup.getContentView()).thenReturn(null);
        mAppMenu.maybeTrackFlyoutPopup(mFlyoutPopup);

        assertFalse(
                mAppMenu.isOutsideTouchOnFlyout(
                        mMainPopupRootView, createEvent(MotionEvent.ACTION_OUTSIDE, 350, 150)));
    }

    @Test
    public void testInsideTouch_isNotConsumed() {
        mAppMenu.maybeTrackFlyoutPopup(mFlyoutPopup);

        assertFalse(
                mAppMenu.isOutsideTouchOnFlyout(
                        mMainPopupRootView, createEvent(MotionEvent.ACTION_DOWN, 350, 150)));
    }

    @Test
    public void testXr_interceptsTouchesOnMainPopup() {
        mAppMenu.maybeInterceptOutsideTouchesOnFlyouts(mMainPopup);

        verify(mMainPopup).setTouchInterceptor(notNull());
    }

    @Test
    public void testNonXr_doesNotInterceptTouchesOnMainPopup() {
        DeviceInfo.setIsXrForTesting(false);

        mAppMenu.maybeInterceptOutsideTouchesOnFlyouts(mMainPopup);

        verify(mMainPopup, never()).setTouchInterceptor(any());
    }

    @Test
    public void testNonXr_doesNotTrackFlyouts() {
        DeviceInfo.setIsXrForTesting(false);

        mAppMenu.maybeTrackFlyoutPopup(mFlyoutPopup);

        verify(mFlyoutPopup, never()).addOnDismissListener(any());
        assertFalse(
                mAppMenu.isOutsideTouchOnFlyout(
                        mMainPopupRootView, createEvent(MotionEvent.ACTION_OUTSIDE, 350, 150)));
    }

    @Test
    public void testXr_stopsTrackingDismissedFlyout() {
        mAppMenu.maybeTrackFlyoutPopup(mFlyoutPopup);
        ArgumentCaptor<PopupWindow.OnDismissListener> dismissListener =
                ArgumentCaptor.forClass(PopupWindow.OnDismissListener.class);
        verify(mFlyoutPopup).addOnDismissListener(dismissListener.capture());

        dismissListener.getValue().onDismiss();

        assertFalse(
                mAppMenu.isOutsideTouchOnFlyout(
                        mMainPopupRootView, createEvent(MotionEvent.ACTION_OUTSIDE, 350, 150)));
    }
}
