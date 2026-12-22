// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.messages;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import static org.chromium.components.messages.MessageBannerProperties.CLOSE_BUTTON_CLICK_LISTENER;
import static org.chromium.components.messages.MessageBannerProperties.ENABLE_CLOSE_BUTTON;
import static org.chromium.components.messages.MessageBannerProperties.IS_WITHIN_TAP_PROTECTION_PERIOD_SUPPLIER;
import static org.chromium.components.messages.MessageBannerProperties.MESSAGE_IDENTIFIER;

import android.content.Context;
import android.os.SystemClock;
import android.view.ContextThemeWrapper;
import android.view.InputDevice;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

import java.util.concurrent.atomic.AtomicBoolean;

/** Unit tests for {@link MessageBannerView}. */
@RunWith(BaseRobolectricTestRunner.class)
public class MessageBannerViewUnitTest {
    private MessageBannerView mMessageBannerView;
    private View mCloseButton;

    @Before
    public void setUp() {
        Context context =
                new ContextThemeWrapper(
                        ContextUtils.getApplicationContext(), R.style.Theme_BrowserUI_DayNight);
        mMessageBannerView =
                (MessageBannerView)
                        LayoutInflater.from(context)
                                .inflate(R.layout.message_banner_view, /* root= */ null);
        mCloseButton = mMessageBannerView.findViewById(R.id.message_close_button);
    }

    private static MotionEvent createHoverEvent(int action, int source, int toolType) {
        MotionEvent.PointerProperties properties = new MotionEvent.PointerProperties();
        properties.id = 0;
        properties.toolType = toolType;

        MotionEvent.PointerCoords coords = new MotionEvent.PointerCoords();
        coords.x = 0;
        coords.y = 0;

        long timeNowMillis = SystemClock.uptimeMillis();
        return MotionEvent.obtain(
                timeNowMillis,
                timeNowMillis,
                action,
                /* pointerCount= */ 1,
                new MotionEvent.PointerProperties[] {properties},
                new MotionEvent.PointerCoords[] {coords},
                /* metaState= */ 0,
                /* buttonState= */ 0,
                /* xPrecision= */ 1f,
                /* yPrecision= */ 1f,
                /* deviceId= */ 0,
                /* edgeFlags= */ 0,
                source,
                /* flags= */ 0);
    }

    /** Creates a hover event that matches an Android XR spatial pointer (hand gestures). */
    private static MotionEvent createTouchHoverEvent(int action) {
        return createHoverEvent(
                action, InputDevice.SOURCE_TOUCHSCREEN, MotionEvent.TOOL_TYPE_FINGER);
    }

    private void dispatchHoverEnter(MotionEvent hoverEnter) {
        mMessageBannerView.dispatchHoverEvent(hoverEnter);
        hoverEnter.recycle();
    }

    @Test
    public void testXrSpatialPointerHoverShowsCloseButton() {
        DeviceInfo.setIsXrForTesting(true);
        mMessageBannerView.enableCloseButton(true);

        dispatchHoverEnter(createTouchHoverEvent(MotionEvent.ACTION_HOVER_ENTER));

        assertEquals(View.VISIBLE, mCloseButton.getVisibility());
    }

    @Test
    public void testNonXrTouchHoverKeepsCloseButtonGone() {
        DeviceInfo.setIsXrForTesting(false);
        mMessageBannerView.enableCloseButton(true);

        dispatchHoverEnter(createTouchHoverEvent(MotionEvent.ACTION_HOVER_ENTER));

        assertEquals(View.GONE, mCloseButton.getVisibility());
    }

    @Test
    public void testXrMouseHoverShowsCloseButton() {
        DeviceInfo.setIsXrForTesting(true);
        mMessageBannerView.enableCloseButton(true);

        dispatchHoverEnter(
                createHoverEvent(
                        MotionEvent.ACTION_HOVER_ENTER,
                        InputDevice.SOURCE_MOUSE,
                        MotionEvent.TOOL_TYPE_MOUSE));

        assertEquals(View.VISIBLE, mCloseButton.getVisibility());
    }

    @Test
    public void testXrSpatialPointerHoverWithCloseButtonDisabledKeepsGone() {
        DeviceInfo.setIsXrForTesting(true);
        mMessageBannerView.enableCloseButton(false);

        dispatchHoverEnter(createTouchHoverEvent(MotionEvent.ACTION_HOVER_ENTER));

        assertEquals(View.GONE, mCloseButton.getVisibility());
    }

    @Test
    public void testXrStylusHoverKeepsCloseButtonGone() {
        DeviceInfo.setIsXrForTesting(true);
        mMessageBannerView.enableCloseButton(true);

        dispatchHoverEnter(
                createHoverEvent(
                        MotionEvent.ACTION_HOVER_ENTER,
                        InputDevice.SOURCE_TOUCHSCREEN,
                        MotionEvent.TOOL_TYPE_STYLUS));

        assertEquals(View.GONE, mCloseButton.getVisibility());
    }

    @Test
    public void testXrNonTouchscreenFingerHoverKeepsCloseButtonGone() {
        DeviceInfo.setIsXrForTesting(true);
        mMessageBannerView.enableCloseButton(true);

        // SOURCE_TOUCHPAD (captured touchpad) is neither a pointer event nor a spatial pointer.
        dispatchHoverEnter(
                createHoverEvent(
                        MotionEvent.ACTION_HOVER_ENTER,
                        InputDevice.SOURCE_TOUCHPAD,
                        MotionEvent.TOOL_TYPE_FINGER));

        assertEquals(View.GONE, mCloseButton.getVisibility());
    }

    @Test
    public void testXrHoverExitWithoutPrimaryButtonKeepsCloseButtonClickable() {
        DeviceInfo.setIsXrForTesting(true);
        AtomicBoolean closeClicked = new AtomicBoolean(false);
        PropertyModel model =
                new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                        .with(MESSAGE_IDENTIFIER, MessageIdentifier.TEST_MESSAGE)
                        .with(ENABLE_CLOSE_BUTTON, true)
                        .with(CLOSE_BUTTON_CLICK_LISTENER, (v) -> closeClicked.set(true))
                        .with(IS_WITHIN_TAP_PROTECTION_PERIOD_SUPPLIER, () -> false)
                        .build();
        PropertyModelChangeProcessor.create(
                model, mMessageBannerView, MessageBannerViewBinder::bind);

        dispatchHoverEnter(createTouchHoverEvent(MotionEvent.ACTION_HOVER_ENTER));
        assertEquals(View.VISIBLE, mCloseButton.getVisibility());

        // XR pinch dispatches ACTION_HOVER_EXIT with actionButton == 0 prior to ACTION_DOWN.
        MotionEvent hoverExit = createTouchHoverEvent(MotionEvent.ACTION_HOVER_EXIT);
        mMessageBannerView.dispatchHoverEvent(hoverExit);
        hoverExit.recycle();
        assertEquals(View.VISIBLE, mCloseButton.getVisibility());

        mCloseButton.performClick();
        assertTrue(closeClicked.get());
    }
}
