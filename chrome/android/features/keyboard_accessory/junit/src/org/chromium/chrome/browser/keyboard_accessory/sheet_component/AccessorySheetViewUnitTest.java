// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.keyboard_accessory.sheet_component;

import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.os.Looper;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.MotionEvent.PointerCoords;
import android.view.MotionEvent.PointerProperties;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.View.OnClickListener;
import android.view.ViewGroup.LayoutParams;
import android.widget.FrameLayout;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;

/** Unit tests for {@link AccessorySheetView}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AccessorySheetViewUnitTest {
    private static final int CONTAINER_SIZE = 200;
    private static final float TAP_X = 100f;
    private static final float TAP_Y = 100f;

    private FrameLayout mContainer;
    private View mSheetChild;
    private OnClickListener mUnderlyingClickListener;
    private OnClickListener mSheetChildClickListener;

    @Before
    public void setUp() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();

        mContainer = new FrameLayout(activity);

        mUnderlyingClickListener = mock(OnClickListener.class);
        View underlyingSibling = new View(activity);
        underlyingSibling.setClickable(true);
        underlyingSibling.setOnClickListener(mUnderlyingClickListener);
        mContainer.addView(
                underlyingSibling,
                new FrameLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        AccessorySheetView accessorySheetView = new AccessorySheetView(activity, /* attrs= */ null);
        mSheetChildClickListener = mock(OnClickListener.class);
        mSheetChild = new View(activity);
        mSheetChild.setClickable(true);
        mSheetChild.setOnClickListener(mSheetChildClickListener);
        accessorySheetView.addView(
                mSheetChild,
                new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        mContainer.addView(
                accessorySheetView,
                new FrameLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        activity.setContentView(mContainer);
        int exactSpec = MeasureSpec.makeMeasureSpec(CONTAINER_SIZE, MeasureSpec.EXACTLY);
        mContainer.measure(exactSpec, exactSpec);
        mContainer.layout(/* l= */ 0, /* t= */ 0, CONTAINER_SIZE, CONTAINER_SIZE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.AUTOFILL_ENABLE_SECURITY_TOUCH_EVENT_FILTERING_ANDROID)
    public void testObscuredTouchConsumedWithoutFallingThroughToSibling() {
        assertTrue(dispatchTouch(MotionEvent.ACTION_DOWN, MotionEvent.FLAG_WINDOW_IS_OBSCURED));
        assertTrue(dispatchTouch(MotionEvent.ACTION_UP, MotionEvent.FLAG_WINDOW_IS_OBSCURED));
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mSheetChildClickListener, never()).onClick(any());
        verify(mUnderlyingClickListener, never()).onClick(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.AUTOFILL_ENABLE_SECURITY_TOUCH_EVENT_FILTERING_ANDROID)
    public void testPartiallyObscuredTouchConsumedWithoutFallingThroughToSibling() {
        assertTrue(
                dispatchTouch(
                        MotionEvent.ACTION_DOWN, MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED));
        assertTrue(
                dispatchTouch(
                        MotionEvent.ACTION_UP, MotionEvent.FLAG_WINDOW_IS_PARTIALLY_OBSCURED));
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mSheetChildClickListener, never()).onClick(any());
        verify(mUnderlyingClickListener, never()).onClick(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.AUTOFILL_ENABLE_SECURITY_TOUCH_EVENT_FILTERING_ANDROID)
    public void testUnobscuredTouchDispatchedToSheetChild() {
        assertTrue(dispatchTouch(MotionEvent.ACTION_DOWN, /* flags= */ 0));
        assertTrue(dispatchTouch(MotionEvent.ACTION_UP, /* flags= */ 0));
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mSheetChildClickListener, times(1)).onClick(mSheetChild);
        verify(mUnderlyingClickListener, never()).onClick(any());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.AUTOFILL_ENABLE_SECURITY_TOUCH_EVENT_FILTERING_ANDROID)
    public void testObscuredTouchDispatchedToSheetChildWhenFeatureDisabled() {
        assertTrue(dispatchTouch(MotionEvent.ACTION_DOWN, MotionEvent.FLAG_WINDOW_IS_OBSCURED));
        assertTrue(dispatchTouch(MotionEvent.ACTION_UP, MotionEvent.FLAG_WINDOW_IS_OBSCURED));
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mSheetChildClickListener, times(1)).onClick(mSheetChild);
        verify(mUnderlyingClickListener, never()).onClick(any());
    }

    private boolean dispatchTouch(int action, int flags) {
        PointerProperties[] properties = new PointerProperties[1];
        properties[0] = new PointerProperties();
        properties[0].id = 0;
        properties[0].toolType = MotionEvent.TOOL_TYPE_FINGER;

        PointerCoords[] coords = new PointerCoords[1];
        coords[0] = new PointerCoords();
        coords[0].x = TAP_X;
        coords[0].y = TAP_Y;

        MotionEvent event =
                MotionEvent.obtain(
                        /* downTime= */ 0L,
                        /* eventTime= */ 0L,
                        action,
                        /* pointerCount= */ 1,
                        properties,
                        coords,
                        /* metaState= */ 0,
                        /* buttonState= */ 0,
                        /* xPrecision= */ 1f,
                        /* yPrecision= */ 1f,
                        /* deviceId= */ 0,
                        /* edgeFlags= */ 0,
                        InputDevice.SOURCE_TOUCHSCREEN,
                        flags);
        try {
            return mContainer.dispatchTouchEvent(event);
        } finally {
            event.recycle();
        }
    }
}
