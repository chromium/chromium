// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.shortcuts;

import static org.chromium.base.ui.KeyboardUtils.NO_MODIFIER;
import static org.chromium.ui.base.KeyEventPreHandleResult.HANDLED;
import static org.chromium.ui.base.KeyEventPreHandleResult.NOT_HANDLED;

import android.view.KeyEvent;

import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.lifetime.LifetimeAssert;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.ui.KeyboardUtils;
import org.chromium.blink_public.common.BlinkFeatures;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ChromeCommandIds;
import org.chromium.content_public.browser.ContentFeatureMap;
import org.chromium.device.gamepad.GamepadList;
import org.chromium.ui.base.AcceleratorManager;
import org.chromium.ui.base.KeyEventPreHandleResult;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.util.KeyEventUtils;

/**
 * Registers browser keyboard shortcuts on a window's {@link AcceleratorManager} and routes matched
 * commands through {@link BrowserCommandDelegate}.
 */
@NullMarked
public class BrowserShortcutManager {
    private final AcceleratorManager mAcceleratorManager;
    private final BrowserCommandDelegate mCommandDelegate;
    private final @Nullable LifetimeAssert mLifetimeAssert;
    private long mNativeBrowserShortcutManagerAndroid;

    /**
     * Creates a shortcut manager and registers browser accelerators on {@code windowAndroid}.
     *
     * <p>The caller must call {@link #destroy()} before destroying the window's {@link
     * AcceleratorManager}.
     *
     * @param windowAndroid The window whose {@link AcceleratorManager} receives shortcut targets.
     * @param commandDelegate The delegate that evaluates and executes matched browser commands.
     */
    public BrowserShortcutManager(
            WindowAndroid windowAndroid, BrowserCommandDelegate commandDelegate) {
        mAcceleratorManager = AcceleratorManager.getOrCreate(windowAndroid);
        mCommandDelegate = commandDelegate;
        mNativeBrowserShortcutManagerAndroid =
                BrowserShortcutManagerJni.get().init(windowAndroid, commandDelegate);
        mLifetimeAssert = LifetimeAssert.create(this);
    }

    /**
     * Returns whether {@code event} must be left unhandled by Chrome so the Android system can
     * process it (TV/AV mode keys and non-alphabetic {@link KeyEvent#KEYCODE_F1} and {@link
     * KeyEvent#KEYCODE_F11}).
     *
     * @param event The incoming key event.
     * @return {@code true} if Chrome should leave {@code event} unhandled.
     */
    public static boolean shouldIgnoreKeyEvent(KeyEvent event) {
        return switch (event.getKeyCode()) {
            case KeyEvent.KEYCODE_TV,
                    KeyEvent.KEYCODE_GUIDE,
                    KeyEvent.KEYCODE_DVR,
                    KeyEvent.KEYCODE_AVR_INPUT,
                    KeyEvent.KEYCODE_AVR_POWER,
                    KeyEvent.KEYCODE_STB_INPUT,
                    KeyEvent.KEYCODE_STB_POWER,
                    KeyEvent.KEYCODE_TV_INPUT,
                    KeyEvent.KEYCODE_TV_POWER,
                    KeyEvent.KEYCODE_WINDOW ->
                    true;
            // Ignore F1/F11 from non-alphabetic input devices (e.g. OEM phone hardware buttons
            // mapped to function keycodes) while preserving real alphabetic keyboard shortcuts.
            case KeyEvent.KEYCODE_F1, KeyEvent.KEYCODE_F11 ->
                    !KeyEventUtils.isFromAlphabeticKeyboard(event);
            default -> false;
        };
    }

    /**
     * Evaluates {@code event} prior to renderer dispatch, executing reserved browser shortcuts,
     * pre-handled Android/gamepad keys, and window accelerators while flagging non-reserved browser
     * shortcuts with {@link KeyEventPreHandleResult#NOT_HANDLED_IS_SHORTCUT}.
     *
     * @param event The incoming key event.
     * @return The {@link KeyEventPreHandleResult} describing whether {@code event} was handled or
     *     recognized as a browser shortcut.
     */
    public @KeyEventPreHandleResult int preHandleKeyEvent(KeyEvent event) {
        assert mNativeBrowserShortcutManagerAndroid != 0;
        if (shouldIgnoreKeyEvent(event)) return NOT_HANDLED;

        switch (event.getKeyCode()) {
            case KeyEvent.KEYCODE_SEARCH -> {
                if (isUnmodifiedInitialKeyDown(event)) {
                    executeKeyboardCommand(ChromeCommandIds.FOCUS_SEARCH);
                }
                return HANDLED;
            }
            case KeyEvent.KEYCODE_MENU -> {
                if (ContentFeatureMap.isEnabled(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)) {
                    return NOT_HANDLED;
                }
                if (isUnmodifiedInitialKeyDown(event)) {
                    executeKeyboardCommand(ChromeCommandIds.SHOW_APP_MENU);
                }
                return HANDLED;
            }
            case KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1 -> {
                if (!isUnmodifiedInitialKeyDown(event)) return NOT_HANDLED;
                int commandId =
                        event.getKeyCode() == KeyEvent.KEYCODE_BUTTON_R1
                                ? ChromeCommandIds.SELECT_NEXT_TAB
                                : ChromeCommandIds.SELECT_PREVIOUS_TAB;
                return executeGamepadCommand(commandId) ? HANDLED : NOT_HANDLED;
            }
            default -> {}
        }

        if (event.getRepeatCount() != 0) {
            return NOT_HANDLED;
        }
        return BrowserShortcutManagerJni.get()
                .preHandleKeyEvent(mNativeBrowserShortcutManagerAndroid, event);
    }

    /**
     * Handles {@code event} after focused Android Views and web content decline it, executing any
     * matching non-reserved browser shortcut, window accelerator, or post-renderer Android/gamepad
     * key action.
     *
     * @param event The incoming key event.
     * @return {@code true} if the event was handled.
     */
    public boolean handleKeyEvent(KeyEvent event) {
        assert mNativeBrowserShortcutManagerAndroid != 0;
        int keyCode = event.getKeyCode();
        if (shouldIgnoreKeyEvent(event) || keyCode == KeyEvent.KEYCODE_SEARCH) {
            return false;
        }
        if (isUnmodifiedInitialKeyDown(event)) {
            return switch (keyCode) {
                case KeyEvent.KEYCODE_MENU ->
                        ContentFeatureMap.isEnabled(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
                                && (executeKeyboardCommand(
                                                ChromeCommandIds.OPEN_TAB_STRIP_CONTEXT_MENU)
                                        || executeKeyboardCommand(ChromeCommandIds.SHOW_APP_MENU));
                case KeyEvent.KEYCODE_BUTTON_B -> executeGamepadCommand(ChromeCommandIds.CLOSE_TAB);
                case KeyEvent.KEYCODE_BUTTON_X ->
                        executeGamepadCommand(ChromeCommandIds.FOCUS_LOCATION);
                case KeyEvent.KEYCODE_BUTTON_Y ->
                        executeGamepadCommand(ChromeCommandIds.SHOW_APP_MENU);
                case KeyEvent.KEYCODE_BUTTON_START ->
                        executeGamepadCommand(ChromeCommandIds.FORWARD);
                default -> mAcceleratorManager.processKeyEvent(event);
            };
        }
        return mAcceleratorManager.processKeyEvent(event);
    }

    private static boolean isUnmodifiedInitialKeyDown(KeyEvent event) {
        return event.getAction() == KeyEvent.ACTION_DOWN
                && event.getRepeatCount() == 0
                && KeyboardUtils.getMetaState(event) == NO_MODIFIER;
    }

    private boolean executeKeyboardCommand(int commandId) {
        if (mCommandDelegate.executeCommand(commandId)) {
            RecordHistogram.recordSparseHistogram(
                    "Browser.Shortcuts.TriggeredCommandId", commandId);
            return true;
        }
        return false;
    }

    private boolean executeGamepadCommand(int commandId) {
        return !GamepadList.isGamepadAPIActive() && mCommandDelegate.executeCommand(commandId);
    }

    /**
     * Unregisters accelerators and destroys the native {@code BrowserShortcutManagerAndroid}. Must
     * be called before the window's {@link AcceleratorManager} is destroyed.
     */
    public void destroy() {
        if (mNativeBrowserShortcutManagerAndroid != 0) {
            BrowserShortcutManagerJni.get().destroy(mNativeBrowserShortcutManagerAndroid);
            mNativeBrowserShortcutManagerAndroid = 0;
            LifetimeAssert.destroy(mLifetimeAssert);
        }
    }

    @NativeMethods
    interface Natives {
        long init(
                @JniType("ui::WindowAndroid*") WindowAndroid windowAndroid,
                BrowserCommandDelegate commandDelegate);

        void destroy(long nativeBrowserShortcutManagerAndroid);

        @KeyEventPreHandleResult
        int preHandleKeyEvent(long nativeBrowserShortcutManagerAndroid, KeyEvent event);
    }
}
