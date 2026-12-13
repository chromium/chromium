// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.shortcuts;

import static android.view.KeyEvent.ACTION_DOWN;
import static android.view.KeyEvent.ACTION_UP;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.ui.base.KeyEventPreHandleResult.HANDLED;
import static org.chromium.ui.base.KeyEventPreHandleResult.NOT_HANDLED;

import android.view.KeyEvent;

import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink_public.common.BlinkFeatures;
import org.chromium.chrome.browser.ChromeCommandIds;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.device.gamepad.GamepadList;
import org.chromium.ui.base.AcceleratorManager;
import org.chromium.ui.base.KeyEventPreHandleResult;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.util.KeyEventUtils;

/**
 * Native unit tests for {@link BrowserShortcutManager} and {@code BrowserShortcutManagerAndroid}.
 */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(Batch.UNIT_TESTS)
public class BrowserShortcutManagerTest {
    private static final String TRIGGERED_HISTOGRAM = "Browser.Shortcuts.TriggeredCommandId";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private BrowserCommandDelegate mCommandDelegate;

    private WindowAndroid mWindowAndroid;
    private AcceleratorManager mAcceleratorManager;
    private BrowserShortcutManager mShortcutManager;

    @BeforeClass
    public static void setUpBeforeClass() {
        NativeLibraryTestUtils.loadNativeLibraryNoBrowserProcess();
    }

    @Before
    public void setUp() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mWindowAndroid =
                            new WindowAndroid(
                                    ContextUtils.getApplicationContext(),
                                    /* occlusionTrackingAllowed= */ false);
                    mAcceleratorManager = AcceleratorManager.getOrCreate(mWindowAndroid);
                    mShortcutManager = new BrowserShortcutManager(mWindowAndroid, mCommandDelegate);
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mShortcutManager != null) {
                        mShortcutManager.destroy();
                    }
                    mAcceleratorManager.destroy();
                    mWindowAndroid.destroy();
                });
    }

    private boolean handleKeyDown(int keyCode, int metaState) {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mShortcutManager.handleKeyEvent(
                                new KeyEvent(
                                        /* downTime= */ 0,
                                        /* eventTime= */ 0,
                                        KeyEvent.ACTION_DOWN,
                                        keyCode,
                                        /* repeat= */ 0,
                                        metaState)));
    }

    private @KeyEventPreHandleResult int preHandleKey(int action, int keyCode, int metaState) {
        return ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mShortcutManager.preHandleKeyEvent(
                                new KeyEvent(
                                        /* downTime= */ 0,
                                        /* eventTime= */ 0,
                                        action,
                                        keyCode,
                                        /* repeat= */ 0,
                                        metaState)));
    }

    @Test
    @SmallTest
    public void testHandleKeyEvent_ExecutesCommandAndRecordsHistogram() {
        when(mCommandDelegate.executeCommand(ChromeCommandIds.NEW_TAB)).thenReturn(true);

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        TRIGGERED_HISTOGRAM, ChromeCommandIds.NEW_TAB)) {
            assertTrue(handleKeyDown(KeyEvent.KEYCODE_T, KeyEvent.META_CTRL_ON));
        }
        verify(mCommandDelegate).executeCommand(ChromeCommandIds.NEW_TAB);

        assertFalse(handleKeyDown(KeyEvent.KEYCODE_A, /* metaState= */ 0));
    }

    @Test
    @SmallTest
    public void testHandleKeyEvent_UnhandledCommandReturnsFalse() {
        when(mCommandDelegate.executeCommand(ChromeCommandIds.CLOSE_FIND_OR_STOP))
                .thenReturn(false);

        assertFalse(handleKeyDown(KeyEvent.KEYCODE_ESCAPE, /* metaState= */ 0));
        verify(mCommandDelegate).executeCommand(ChromeCommandIds.CLOSE_FIND_OR_STOP);
    }

    @Test
    @SmallTest
    public void testDestroy_UnregistersAccelerators() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mShortcutManager.destroy();
                    mShortcutManager = null;
                    assertFalse(
                            mAcceleratorManager.processKeyEvent(
                                    new KeyEvent(
                                            /* downTime= */ 0,
                                            /* eventTime= */ 0,
                                            KeyEvent.ACTION_DOWN,
                                            KeyEvent.KEYCODE_T,
                                            /* repeat= */ 0,
                                            KeyEvent.META_CTRL_ON)));
                });
        verifyNoInteractions(mCommandDelegate);
    }

    @Test
    @SmallTest
    public void testPreHandleKeyEvent_ReservedAndNonReservedShortcuts() {
        when(mCommandDelegate.isTabbedBrowserCommandSupported()).thenReturn(true);
        when(mCommandDelegate.executeCommand(ChromeCommandIds.NEW_TAB)).thenReturn(true);

        try (var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        TRIGGERED_HISTOGRAM, ChromeCommandIds.NEW_TAB)) {
            assertEquals(
                    KeyEventPreHandleResult.HANDLED,
                    preHandleKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_T, KeyEvent.META_CTRL_ON));
        }
        verify(mCommandDelegate).executeCommand(ChromeCommandIds.NEW_TAB);

        // Key-repeat events are ignored to preserve Android's non-repeating behavior.
        assertEquals(
                KeyEventPreHandleResult.NOT_HANDLED,
                (int)
                        ThreadUtils.runOnUiThreadBlocking(
                                () ->
                                        mShortcutManager.preHandleKeyEvent(
                                                new KeyEvent(
                                                        /* downTime= */ 0,
                                                        /* eventTime= */ 0,
                                                        KeyEvent.ACTION_DOWN,
                                                        KeyEvent.KEYCODE_T,
                                                        /* repeat= */ 1,
                                                        KeyEvent.META_CTRL_ON))));

        // Non-reserved browser shortcuts return NOT_HANDLED_IS_SHORTCUT on key down without
        // executing, and NOT_HANDLED on key up.
        assertEquals(
                KeyEventPreHandleResult.NOT_HANDLED_IS_SHORTCUT,
                preHandleKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_F, KeyEvent.META_CTRL_ON));
        assertEquals(
                KeyEventPreHandleResult.NOT_HANDLED,
                preHandleKey(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_F, KeyEvent.META_CTRL_ON));
        verify(mCommandDelegate, never()).executeCommand(ChromeCommandIds.FIND);

        assertEquals(
                KeyEventPreHandleResult.NOT_HANDLED,
                preHandleKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_A, /* metaState= */ 0));
    }

    @Test
    @SmallTest
    public void testPreHandleKeyEvent_Fullscreen() {
        when(mCommandDelegate.isTabbedBrowserCommandSupported()).thenReturn(true);
        when(mCommandDelegate.isFullscreen()).thenReturn(true);
        when(mCommandDelegate.executeCommand(ChromeCommandIds.EXIT)).thenReturn(true);

        // In fullscreen, Ctrl+T (NEW_TAB) yields to the page, whereas Ctrl+Q (EXIT) stays reserved.
        assertEquals(
                KeyEventPreHandleResult.NOT_HANDLED_IS_SHORTCUT,
                preHandleKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_T, KeyEvent.META_CTRL_ON));
        verify(mCommandDelegate, never()).executeCommand(ChromeCommandIds.NEW_TAB);

        assertEquals(
                KeyEventPreHandleResult.HANDLED,
                preHandleKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_Q, KeyEvent.META_CTRL_ON));
        verify(mCommandDelegate).executeCommand(ChromeCommandIds.EXIT);
    }

    @Test
    @SmallTest
    public void testPreHandleKeyEvent_NonTabbedMode() {
        // In non-tabbed (Custom Tab / Webapp) mode, all browser shortcuts fall through pre-renderer
        // as NOT_HANDLED so web content gets first priority.
        when(mCommandDelegate.isTabbedBrowserCommandSupported()).thenReturn(false);

        assertEquals(
                KeyEventPreHandleResult.NOT_HANDLED,
                preHandleKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_T, KeyEvent.META_CTRL_ON));
        assertEquals(
                KeyEventPreHandleResult.NOT_HANDLED,
                preHandleKey(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_F, KeyEvent.META_CTRL_ON));
        verify(mCommandDelegate, never()).executeCommand(ChromeCommandIds.NEW_TAB);
        verify(mCommandDelegate, never()).executeCommand(ChromeCommandIds.FIND);
    }

    private HistogramWatcher expectTriggered(int commandId) {
        return HistogramWatcher.newSingleRecordWatcher(TRIGGERED_HISTOGRAM, commandId);
    }

    @Test
    @SmallTest
    public void testShouldIgnoreKeyEvent_TvAndNonAlphabeticFunctionKeys() {
        assertTrue(
                BrowserShortcutManager.shouldIgnoreKeyEvent(
                        new KeyEvent(ACTION_DOWN, KeyEvent.KEYCODE_TV)));
        assertEquals(NOT_HANDLED, preHandleKey(ACTION_DOWN, KeyEvent.KEYCODE_TV, 0));
        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(false);
        assertTrue(
                BrowserShortcutManager.shouldIgnoreKeyEvent(
                        new KeyEvent(ACTION_DOWN, KeyEvent.KEYCODE_F1)));
        assertEquals(NOT_HANDLED, preHandleKey(ACTION_DOWN, KeyEvent.KEYCODE_F1, 0));
        assertFalse(handleKeyDown(KeyEvent.KEYCODE_F1, 0));
        verify(mCommandDelegate, never()).executeCommand(ChromeCommandIds.HELP_PAGE_VIA_KEYBOARD);
        assertTrue(
                BrowserShortcutManager.shouldIgnoreKeyEvent(
                        new KeyEvent(ACTION_DOWN, KeyEvent.KEYCODE_F11)));
        assertEquals(NOT_HANDLED, preHandleKey(ACTION_DOWN, KeyEvent.KEYCODE_F11, 0));
        assertFalse(handleKeyDown(KeyEvent.KEYCODE_F11, 0));
        verify(mCommandDelegate, never()).executeCommand(ChromeCommandIds.FULLSCREEN);

        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(true);
        when(mCommandDelegate.executeCommand(ChromeCommandIds.HELP_PAGE_VIA_KEYBOARD))
                .thenReturn(true);
        assertFalse(
                BrowserShortcutManager.shouldIgnoreKeyEvent(
                        new KeyEvent(ACTION_DOWN, KeyEvent.KEYCODE_F1)));
        assertTrue(handleKeyDown(KeyEvent.KEYCODE_F1, 0));
        when(mCommandDelegate.executeCommand(ChromeCommandIds.FULLSCREEN)).thenReturn(true);
        assertFalse(
                BrowserShortcutManager.shouldIgnoreKeyEvent(
                        new KeyEvent(ACTION_DOWN, KeyEvent.KEYCODE_F11)));
        assertTrue(handleKeyDown(KeyEvent.KEYCODE_F11, 0));
    }

    @Test
    @SmallTest
    public void testSearchKey_ConsumesAllEventsAndExecutesFocusSearch() {
        when(mCommandDelegate.executeCommand(ChromeCommandIds.FOCUS_SEARCH)).thenReturn(true);
        KeyEvent repeat = new KeyEvent(0, 0, ACTION_DOWN, KeyEvent.KEYCODE_SEARCH, 1);
        try (var watcher = expectTriggered(ChromeCommandIds.FOCUS_SEARCH)) {
            assertEquals(HANDLED, preHandleKey(ACTION_DOWN, KeyEvent.KEYCODE_SEARCH, 0));
            assertEquals(HANDLED, preHandleKey(ACTION_UP, KeyEvent.KEYCODE_SEARCH, 0));
            assertEquals(
                    HANDLED,
                    preHandleKey(ACTION_DOWN, KeyEvent.KEYCODE_SEARCH, KeyEvent.META_CTRL_ON));
            int repeatResult =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> mShortcutManager.preHandleKeyEvent(repeat));
            assertEquals(HANDLED, repeatResult);
            assertFalse(handleKeyDown(KeyEvent.KEYCODE_SEARCH, 0));
        }
        verify(mCommandDelegate).executeCommand(ChromeCommandIds.FOCUS_SEARCH);
    }

    @Test
    @SmallTest
    @DisableFeatures(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
    public void testMenuKey_ContextMenuDisabled() {
        when(mCommandDelegate.executeCommand(ChromeCommandIds.SHOW_APP_MENU)).thenReturn(true);
        try (var watcher = expectTriggered(ChromeCommandIds.SHOW_APP_MENU)) {
            assertEquals(HANDLED, preHandleKey(ACTION_DOWN, KeyEvent.KEYCODE_MENU, 0));
            assertEquals(HANDLED, preHandleKey(ACTION_UP, KeyEvent.KEYCODE_MENU, 0));
            assertFalse(handleKeyDown(KeyEvent.KEYCODE_MENU, 0));
        }
        verify(mCommandDelegate).executeCommand(ChromeCommandIds.SHOW_APP_MENU);
    }

    @Test
    @SmallTest
    @EnableFeatures(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
    public void testMenuKey_ContextMenuEnabled() {
        assertEquals(NOT_HANDLED, preHandleKey(ACTION_DOWN, KeyEvent.KEYCODE_MENU, 0));
        when(mCommandDelegate.executeCommand(ChromeCommandIds.SHOW_APP_MENU)).thenReturn(true);
        try (var watcher = expectTriggered(ChromeCommandIds.SHOW_APP_MENU)) {
            assertTrue(handleKeyDown(KeyEvent.KEYCODE_MENU, 0));
        }
        verify(mCommandDelegate).executeCommand(ChromeCommandIds.OPEN_TAB_STRIP_CONTEXT_MENU);
        verify(mCommandDelegate).executeCommand(ChromeCommandIds.SHOW_APP_MENU);
    }

    @Test
    @SmallTest
    public void testGamepadShortcuts_RespectsEnablementAndGamepadApi() {
        GamepadList.setGamepadApiActiveForTesting(false);
        when(mCommandDelegate.executeCommand(ChromeCommandIds.SELECT_NEXT_TAB)).thenReturn(true);
        when(mCommandDelegate.executeCommand(ChromeCommandIds.CLOSE_TAB)).thenReturn(true);
        when(mCommandDelegate.executeCommand(ChromeCommandIds.FOCUS_LOCATION)).thenReturn(true);
        when(mCommandDelegate.executeCommand(ChromeCommandIds.SHOW_APP_MENU)).thenReturn(true);
        when(mCommandDelegate.executeCommand(ChromeCommandIds.FORWARD)).thenReturn(true);
        try (var watcher =
                HistogramWatcher.newBuilder().expectNoRecords(TRIGGERED_HISTOGRAM).build()) {
            assertEquals(HANDLED, preHandleKey(ACTION_DOWN, KeyEvent.KEYCODE_BUTTON_R1, 0));
            assertEquals(NOT_HANDLED, preHandleKey(ACTION_UP, KeyEvent.KEYCODE_BUTTON_R1, 0));
            assertEquals(NOT_HANDLED, preHandleKey(ACTION_DOWN, KeyEvent.KEYCODE_BUTTON_L1, 0));
            assertTrue(handleKeyDown(KeyEvent.KEYCODE_BUTTON_B, 0));
            assertTrue(handleKeyDown(KeyEvent.KEYCODE_BUTTON_X, 0));
            assertTrue(handleKeyDown(KeyEvent.KEYCODE_BUTTON_Y, 0));
            assertTrue(handleKeyDown(KeyEvent.KEYCODE_BUTTON_START, 0));
        }
        verify(mCommandDelegate).executeCommand(ChromeCommandIds.SELECT_NEXT_TAB);
        GamepadList.setGamepadApiActiveForTesting(true);
        assertEquals(NOT_HANDLED, preHandleKey(ACTION_DOWN, KeyEvent.KEYCODE_BUTTON_R1, 0));
        assertFalse(handleKeyDown(KeyEvent.KEYCODE_BUTTON_B, 0));
    }
}
