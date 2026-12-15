// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.device.gamepad;

import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.verify;

import android.content.Context;
import android.hardware.input.InputManager;
import android.os.VibratorManager;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.MotionEvent.PointerCoords;
import android.view.MotionEvent.PointerProperties;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.shadow.api.Shadow;
import org.robolectric.shadows.InputDeviceBuilder;
import org.robolectric.shadows.ShadowInputManager;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.device.DeviceFeatureList;

/** Unit tests for {@link GamepadList}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    DeviceFeatureList.ANDROID_UNKNOWN_GAMEPAD_EXTRA_AXES,
    DeviceFeatureList.ANDROID_UNKNOWN_GAMEPAD_EXTRA_BUTTONS
})
@Config(
        sdk = BaseRobolectricTestRunner.MAX_SDK,
        shadows = GamepadListTest.ShadowInputDeviceNoVibrator.class)
public class GamepadListTest {
    private static final int DEVICE_ID = 42;

    /** Robolectric has no shadow for input device vibrators; report none. */
    @Implements(InputDevice.class)
    public static class ShadowInputDeviceNoVibrator {
        @Implementation
        protected VibratorManager getVibratorManager() {
            VibratorManager vibratorManager = Mockito.mock(VibratorManager.class);
            Mockito.when(vibratorManager.getVibratorIds()).thenReturn(new int[0]);
            return vibratorManager;
        }
    }

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private GamepadList.Natives mNativesMock;

    @Before
    public void setUp() {
        GamepadListJni.setInstanceForTesting(mNativesMock);

        InputDevice device =
                InputDeviceBuilder.newBuilder()
                        .setId(DEVICE_ID)
                        .setName("Test Gamepad")
                        .setSources(InputDevice.SOURCE_JOYSTICK | InputDevice.SOURCE_GAMEPAD)
                        .addMotionRange(
                                MotionEvent.AXIS_X, InputDevice.SOURCE_JOYSTICK, -1, 1, 0, 0, 0)
                        .addMotionRange(
                                MotionEvent.AXIS_Y, InputDevice.SOURCE_JOYSTICK, -1, 1, 0, 0, 0)
                        .addMotionRange(
                                MotionEvent.AXIS_Z, InputDevice.SOURCE_JOYSTICK, -1, 1, 0, 0, 0)
                        .addMotionRange(
                                MotionEvent.AXIS_RZ, InputDevice.SOURCE_JOYSTICK, -1, 1, 0, 0, 0)
                        .build();
        InputManager inputManager =
                (InputManager)
                        ContextUtils.getApplicationContext()
                                .getSystemService(Context.INPUT_SERVICE);
        ShadowInputManager shadowInputManager = Shadow.extract(inputManager);
        shadowInputManager.addInputDevice(device);

        GamepadList.onAttachedToWindow();
        GamepadList.setGamepadApiActiveForTesting(true);
    }

    @After
    public void tearDown() {
        GamepadList.onDetachedFromWindow();
    }

    @Test
    @Feature({"Gamepad"})
    public void testWindowFocusLossClearsAxesAndButtons() {
        Assert.assertTrue(GamepadList.onGenericMotionEvent(createJoystickMotionEvent()));
        Assert.assertTrue(
                GamepadList.dispatchKeyEvent(
                        createGamepadKeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BUTTON_A)));

        Snapshot before = grabData();
        Assert.assertEquals(1.0f, max(before.mAxes), 0.0001f);
        Assert.assertEquals(1.0f, before.mButtons[CanonicalButtonIndex.PRIMARY], 0.0001f);

        GamepadList.onFocusChanged(/* hasFocus= */ false);

        Snapshot after = grabData();
        Assert.assertEquals(0.0f, max(after.mAxes), 0.0001f);
        Assert.assertEquals(0.0f, after.mButtons[CanonicalButtonIndex.PRIMARY], 0.0001f);

        GamepadList.onFocusChanged(/* hasFocus= */ true);
        Assert.assertTrue(GamepadList.onGenericMotionEvent(createJoystickMotionEvent()));

        Snapshot resumed = grabData();
        Assert.assertEquals(1.0f, max(resumed.mAxes), 0.0001f);
    }

    @Test
    @Feature({"Gamepad"})
    public void testActionCancelClearsAxes() {
        Assert.assertTrue(
                GamepadList.onGenericMotionEvent(
                        createJoystickMotionEvent(MotionEvent.ACTION_MOVE)));
        Assert.assertEquals(1.0f, max(grabData().mAxes), 0.0001f);

        // InputDispatcher's cancel carries the last axis values; the device
        // must still clear them.
        Assert.assertTrue(
                GamepadList.onGenericMotionEvent(
                        createJoystickMotionEvent(MotionEvent.ACTION_CANCEL)));
        Assert.assertEquals(0.0f, max(grabData().mAxes), 0.0001f);

        Assert.assertTrue(
                GamepadList.onGenericMotionEvent(
                        createJoystickMotionEvent(MotionEvent.ACTION_MOVE)));
        Assert.assertEquals(1.0f, max(grabData().mAxes), 0.0001f);
    }

    private static class Snapshot {
        final float[] mAxes;
        final float[] mButtons;

        Snapshot(float[] axes, float[] buttons) {
            mAxes = axes;
            mButtons = buttons;
        }
    }

    private Snapshot grabData() {
        clearInvocations(mNativesMock);
        GamepadList.updateGamepadData(1);
        ArgumentCaptor<float[]> axesCaptor = ArgumentCaptor.forClass(float[].class);
        ArgumentCaptor<float[]> buttonsCaptor = ArgumentCaptor.forClass(float[].class);
        verify(mNativesMock)
                .setGamepadData(
                        anyLong(),
                        eq(0),
                        anyBoolean(),
                        eq(true),
                        anyString(),
                        anyInt(),
                        anyInt(),
                        anyLong(),
                        axesCaptor.capture(),
                        buttonsCaptor.capture(),
                        anyInt(),
                        anyBoolean());
        return new Snapshot(axesCaptor.getValue(), buttonsCaptor.getValue());
    }

    private static float max(float[] values) {
        float result = 0;
        for (float v : values) {
            result = Math.max(result, Math.abs(v));
        }
        return result;
    }

    private static MotionEvent createJoystickMotionEvent() {
        return createJoystickMotionEvent(MotionEvent.ACTION_MOVE);
    }

    private static MotionEvent createJoystickMotionEvent(int action) {
        PointerProperties props = new PointerProperties();
        props.id = 0;
        PointerCoords coords = new PointerCoords();
        coords.setAxisValue(MotionEvent.AXIS_RZ, 1.0f);
        return MotionEvent.obtain(
                /* downTime= */ 0,
                /* eventTime= */ 100,
                action,
                /* pointerCount= */ 1,
                new PointerProperties[] {props},
                new PointerCoords[] {coords},
                /* metaState= */ 0,
                /* buttonState= */ 0,
                /* xPrecision= */ 1,
                /* yPrecision= */ 1,
                DEVICE_ID,
                /* edgeFlags= */ 0,
                InputDevice.SOURCE_JOYSTICK,
                /* flags= */ 0);
    }

    private static KeyEvent createGamepadKeyEvent(int action, int keyCode) {
        return new KeyEvent(
                /* downTime= */ 0,
                /* eventTime= */ 100,
                action,
                keyCode,
                /* repeat= */ 0,
                /* metaState= */ 0,
                DEVICE_ID,
                /* scancode= */ 0,
                /* flags= */ 0,
                InputDevice.SOURCE_GAMEPAD);
    }
}
