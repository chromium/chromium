// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.device.gamepad;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.greaterThanOrEqualTo;
import static org.hamcrest.Matchers.lessThan;

import android.os.Build;
import android.view.KeyEvent;
import android.view.MotionEvent;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.device.DeviceFeatureList;

import java.util.Arrays;
import java.util.BitSet;

/** Verify no regressions in gamepad mappings. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    DeviceFeatureList.ANDROID_UNKNOWN_GAMEPAD_EXTRA_AXES,
    DeviceFeatureList.ANDROID_UNKNOWN_GAMEPAD_EXTRA_BUTTONS
})
public class GamepadMappingsTest {
    private static final float ERROR_TOLERANCE = 0.000001f;

    /**
     * Product ID for Xbox One S gamepads with updated firmware connected over Bluetooth.
     * Microsoft released a firmware update for this gamepad that changes the button and axis
     * assignments. We distinguish between them by comparing the product ID.
     */
    private static final int XBOX_ONE_S_PRODUCT_ID = 0x02fd;

    /** The device ID string for Xbox One S gamepads connected over Bluetooth. */
    private static final String XBOX_WIRELESS_DEVICE_NAME = "Xbox Wireless Controller";

    /** Set bits indicate that we don't expect the button at mMappedButtons[index] to be mapped. */
    private final BitSet mUnmappedButtons = new BitSet(CanonicalButtonIndex.COUNT);

    /** Set bits indicate that we don't expect the axis at mMappedAxes[index] to be mapped. */
    private final BitSet mUnmappedAxes = new BitSet(CanonicalAxisIndex.COUNT);

    private final float[] mMappedButtons = new float[CanonicalButtonIndex.COUNT + 2];
    private final float[] mMappedAxes = new float[CanonicalAxisIndex.COUNT];
    private final float[] mRawButtons = new float[GamepadDevice.MAX_RAW_BUTTON_VALUES];
    private final float[] mRawAxes = new float[GamepadDevice.MAX_RAW_AXIS_VALUES];

    @Before
    public void setUp() {
        // By default, we expect every button and axis to be mapped.
        mUnmappedButtons.clear();
        mUnmappedAxes.clear();

        // Start with all the mapped values as unmapped.
        Arrays.fill(mMappedButtons, Float.NaN);
        Arrays.fill(mMappedAxes, Float.NaN);

        // Set each raw value to something unique.
        for (int i = 0; i < GamepadDevice.MAX_RAW_AXIS_VALUES; i++) {
            mRawAxes[i] = -i - 1.0f;
        }
        for (int i = 0; i < GamepadDevice.MAX_RAW_BUTTON_VALUES; i++) {
            mRawButtons[i] = i + 1.0f;
        }
    }

    @Test
    @Feature({"Gamepad"})
    public void testShieldGamepadMappings() {
        GamepadMappings mappings =
                GamepadMappings.getMappings(GamepadMappings.NVIDIA_SHIELD_DEVICE_NAME_PREFIX);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        assertShieldGamepadMappings(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testXBox360GamepadMappings() {
        GamepadMappings mappings =
                GamepadMappings.getMappings(GamepadMappings.MICROSOFT_XBOX_PAD_DEVICE_NAME);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        assertShieldGamepadMappings(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testPS3SixAxisGamepadMappings() {
        GamepadMappings mappings =
                GamepadMappings.getMappings(GamepadMappings.PS_DUALSHOCK_3_SIXAXIS_DEVICE_NAME);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        if (android.os.Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            // Changes in Android 9 caused the DualShock 3 and SIXAXIS mappings to change.
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.PRIMARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_A],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.SECONDARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_B],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.TERTIARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_X],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.QUATERNARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_Y],
                    ERROR_TOLERANCE);
        } else {
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.PRIMARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_X],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.SECONDARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_Y],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.TERTIARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_A],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.QUATERNARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_B],
                    ERROR_TOLERANCE);
        }

        assertMappedTriggerButtonsToTopShoulder();
        assertMappedCommonThumbstickButtons();
        assertMappedCommonDpadButtons();
        assertMappedCommonStartSelectMetaButtons();
        assertMappedTriggerAxesToBottomShoulder();
        assertMappedXYAxes();
        assertMappedZAndRZAxesToRightStick();

        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testSamsungEIGP20GamepadMappings() {
        GamepadMappings mappings =
                GamepadMappings.getMappings(GamepadMappings.SAMSUNG_EI_GP20_DEVICE_NAME);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        assertMappedCommonXYABButtons();
        assertMappedUpperTriggerButtonsToBottomShoulder();
        assertMappedCommonThumbstickButtons();
        assertMappedCommonStartSelectMetaButtons();
        assertMappedHatAxisToDpadButtons();
        assertMappedXYAxes();
        assertMappedRXAndRYAxesToRightStick();

        expectNoShoulderButtons();
        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testAmazonFireGamepadMappings() {
        GamepadMappings mappings =
                GamepadMappings.getMappings(GamepadMappings.AMAZON_FIRE_DEVICE_NAME);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        assertMappedCommonXYABButtons();
        assertMappedPedalAxesToBottomShoulder();
        assertMappedCommonThumbstickButtons();
        assertMappedCommonStartSelectMetaButtons();
        assertMappedTriggerButtonsToTopShoulder();
        assertMappedHatAxisToDpadButtons();
        assertMappedXYAxes();
        assertMappedZAndRZAxesToRightStick();

        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testUnknownXBox360GamepadMappings() {
        int[] axes =
                new int[] {
                    MotionEvent.AXIS_X,
                    MotionEvent.AXIS_Y,
                    MotionEvent.AXIS_Z,
                    MotionEvent.AXIS_RZ,
                    MotionEvent.AXIS_LTRIGGER,
                    MotionEvent.AXIS_RTRIGGER,
                    MotionEvent.AXIS_HAT_X,
                    MotionEvent.AXIS_HAT_Y
                };
        BitSet buttons = new BitSet();
        buttons.set(KeyEvent.KEYCODE_BUTTON_A);
        buttons.set(KeyEvent.KEYCODE_BUTTON_B);
        buttons.set(KeyEvent.KEYCODE_BUTTON_X);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Y);
        buttons.set(KeyEvent.KEYCODE_BUTTON_L1);
        buttons.set(KeyEvent.KEYCODE_BUTTON_R1);
        buttons.set(KeyEvent.KEYCODE_BUTTON_THUMBL);
        buttons.set(KeyEvent.KEYCODE_BUTTON_THUMBR);
        buttons.set(KeyEvent.KEYCODE_BUTTON_START);
        buttons.set(KeyEvent.KEYCODE_BUTTON_SELECT);
        buttons.set(KeyEvent.KEYCODE_BUTTON_MODE);

        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        assertMappedCommonXYABButtons();
        assertMappedTriggerButtonsToTopShoulder();
        assertMappedCommonThumbstickButtons();
        assertMappedCommonStartSelectMetaButtons();
        assertMappedTriggerAxesToBottomShoulder();
        assertMappedHatAxisToDpadButtons();
        assertMappedXYAxes();
        assertMappedZAndRZAxesToRightStick();

        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testUnknownMogaProGamepadMappings() {
        int[] axes =
                new int[] {
                    MotionEvent.AXIS_X,
                    MotionEvent.AXIS_Y,
                    MotionEvent.AXIS_Z,
                    MotionEvent.AXIS_RZ,
                    MotionEvent.AXIS_BRAKE,
                    MotionEvent.AXIS_GAS,
                    MotionEvent.AXIS_HAT_X,
                    MotionEvent.AXIS_HAT_Y
                };
        BitSet buttons = new BitSet();
        buttons.set(KeyEvent.KEYCODE_BUTTON_A);
        buttons.set(KeyEvent.KEYCODE_BUTTON_B);
        buttons.set(KeyEvent.KEYCODE_BUTTON_X);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Y);
        buttons.set(KeyEvent.KEYCODE_BUTTON_L1);
        buttons.set(KeyEvent.KEYCODE_BUTTON_R1);
        buttons.set(KeyEvent.KEYCODE_BUTTON_THUMBL);
        buttons.set(KeyEvent.KEYCODE_BUTTON_THUMBR);
        buttons.set(KeyEvent.KEYCODE_BUTTON_START);
        buttons.set(KeyEvent.KEYCODE_BUTTON_SELECT);
        buttons.set(KeyEvent.KEYCODE_BUTTON_MODE);

        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        assertMappedCommonXYABButtons();
        assertMappedTriggerButtonsToTopShoulder();
        assertMappedCommonThumbstickButtons();
        assertMappedCommonStartSelectMetaButtons();
        assertMappedPedalAxesToBottomShoulder();
        assertMappedHatAxisToDpadButtons();
        assertMappedXYAxes();
        assertMappedZAndRZAxesToRightStick();

        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testUnknownXiaomiGamepadMappings() {
        int[] axes =
                new int[] {
                    MotionEvent.AXIS_X,
                    MotionEvent.AXIS_Y,
                    MotionEvent.AXIS_RX,
                    MotionEvent.AXIS_RY,
                    MotionEvent.AXIS_BRAKE,
                    MotionEvent.AXIS_THROTTLE,
                    MotionEvent.AXIS_HAT_X,
                    MotionEvent.AXIS_HAT_Y
                };
        BitSet buttons = new BitSet();
        buttons.set(KeyEvent.KEYCODE_BUTTON_A);
        buttons.set(KeyEvent.KEYCODE_BUTTON_B);
        buttons.set(KeyEvent.KEYCODE_BUTTON_X);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Y);
        buttons.set(KeyEvent.KEYCODE_BUTTON_L1);
        buttons.set(KeyEvent.KEYCODE_BUTTON_R1);
        buttons.set(KeyEvent.KEYCODE_BUTTON_THUMBL);
        buttons.set(KeyEvent.KEYCODE_BUTTON_THUMBR);
        buttons.set(KeyEvent.KEYCODE_BUTTON_START);
        buttons.set(KeyEvent.KEYCODE_BUTTON_SELECT);
        buttons.set(KeyEvent.KEYCODE_BUTTON_MODE);

        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        assertMappedCommonXYABButtons();
        assertMappedTriggerButtonsToTopShoulder();
        assertMappedCommonThumbstickButtons();
        assertMappedCommonStartSelectMetaButtons();
        assertMappedAltPedalAxesToBottomShoulder();
        assertMappedHatAxisToDpadButtons();
        assertMappedXYAxes();
        assertMappedRXAndRYAxesToRightStick();

        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testUnknownGpdXdGamepadMappings() {
        int[] axes =
                new int[] {
                    MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ
                };
        BitSet buttons = new BitSet();
        buttons.set(KeyEvent.KEYCODE_BUTTON_A);
        buttons.set(KeyEvent.KEYCODE_BUTTON_B);
        buttons.set(KeyEvent.KEYCODE_BUTTON_X);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Y);
        buttons.set(KeyEvent.KEYCODE_BUTTON_L1);
        buttons.set(KeyEvent.KEYCODE_BUTTON_R1);
        buttons.set(KeyEvent.KEYCODE_BUTTON_L2);
        buttons.set(KeyEvent.KEYCODE_BUTTON_R2);
        buttons.set(KeyEvent.KEYCODE_BUTTON_THUMBL);
        buttons.set(KeyEvent.KEYCODE_BUTTON_THUMBR);
        buttons.set(KeyEvent.KEYCODE_BUTTON_START);
        buttons.set(KeyEvent.KEYCODE_BUTTON_SELECT);
        buttons.set(KeyEvent.KEYCODE_BUTTON_MODE);

        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        assertMappedCommonXYABButtons();
        assertMappedTriggerButtonsToTopShoulder();
        assertMappedCommonThumbstickButtons();
        assertMappedCommonStartSelectMetaButtons();
        assertMappedLowerTriggerButtonsToBottomShoulder();
        assertMappedCommonDpadButtons();
        assertMappedXYAxes();
        assertMappedZAndRZAxesToRightStick();

        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testUnknownGamepadMappingsNoMeta() {
        int[] axes =
                new int[] {
                    MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ
                };
        BitSet buttons = new BitSet();
        buttons.set(KeyEvent.KEYCODE_BUTTON_A);
        buttons.set(KeyEvent.KEYCODE_BUTTON_B);
        buttons.set(KeyEvent.KEYCODE_BUTTON_X);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Y);
        buttons.set(KeyEvent.KEYCODE_BUTTON_L1);
        buttons.set(KeyEvent.KEYCODE_BUTTON_R1);
        buttons.set(KeyEvent.KEYCODE_BUTTON_THUMBL);
        buttons.set(KeyEvent.KEYCODE_BUTTON_THUMBR);
        buttons.set(KeyEvent.KEYCODE_BUTTON_START);
        buttons.set(KeyEvent.KEYCODE_BUTTON_SELECT);

        mRawButtons[KeyEvent.KEYCODE_BUTTON_MODE] = 0.0f;
        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        expectNoMetaButton(mappings);

        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testPS4GamepadMappings() {
        int[] axes;
        if (android.os.Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            axes =
                    new int[] {
                        MotionEvent.AXIS_X,
                        MotionEvent.AXIS_Y,
                        MotionEvent.AXIS_Z,
                        MotionEvent.AXIS_RZ,
                        MotionEvent.AXIS_LTRIGGER,
                        MotionEvent.AXIS_RTRIGGER,
                        MotionEvent.AXIS_HAT_X,
                        MotionEvent.AXIS_HAT_Y
                    };
        } else {
            axes =
                    new int[] {
                        MotionEvent.AXIS_X,
                        MotionEvent.AXIS_Y,
                        MotionEvent.AXIS_Z,
                        MotionEvent.AXIS_RX,
                        MotionEvent.AXIS_RY,
                        MotionEvent.AXIS_RZ,
                        MotionEvent.AXIS_HAT_X,
                        MotionEvent.AXIS_HAT_Y
                    };
        }
        GamepadMappings mappings =
                GamepadMappings.getMappings(
                        GamepadMappings.SONY_VENDOR_ID,
                        GamepadMappings.PS_DUALSHOCK_4_PRODUCT_ID,
                        axes);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        if (android.os.Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            // Changes in Android 9 caused the DualShock 4 mapping to change.
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.PRIMARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_A],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.SECONDARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_B],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.TERTIARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_X],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.QUATERNARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_Y],
                    ERROR_TOLERANCE);

            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.LEFT_SHOULDER],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_L1],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.RIGHT_SHOULDER],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_R1],
                    ERROR_TOLERANCE);

            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER],
                    mRawAxes[MotionEvent.AXIS_LTRIGGER],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER],
                    mRawAxes[MotionEvent.AXIS_RTRIGGER],
                    ERROR_TOLERANCE);

            assertMappedCommonThumbstickButtons();
        } else {
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.PRIMARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_B],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.SECONDARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_C],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.TERTIARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_A],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.QUATERNARY],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_X],
                    ERROR_TOLERANCE);

            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.LEFT_SHOULDER],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_Z],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.RIGHT_SHOULDER],
                    mRawButtons[KeyEvent.KEYCODE_BUTTON_Y],
                    ERROR_TOLERANCE);

            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER],
                    mRawAxes[MotionEvent.AXIS_RX],
                    ERROR_TOLERANCE);
            Assert.assertEquals(
                    mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER],
                    mRawAxes[MotionEvent.AXIS_RY],
                    ERROR_TOLERANCE);

            expectNoThumbstickButtons();
        }

        assertMappedCommonStartSelectMetaButtons();
        assertMappedXYAxes();
        assertMappedHatAxisToDpadButtons();
        assertMappedZAndRZAxesToRightStick();

        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testXboxOneSBluetooth2016FirmwareMappings() {
        int[] axes =
                new int[] {
                    MotionEvent.AXIS_X,
                    MotionEvent.AXIS_Y,
                    MotionEvent.AXIS_Z,
                    MotionEvent.AXIS_RZ,
                    MotionEvent.AXIS_LTRIGGER,
                    MotionEvent.AXIS_RTRIGGER,
                    MotionEvent.AXIS_HAT_X,
                    MotionEvent.AXIS_HAT_Y
                };
        GamepadMappings mappings =
                GamepadMappings.getMappings(
                        GamepadMappings.MICROSOFT_VENDOR_ID,
                        GamepadMappings.XBOX_ONE_S_2016_FIRMWARE_PRODUCT_ID,
                        axes);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.PRIMARY],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_A],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.SECONDARY],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_B],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.TERTIARY],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_C],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.QUATERNARY],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_X],
                ERROR_TOLERANCE);

        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.LEFT_SHOULDER],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_Y],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.RIGHT_SHOULDER],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_Z],
                ERROR_TOLERANCE);

        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.LEFT_THUMBSTICK],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_L2],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.RIGHT_THUMBSTICK],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_R2],
                ERROR_TOLERANCE);

        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.BACK_SELECT],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_L1],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.START],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_R1],
                ERROR_TOLERANCE);

        // The triggers range from -1 to 1 with -1 as the idle value.
        float leftTriggerValue = (mRawAxes[MotionEvent.AXIS_Z] + 1.0f) / 2.0f;
        float rightTriggerValue = (mRawAxes[MotionEvent.AXIS_RZ] + 1.0f) / 2.0f;
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER],
                leftTriggerValue,
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER],
                rightTriggerValue,
                ERROR_TOLERANCE);

        assertMappedHatAxisToDpadButtons();
        assertMappedXYAxes();
        assertMappedRXAndRYAxesToRightStick();
        expectNoMetaButton(mappings);

        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testXboxOneSBluetoothUsesDefaultMappings() {
        // Test that Xbox One S gamepads with updated firmware connected over Bluetooth use the
        // default mapping.
        int[] axes =
                new int[] {
                    MotionEvent.AXIS_X,
                    MotionEvent.AXIS_Y,
                    MotionEvent.AXIS_Z,
                    MotionEvent.AXIS_RZ,
                    MotionEvent.AXIS_LTRIGGER,
                    MotionEvent.AXIS_RTRIGGER,
                    MotionEvent.AXIS_HAT_X,
                    MotionEvent.AXIS_HAT_Y
                };
        GamepadMappings deviceIdMappings =
                GamepadMappings.getMappings(
                        GamepadMappings.MICROSOFT_VENDOR_ID, XBOX_ONE_S_PRODUCT_ID, axes);
        Assert.assertNull(deviceIdMappings);

        GamepadMappings deviceNameMappings = GamepadMappings.getMappings(XBOX_WIRELESS_DEVICE_NAME);
        Assert.assertNull(deviceNameMappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testIDroidConGamepadMappingsDigital() {
        int[] axes = {
            MotionEvent.AXIS_X,
            MotionEvent.AXIS_Y,
            MotionEvent.AXIS_Z,
            MotionEvent.AXIS_RZ,
            MotionEvent.AXIS_HAT_X,
            MotionEvent.AXIS_HAT_Y,
        };
        GamepadMappings mappings =
                GamepadMappings.getMappings(
                        GamepadMappings.BROADCOM_VENDOR_ID,
                        GamepadMappings.SNAKEBYTE_IDROIDCON_PRODUCT_ID,
                        axes);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        expectNoMetaButton(mappings);
        assertMappedCommonXYABButtons();
        assertMappedTriggerButtonsToTopShoulder();
        assertMappedCommonThumbstickButtons();
        assertMappedLowerTriggerButtonsToBottomShoulder();
        assertMappedHatAxisToDpadButtons();
        assertMappedXYAxes();
        assertMappedZAndRZAxesToRightStick();
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.START],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_START],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.BACK_SELECT],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_SELECT],
                ERROR_TOLERANCE);

        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testIDroidConGamepadMappingsAnalog() {
        int[] axes = {
            MotionEvent.AXIS_X,
            MotionEvent.AXIS_Y,
            MotionEvent.AXIS_Z,
            MotionEvent.AXIS_RX,
            MotionEvent.AXIS_RY,
            MotionEvent.AXIS_HAT_X,
            MotionEvent.AXIS_HAT_Y,
        };
        GamepadMappings mappings =
                GamepadMappings.getMappings(
                        GamepadMappings.BROADCOM_VENDOR_ID,
                        GamepadMappings.SNAKEBYTE_IDROIDCON_PRODUCT_ID,
                        axes);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        expectNoMetaButton(mappings);
        assertMappedCommonXYABButtons();
        assertMappedTriggerButtonsToTopShoulder();
        assertMappedCommonThumbstickButtons();
        assertMappedHatAxisToDpadButtons();
        assertMappedXYAxes();
        assertMappedRXAndRYAxesToRightStick();
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.START],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_START],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.BACK_SELECT],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_SELECT],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER], 0.0, ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER],
                -mRawAxes[MotionEvent.AXIS_Z],
                ERROR_TOLERANCE);

        assertMapping(mappings);
    }

    @Test
    @Feature({"Gamepad"})
    public void testUnknownRcRadioGamepadMappings() {
        // An EdgeTX radio (e.g. RadioMaster Pocket) in USB joystick mode reports the HID
        // usages X, Y, Z, Rx, Ry, Rz, Slider and Dial for channels 1-8, which Android maps
        // to these eight axes (crbug.com/535697682). AXIS_Z and AXIS_RZ collide with
        // AXIS_RX and AXIS_RY on the right stick and must be exposed as extra axes instead
        // of aliasing. The ExpressLRS BLE joystick exposes the same six colliding stick
        // axes, so it is covered by this case as well.
        int[] axes = {
            MotionEvent.AXIS_X,
            MotionEvent.AXIS_Y,
            MotionEvent.AXIS_Z,
            MotionEvent.AXIS_RX,
            MotionEvent.AXIS_RY,
            MotionEvent.AXIS_RZ,
            MotionEvent.AXIS_THROTTLE,
            MotionEvent.AXIS_RUDDER,
        };
        BitSet buttons = new BitSet();

        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        Assert.assertEquals(8, mappings.getAxesLength());

        float[] mappedAxes = new float[mappings.getAxesLength()];
        Arrays.fill(mappedAxes, Float.NaN);
        mappings.mapToStandardGamepad(mappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        Assert.assertFalse(mappings.isStandard());
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_X],
                mappedAxes[CanonicalAxisIndex.LEFT_STICK_X],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_Y],
                mappedAxes[CanonicalAxisIndex.LEFT_STICK_Y],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_RX],
                mappedAxes[CanonicalAxisIndex.RIGHT_STICK_X],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_RY],
                mappedAxes[CanonicalAxisIndex.RIGHT_STICK_Y],
                ERROR_TOLERANCE);
        // The colliding right stick axes come first, then the lone trigger axis, then axes
        // with no standard mapping.
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_Z],
                mappedAxes[CanonicalAxisIndex.COUNT],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_RZ],
                mappedAxes[CanonicalAxisIndex.COUNT + 1],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_THROTTLE],
                mappedAxes[CanonicalAxisIndex.COUNT + 2],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_RUDDER],
                mappedAxes[CanonicalAxisIndex.COUNT + 3],
                ERROR_TOLERANCE);
    }

    @Test
    @Feature({"Gamepad"})
    @DisableFeatures(DeviceFeatureList.ANDROID_UNKNOWN_GAMEPAD_EXTRA_AXES)
    public void testUnknownRcRadioGamepadMappingsLegacy() {
        // With AndroidUnknownGamepadExtraAxes disabled, only the canonical axes are
        // exposed, the last input axis matching a canonical axis wins, and unmatched
        // input axes are dropped.
        int[] axes = {
            MotionEvent.AXIS_X,
            MotionEvent.AXIS_Y,
            MotionEvent.AXIS_Z,
            MotionEvent.AXIS_RX,
            MotionEvent.AXIS_RY,
            MotionEvent.AXIS_RZ,
            MotionEvent.AXIS_THROTTLE,
            MotionEvent.AXIS_RUDDER,
        };
        BitSet buttons = new BitSet();

        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        Assert.assertEquals(CanonicalAxisIndex.COUNT, mappings.getAxesLength());

        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        Assert.assertFalse(mappings.isStandard());
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_X],
                mMappedAxes[CanonicalAxisIndex.LEFT_STICK_X],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_Y],
                mMappedAxes[CanonicalAxisIndex.LEFT_STICK_Y],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_RX],
                mMappedAxes[CanonicalAxisIndex.RIGHT_STICK_X],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mRawAxes[MotionEvent.AXIS_RZ],
                mMappedAxes[CanonicalAxisIndex.RIGHT_STICK_Y],
                ERROR_TOLERANCE);
    }

    @Test
    @Feature({"Gamepad"})
    public void testUnknownGamepadMappingsWithExtraButtonsC() {
        // Harmonix Rock Band drum controller (VID:PID 1bad:0005) reports BUTTON_C for the red pad
        // and BUTTON_R1 for the shared flag. Without the extra-buttons path, BUTTON_C would
        // never reach the Gamepad API because no canonical mapping reads it.
        int[] axes = new int[] {MotionEvent.AXIS_X, MotionEvent.AXIS_Y};
        BitSet buttons = new BitSet();
        buttons.set(KeyEvent.KEYCODE_BUTTON_A);
        buttons.set(KeyEvent.KEYCODE_BUTTON_B);
        buttons.set(KeyEvent.KEYCODE_BUTTON_C);
        buttons.set(KeyEvent.KEYCODE_BUTTON_X);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Y);
        buttons.set(KeyEvent.KEYCODE_BUTTON_R1);
        buttons.set(KeyEvent.KEYCODE_BUTTON_MODE);

        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        Assert.assertEquals(CanonicalButtonIndex.COUNT + 1, mappings.getButtonsLength());

        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);
        Assert.assertEquals(
                mRawButtons[KeyEvent.KEYCODE_BUTTON_C],
                mMappedButtons[CanonicalButtonIndex.COUNT],
                ERROR_TOLERANCE);
    }

    @Test
    @Feature({"Gamepad"})
    public void testUnknownGamepadMappingsWithExtraButtonsCAndZ() {
        int[] axes = new int[] {MotionEvent.AXIS_X, MotionEvent.AXIS_Y};
        BitSet buttons = new BitSet();
        buttons.set(KeyEvent.KEYCODE_BUTTON_A);
        buttons.set(KeyEvent.KEYCODE_BUTTON_B);
        buttons.set(KeyEvent.KEYCODE_BUTTON_C);
        buttons.set(KeyEvent.KEYCODE_BUTTON_X);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Y);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Z);
        buttons.set(KeyEvent.KEYCODE_BUTTON_MODE);

        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        Assert.assertEquals(CanonicalButtonIndex.COUNT + 2, mappings.getButtonsLength());

        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);
        Assert.assertEquals(
                mRawButtons[KeyEvent.KEYCODE_BUTTON_C],
                mMappedButtons[CanonicalButtonIndex.COUNT],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mRawButtons[KeyEvent.KEYCODE_BUTTON_Z],
                mMappedButtons[CanonicalButtonIndex.COUNT + 1],
                ERROR_TOLERANCE);
    }

    @Test
    @Feature({"Gamepad"})
    public void testUnknownGamepadMappingsWithExtraButtonsNoMeta() {
        // Without a META button but with extra buttons, the exposed length still reserves
        // the META slot so extras occupy contiguous indices starting at
        // CanonicalButtonIndex.COUNT.
        int[] axes = new int[] {MotionEvent.AXIS_X, MotionEvent.AXIS_Y};
        BitSet buttons = new BitSet();
        buttons.set(KeyEvent.KEYCODE_BUTTON_A);
        buttons.set(KeyEvent.KEYCODE_BUTTON_B);
        buttons.set(KeyEvent.KEYCODE_BUTTON_C);
        buttons.set(KeyEvent.KEYCODE_BUTTON_X);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Y);

        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        Assert.assertEquals(CanonicalButtonIndex.COUNT + 1, mappings.getButtonsLength());

        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);
        Assert.assertEquals(
                mRawButtons[KeyEvent.KEYCODE_BUTTON_C],
                mMappedButtons[CanonicalButtonIndex.COUNT],
                ERROR_TOLERANCE);
    }

    @Test
    @Feature({"Gamepad"})
    public void testUnknownGamepadMappingsWithExtraButtonsZOnly() {
        // A device that reports BUTTON_Z but no BUTTON_C still exposes its extra button
        // at CanonicalButtonIndex.COUNT (extras are compacted).
        int[] axes = new int[] {MotionEvent.AXIS_X, MotionEvent.AXIS_Y};
        BitSet buttons = new BitSet();
        buttons.set(KeyEvent.KEYCODE_BUTTON_A);
        buttons.set(KeyEvent.KEYCODE_BUTTON_B);
        buttons.set(KeyEvent.KEYCODE_BUTTON_X);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Y);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Z);
        buttons.set(KeyEvent.KEYCODE_BUTTON_MODE);

        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        Assert.assertEquals(CanonicalButtonIndex.COUNT + 1, mappings.getButtonsLength());

        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);
        Assert.assertEquals(
                mRawButtons[KeyEvent.KEYCODE_BUTTON_Z],
                mMappedButtons[CanonicalButtonIndex.COUNT],
                ERROR_TOLERANCE);
    }

    @Test
    @Feature({"Gamepad"})
    @DisableFeatures(DeviceFeatureList.ANDROID_UNKNOWN_GAMEPAD_EXTRA_BUTTONS)
    public void testUnknownGamepadMappingsWithExtraButtonsLegacy() {
        // With AndroidUnknownGamepadExtraButtons disabled, BUTTON_C and BUTTON_Z are
        // collected but never surfaced to the Gamepad API. Pass a COUNT-sized output array
        // matching GamepadDevice's dynamic sizing to verify no out-of-bounds writes.
        int[] axes = new int[] {MotionEvent.AXIS_X, MotionEvent.AXIS_Y};
        BitSet buttons = new BitSet();
        buttons.set(KeyEvent.KEYCODE_BUTTON_A);
        buttons.set(KeyEvent.KEYCODE_BUTTON_B);
        buttons.set(KeyEvent.KEYCODE_BUTTON_C);
        buttons.set(KeyEvent.KEYCODE_BUTTON_Z);
        buttons.set(KeyEvent.KEYCODE_BUTTON_MODE);

        GamepadMappings mappings = GamepadMappings.getUnknownGamepadMappings(axes, buttons);
        Assert.assertEquals(CanonicalButtonIndex.COUNT, mappings.getButtonsLength());

        float[] tightMappedButtons = new float[CanonicalButtonIndex.COUNT];
        mappings.mapToStandardGamepad(mMappedAxes, tightMappedButtons, mRawAxes, mRawButtons);
    }

    @Test
    @Feature({"Gamepad"})
    public void testStadiaControllerMappings() {
        int[] axes = {
            MotionEvent.AXIS_X,
            MotionEvent.AXIS_Y,
            MotionEvent.AXIS_Z,
            MotionEvent.AXIS_RZ,
            MotionEvent.AXIS_HAT_X,
            MotionEvent.AXIS_HAT_Y,
            MotionEvent.AXIS_GAS,
            MotionEvent.AXIS_BRAKE,
        };
        GamepadMappings mappings =
                GamepadMappings.getMappings(
                        GamepadMappings.GOOGLE_VENDOR_ID,
                        GamepadMappings.STADIA_CONTROLLER_PRODUCT_ID,
                        axes);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);

        assertMappedCommonXYABButtons();
        assertMappedTriggerButtonsToTopShoulder();
        assertMappedPedalAxesToBottomShoulder();
        assertMappedCommonStartSelectMetaButtons();
        assertMappedCommonThumbstickButtons();
        assertMappedHatAxisToDpadButtons();
        assertMappedXYAxes();
        assertMappedZAndRZAxesToRightStick();

        // The Assistant and Capture buttons should be mapped after the last
        // Standard Gamepad button index.
        Assert.assertEquals(CanonicalButtonIndex.COUNT + 2, mappings.getButtonsLength());
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.COUNT],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_1],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.COUNT + 1],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_2],
                ERROR_TOLERANCE);

        assertMapping(mappings);
    }

    /** Asserts that the current gamepad mapping being tested matches the shield mappings. */
    public void assertShieldGamepadMappings(GamepadMappings mappings) {
        assertMappedCommonXYABButtons();
        assertMappedTriggerButtonsToTopShoulder();
        assertMappedCommonThumbstickButtons();
        assertMappedCommonStartSelectMetaButtons();
        assertMappedTriggerAxesToBottomShoulder();
        assertMappedHatAxisToDpadButtons();
        assertMappedXYAxes();
        assertMappedZAndRZAxesToRightStick();

        assertMapping(mappings);
    }

    public void expectNoShoulderButtons() {
        mUnmappedButtons.set(CanonicalButtonIndex.LEFT_SHOULDER);
        mUnmappedButtons.set(CanonicalButtonIndex.RIGHT_SHOULDER);
    }

    public void expectNoMetaButton(GamepadMappings mappings) {
        mUnmappedButtons.set(CanonicalButtonIndex.META);
        assertThat(mappings.getButtonsLength(), lessThan(CanonicalButtonIndex.COUNT));
    }

    public void expectNoThumbstickButtons() {
        mUnmappedButtons.set(CanonicalButtonIndex.LEFT_THUMBSTICK);
        mUnmappedButtons.set(CanonicalButtonIndex.RIGHT_THUMBSTICK);
    }

    public void assertMapping(GamepadMappings mappings) {
        for (int i = 0; i < mMappedAxes.length; i++) {
            if (mUnmappedAxes.get(i)) {
                Assert.assertTrue(
                        "An unexpected axis was mapped at index " + i, Float.isNaN(mMappedAxes[i]));
            } else {
                Assert.assertFalse(
                        "An axis was not mapped at index " + i, Float.isNaN(mMappedAxes[i]));
            }
        }
        assertThat(mMappedButtons.length, greaterThanOrEqualTo(mappings.getButtonsLength()));
        for (int i = 0; i < mappings.getButtonsLength(); i++) {
            if (mUnmappedButtons.get(i)) {
                Assert.assertTrue(
                        "An unexpected button was mapped at index " + i,
                        Float.isNaN(mMappedButtons[i]));
            } else {
                Assert.assertFalse(
                        "A button was not mapped at index " + i, Float.isNaN(mMappedButtons[i]));
            }
        }
    }

    private void assertMappedUpperTriggerButtonsToBottomShoulder() {
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_L1],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_R1],
                ERROR_TOLERANCE);
    }

    private void assertMappedLowerTriggerButtonsToBottomShoulder() {
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_L2],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_R2],
                ERROR_TOLERANCE);
    }

    private void assertMappedCommonDpadButtons() {
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.DPAD_DOWN],
                mRawButtons[KeyEvent.KEYCODE_DPAD_DOWN],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.DPAD_UP],
                mRawButtons[KeyEvent.KEYCODE_DPAD_UP],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.DPAD_LEFT],
                mRawButtons[KeyEvent.KEYCODE_DPAD_LEFT],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.DPAD_RIGHT],
                mRawButtons[KeyEvent.KEYCODE_DPAD_RIGHT],
                ERROR_TOLERANCE);
    }

    private void assertMappedTriggerButtonsToTopShoulder() {
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.LEFT_SHOULDER],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_L1],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.RIGHT_SHOULDER],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_R1],
                ERROR_TOLERANCE);
    }

    private void assertMappedCommonXYABButtons() {
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.PRIMARY],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_A],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.SECONDARY],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_B],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.TERTIARY],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_X],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.QUATERNARY],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_Y],
                ERROR_TOLERANCE);
    }

    private void assertMappedCommonThumbstickButtons() {
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.LEFT_THUMBSTICK],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_THUMBL],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.RIGHT_THUMBSTICK],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_THUMBR],
                ERROR_TOLERANCE);
    }

    private void assertMappedCommonStartSelectMetaButtons() {
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.START],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_START],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.BACK_SELECT],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_SELECT],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.META],
                mRawButtons[KeyEvent.KEYCODE_BUTTON_MODE],
                ERROR_TOLERANCE);
    }

    private void assertMappedPedalAxesToBottomShoulder() {
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER],
                mRawAxes[MotionEvent.AXIS_BRAKE],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER],
                mRawAxes[MotionEvent.AXIS_GAS],
                ERROR_TOLERANCE);
    }

    private void assertMappedAltPedalAxesToBottomShoulder() {
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER],
                mRawAxes[MotionEvent.AXIS_BRAKE],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER],
                mRawAxes[MotionEvent.AXIS_THROTTLE],
                ERROR_TOLERANCE);
    }

    private void assertMappedTriggerAxesToBottomShoulder() {
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER],
                mRawAxes[MotionEvent.AXIS_LTRIGGER],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER],
                mRawAxes[MotionEvent.AXIS_RTRIGGER],
                ERROR_TOLERANCE);
    }

    private void assertMappedHatAxisToDpadButtons() {
        float hatX = mRawAxes[MotionEvent.AXIS_HAT_X];
        float hatY = mRawAxes[MotionEvent.AXIS_HAT_Y];
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.DPAD_LEFT],
                GamepadMappings.negativeAxisValueAsButton(hatX),
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.DPAD_RIGHT],
                GamepadMappings.positiveAxisValueAsButton(hatX),
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.DPAD_UP],
                GamepadMappings.negativeAxisValueAsButton(hatY),
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedButtons[CanonicalButtonIndex.DPAD_DOWN],
                GamepadMappings.positiveAxisValueAsButton(hatY),
                ERROR_TOLERANCE);
    }

    private void assertMappedXYAxes() {
        Assert.assertEquals(
                mMappedAxes[CanonicalAxisIndex.LEFT_STICK_X],
                mRawAxes[MotionEvent.AXIS_X],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedAxes[CanonicalAxisIndex.LEFT_STICK_Y],
                mRawAxes[MotionEvent.AXIS_Y],
                ERROR_TOLERANCE);
    }

    @Test
    @Feature({"Gamepad"})
    public void testXboxOneS2016FirmwareResetStateClearsTriggerLatches() {
        GamepadMappings mappings =
                GamepadMappings.getMappings(
                        GamepadMappings.MICROSOFT_VENDOR_ID,
                        GamepadMappings.XBOX_ONE_S_2016_FIRMWARE_PRODUCT_ID,
                        new int[0]);
        Assert.assertNotNull(mappings);

        mRawAxes[MotionEvent.AXIS_Z] = 1.0f;
        mRawAxes[MotionEvent.AXIS_RZ] = 1.0f;
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);
        Assert.assertEquals(
                1.0f, mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER], ERROR_TOLERANCE);
        Assert.assertEquals(
                1.0f, mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER], ERROR_TOLERANCE);

        Arrays.fill(mRawAxes, 0);
        mappings.resetState(mRawAxes, mRawButtons);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);
        Assert.assertEquals(
                0.0f, mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER], ERROR_TOLERANCE);
        Assert.assertEquals(
                0.0f, mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER], ERROR_TOLERANCE);
        Assert.assertEquals(0.0f, mMappedAxes[CanonicalAxisIndex.LEFT_STICK_X], ERROR_TOLERANCE);
        Assert.assertEquals(0.0f, mMappedAxes[CanonicalAxisIndex.LEFT_STICK_Y], ERROR_TOLERANCE);
        Assert.assertEquals(0.0f, mMappedAxes[CanonicalAxisIndex.RIGHT_STICK_X], ERROR_TOLERANCE);
        Assert.assertEquals(0.0f, mMappedAxes[CanonicalAxisIndex.RIGHT_STICK_Y], ERROR_TOLERANCE);
    }

    @Test
    @Feature({"Gamepad"})
    public void testPs4Ps5ResetStateIdlesTriggersAtZero() {
        GamepadMappings.Ps4Ps5GamepadMappings mappings =
                new GamepadMappings.Ps4Ps5GamepadMappings();

        mRawAxes[MotionEvent.AXIS_RX] = 1.0f;
        mRawAxes[MotionEvent.AXIS_RY] = 1.0f;
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);
        Assert.assertEquals(
                1.0f, mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER], ERROR_TOLERANCE);
        Assert.assertEquals(
                1.0f, mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER], ERROR_TOLERANCE);

        Arrays.fill(mRawAxes, 0);
        mappings.resetState(mRawAxes, mRawButtons);
        mappings.mapToStandardGamepad(mMappedAxes, mMappedButtons, mRawAxes, mRawButtons);
        Assert.assertEquals(
                0.0f, mMappedButtons[CanonicalButtonIndex.LEFT_TRIGGER], ERROR_TOLERANCE);
        Assert.assertEquals(
                0.0f, mMappedButtons[CanonicalButtonIndex.RIGHT_TRIGGER], ERROR_TOLERANCE);
        Assert.assertEquals(0.0f, mMappedAxes[CanonicalAxisIndex.LEFT_STICK_X], ERROR_TOLERANCE);
        Assert.assertEquals(0.0f, mMappedAxes[CanonicalAxisIndex.LEFT_STICK_Y], ERROR_TOLERANCE);
        Assert.assertEquals(0.0f, mMappedAxes[CanonicalAxisIndex.RIGHT_STICK_X], ERROR_TOLERANCE);
        Assert.assertEquals(0.0f, mMappedAxes[CanonicalAxisIndex.RIGHT_STICK_Y], ERROR_TOLERANCE);
    }

    private void assertMappedRXAndRYAxesToRightStick() {
        Assert.assertEquals(
                mMappedAxes[CanonicalAxisIndex.RIGHT_STICK_X],
                mRawAxes[MotionEvent.AXIS_RX],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedAxes[CanonicalAxisIndex.RIGHT_STICK_Y],
                mRawAxes[MotionEvent.AXIS_RY],
                ERROR_TOLERANCE);
    }

    private void assertMappedZAndRZAxesToRightStick() {
        Assert.assertEquals(
                mMappedAxes[CanonicalAxisIndex.RIGHT_STICK_X],
                mRawAxes[MotionEvent.AXIS_Z],
                ERROR_TOLERANCE);
        Assert.assertEquals(
                mMappedAxes[CanonicalAxisIndex.RIGHT_STICK_Y],
                mRawAxes[MotionEvent.AXIS_RZ],
                ERROR_TOLERANCE);
    }
}
