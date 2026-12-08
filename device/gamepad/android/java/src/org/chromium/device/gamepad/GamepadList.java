// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.device.gamepad;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.content.Context;
import android.hardware.input.InputManager;
import android.hardware.input.InputManager.InputDeviceListener;
import android.view.InputDevice;
import android.view.InputEvent;
import android.view.KeyEvent;
import android.view.MotionEvent;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;

/**
 * Class to manage connected gamepad devices list.
 *
 * <p>It is a Java counterpart of GamepadPlatformDataFetcherAndroid and feeds Gamepad API with input
 * data.
 */
@JNINamespace("device")
@NullMarked
public class GamepadList {
    // Keep in sync with device::Gamepads::kItemsLengthCap.
    private static final int MAX_GAMEPADS = 8;

    private final Object mLock = new Object();

    private final @Nullable GamepadDevice[] mGamepadDevices = new GamepadDevice[MAX_GAMEPADS];
    private @Nullable InputManager mInputManager;
    private int mAttachedToWindowCounter;
    private boolean mIsGamepadAPIActive;
    private final InputDeviceListener mInputDeviceListener;

    private GamepadList() {
        mInputDeviceListener =
                new InputDeviceListener() {
                    // Override InputDeviceListener methods
                    @Override
                    public void onInputDeviceChanged(int deviceId) {
                        onInputDeviceChangedImpl(deviceId);
                    }

                    @Override
                    public void onInputDeviceRemoved(int deviceId) {
                        onInputDeviceRemovedImpl(deviceId);
                    }

                    @Override
                    public void onInputDeviceAdded(int deviceId) {
                        onInputDeviceAddedImpl(deviceId);
                    }
                };
    }

    @RequiresNonNull("mInputManager")
    private void initializeDevices() {
        // Get list of all the attached input devices.
        int[] deviceIds = mInputManager.getInputDeviceIds();
        for (int i = 0; i < deviceIds.length; i++) {
            InputDevice inputDevice = getGamepadInputDevice(deviceIds[i]);
            // Check for gamepad device
            if (inputDevice != null) {
                // Register a new gamepad device.
                registerGamepad(inputDevice);
            }
        }
    }

    /**
     * Notifies the GamepadList that a {@link ContentView} is attached to a window and it should
     * prepare itself for gamepad input. It must be called before {@link onGenericMotionEvent} and
     * {@link dispatchKeyEvent}.
     */
    public static void onAttachedToWindow() {
        assert ThreadUtils.runningOnUiThread();
        getInstance().attachedToWindow();
    }

    private void attachedToWindow() {
        if (mAttachedToWindowCounter++ == 0) {
            mInputManager =
                    (InputManager)
                            ContextUtils.getApplicationContext()
                                    .getSystemService(Context.INPUT_SERVICE);
            synchronized (mLock) {
                initializeDevices();
            }
            // Register an input device listener.
            mInputManager.registerInputDeviceListener(mInputDeviceListener, null);
        }
    }

    /** Notifies the GamepadList that a {@link ContentView} is detached from it's window. */
    @SuppressLint("MissingSuperCall")
    public static void onDetachedFromWindow() {
        assert ThreadUtils.runningOnUiThread();
        getInstance().detachedFromWindow();
    }

    private void detachedFromWindow() {
        if (--mAttachedToWindowCounter == 0) {
            synchronized (mLock) {
                for (int i = 0; i < MAX_GAMEPADS; ++i) {
                    mGamepadDevices[i] = null;
                }
            }
            assumeNonNull(mInputManager).unregisterInputDeviceListener(mInputDeviceListener);
            mInputManager = null;
        }
    }

    /**
     * Notifies the GamepadList that the view or window containing web contents has gained or lost
     * input focus; both window-level and view-level focus changes feed through here. On focus loss
     * InputDispatcher cancels held gamepad buttons and synthesizes an ACTION_CANCEL for live
     * joystick streams, but that cancel carries the last axis values rather than neutral ones;
     * {@link GamepadDevice#handleMotionEvent} zeroes the axes on ACTION_CANCEL at the source. This
     * path remains as a backstop for devices or streams that never produce a cancel, so cached axis
     * values don't stay stale until the next physical movement.
     */
    public static void onFocusChanged(boolean hasFocus) {
        getInstance().focusChanged(hasFocus);
    }

    private void focusChanged(boolean hasFocus) {
        if (hasFocus) return;
        synchronized (mLock) {
            for (int i = 0; i < MAX_GAMEPADS; i++) {
                GamepadDevice device = getDevice(i);
                if (device == null) continue;
                device.clearData();
            }
        }
    }

    // ------------------------------------------------------------

    private void onInputDeviceChangedImpl(int deviceId) {
        InputDevice inputDevice = getGamepadInputDevice(deviceId);
        if (inputDevice == null) return;
        synchronized (mLock) {
            unregisterGamepad(inputDevice.getId());
            registerGamepad(inputDevice);
        }
    }

    private void onInputDeviceRemovedImpl(int deviceId) {
        synchronized (mLock) {
            unregisterGamepad(deviceId);
        }
    }

    private void onInputDeviceAddedImpl(int deviceId) {
        InputDevice inputDevice = getGamepadInputDevice(deviceId);
        if (inputDevice == null) return;
        synchronized (mLock) {
            registerGamepad(inputDevice);
        }
    }

    // ------------------------------------------------------------

    private static GamepadList getInstance() {
        return LazyHolder.INSTANCE;
    }

    private @Nullable GamepadDevice getDeviceById(int deviceId) {
        for (int i = 0; i < MAX_GAMEPADS; i++) {
            GamepadDevice gamepad = mGamepadDevices[i];
            if (gamepad != null && gamepad.getId() == deviceId) {
                return gamepad;
            }
        }
        return null;
    }

    private @Nullable GamepadDevice getDevice(int index) {
        // Gamepads are assigned indices from zero up to MAX_GAMEPADS - 1.
        assert index >= 0 && index < MAX_GAMEPADS;
        return mGamepadDevices[index];
    }

    /**
     * Handles key events from the gamepad devices.
     * @return True if the event has been consumed.
     */
    public static boolean dispatchKeyEvent(KeyEvent event) {
        if (!isGamepadEvent(event)) return false;
        return getInstance().handleKeyEvent(event);
    }

    private boolean handleKeyEvent(KeyEvent event) {
        synchronized (mLock) {
            if (!mIsGamepadAPIActive) return false;
            GamepadDevice gamepad = getGamepadForEvent(event);
            if (gamepad == null) return false;
            return gamepad.handleKeyEvent(event);
        }
    }

    /**
     * Handles motion events from the gamepad devices.
     * @return True if the event has been consumed.
     */
    public static boolean onGenericMotionEvent(MotionEvent event) {
        if (!isGamepadEvent(event)) return false;
        return getInstance().handleMotionEvent(event);
    }

    private boolean handleMotionEvent(MotionEvent event) {
        synchronized (mLock) {
            if (!mIsGamepadAPIActive) return false;
            GamepadDevice gamepad = getGamepadForEvent(event);
            if (gamepad == null) return false;
            return gamepad.handleMotionEvent(event);
        }
    }

    private int getNextAvailableIndex() {
        // When multiple gamepads are connected to a user agent, indices must be assigned on a
        // first-come first-serve basis, starting at zero. If a gamepad is disconnected, previously
        // assigned indices must not be reassigned to gamepads that continue to be connected.
        // However, if a gamepad is disconnected, and subsequently the same or a different
        // gamepad is then connected, index entries must be reused.

        for (int i = 0; i < MAX_GAMEPADS; ++i) {
            if (getDevice(i) == null) {
                return i;
            }
        }
        // Reached maximum gamepads limit.
        return -1;
    }

    private boolean registerGamepad(InputDevice inputDevice) {
        int index = getNextAvailableIndex();
        if (index == -1) return false; // invalid index

        GamepadDevice gamepad = new GamepadDevice(index, inputDevice);
        mGamepadDevices[index] = gamepad;
        return true;
    }

    private void unregisterGamepad(int deviceId) {
        GamepadDevice gamepadDevice = getDeviceById(deviceId);
        if (gamepadDevice == null) return; // Not a registered device.
        int index = gamepadDevice.getIndex();
        mGamepadDevices[index] = null;
    }

    private static @Nullable InputDevice getGamepadInputDevice(int deviceId) {
        InputDevice inputDevice = InputDevice.getDevice(deviceId);
        if (inputDevice != null
                &&
                // The fingerprint sensor is a SOURCE_JOYSTICK but is not a gamepad.
                !"uinput-fpc".equals(inputDevice.getName())
                && ((inputDevice.getSources() & InputDevice.SOURCE_JOYSTICK)
                        == InputDevice.SOURCE_JOYSTICK)) {
            return inputDevice;
        }
        return null;
    }

    private @Nullable GamepadDevice getGamepadForEvent(InputEvent event) {
        return getDeviceById(event.getDeviceId());
    }

    /**
     * @return True if HTML5 gamepad API is active.
     */
    public static boolean isGamepadAPIActive() {
        return getInstance().mIsGamepadAPIActive;
    }

    /**
     * @return True if the motion event corresponds to a gamepad event.
     */
    public static boolean isGamepadEvent(MotionEvent event) {
        return ((event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK);
    }

    /**
     * @return True if event's keycode corresponds to a gamepad key.
     */
    public static boolean isGamepadEvent(KeyEvent event) {
        int keyCode = event.getKeyCode();
        switch (keyCode) {
                // Specific handling for dpad keys is required because
                // KeyEvent.isGamepadButton doesn't consider dpad keys.
            case KeyEvent.KEYCODE_DPAD_UP:
            case KeyEvent.KEYCODE_DPAD_DOWN:
            case KeyEvent.KEYCODE_DPAD_LEFT:
            case KeyEvent.KEYCODE_DPAD_RIGHT:
                // Xbox Series X maps the Share button as KEYCODE_MEDIA_RECORD.
            case KeyEvent.KEYCODE_MEDIA_RECORD:
                return true;
            default:
                break;
        }

        // If the scancode is in the BTN_TRIGGER_HAPPY range it is an extra gamepad button.
        int scanCode = event.getScanCode();
        if (keyCode == KeyEvent.KEYCODE_UNKNOWN
                && scanCode >= GamepadDevice.MIN_BTN_TRIGGER_HAPPY
                && scanCode <= GamepadDevice.MAX_BTN_TRIGGER_HAPPY) {
            return true;
        }

        return KeyEvent.isGamepadButton(keyCode);
    }

    @CalledByNative
    static void updateGamepadData(long webGamepadsPtr) {
        getInstance().grabGamepadData(webGamepadsPtr);
    }

    private void grabGamepadData(long webGamepadsPtr) {
        synchronized (mLock) {
            for (int i = 0; i < MAX_GAMEPADS; i++) {
                final GamepadDevice device = getDevice(i);
                if (device != null) {
                    device.updateButtonsAndAxesMapping();
                    GamepadListJni.get()
                            .setGamepadData(
                                    webGamepadsPtr,
                                    /* index= */ i,
                                    device.isStandardGamepad(),
                                    /* connected= */ true,
                                    device.getName(),
                                    device.getVendorId(),
                                    device.getProductId(),
                                    device.getTimestamp(),
                                    device.getAxes(),
                                    device.getButtons(),
                                    device.getButtonsLength(),
                                    device.supportsDualRumble());
                } else {
                    GamepadListJni.get()
                            .setGamepadData(
                                    webGamepadsPtr,
                                    /* index= */ i,
                                    /* mapping= */ false,
                                    /* connected= */ false,
                                    /* devicename= */ null,
                                    /* vendorId= */ 0,
                                    /* productId= */ 0,
                                    /* timestamp= */ 0,
                                    /* axes= */ null,
                                    /* buttons= */ null,
                                    /* buttonsLength= */ 0,
                                    /* supportsDualRumble= */ false);
                }
            }
        }
    }

    @CalledByNative
    static void setGamepadAPIActive(boolean isActive) {
        getInstance().setIsGamepadActive(isActive);
    }

    /** Sets whether the Gamepad API is active for testing. */
    public static void setGamepadApiActiveForTesting(boolean isActive) {
        boolean oldValue = isGamepadAPIActive();
        setGamepadAPIActive(isActive);
        ResettersForTesting.register(() -> setGamepadAPIActive(oldValue));
    }

    private void setIsGamepadActive(boolean isGamepadActive) {
        synchronized (mLock) {
            mIsGamepadAPIActive = isGamepadActive;
            if (isGamepadActive) {
                for (int i = 0; i < MAX_GAMEPADS; i++) {
                    GamepadDevice gamepadDevice = getDevice(i);
                    if (gamepadDevice == null) continue;
                    gamepadDevice.clearData();
                }
            }
        }
    }

    @CalledByNative
    static void setVibration(int index, double strongMagnitude, double weakMagnitude) {
        getInstance().doVibration(index, strongMagnitude, weakMagnitude);
    }

    private void doVibration(int index, double strongMagnitude, double weakMagnitude) {
        GamepadDevice device;
        synchronized (mLock) {
            device = getDevice(index);
        }
        if (device != null) {
            device.doVibration(strongMagnitude, weakMagnitude);
        }
    }

    @CalledByNative
    static void setZeroVibration(int index) {
        getInstance().cancelVibration(index);
    }

    private void cancelVibration(int index) {
        GamepadDevice device;
        synchronized (mLock) {
            device = getDevice(index);
        }
        if (device != null) {
            device.cancelVibration();
        }
    }

    private static class LazyHolder {
        private static final GamepadList INSTANCE = new GamepadList();
    }

    @NativeMethods
    interface Natives {
        void setGamepadData(
                long webGamepadsPtr,
                int index,
                boolean mapping,
                boolean connected,
                @Nullable String devicename,
                int vendorId,
                int productId,
                long timestamp,
                float @Nullable [] axes,
                float @Nullable [] buttons,
                int buttonsLength,
                boolean supportsDualRumble);
    }
}
