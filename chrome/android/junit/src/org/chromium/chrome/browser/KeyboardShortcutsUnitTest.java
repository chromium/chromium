// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.os.SystemClock;
import android.view.KeyEvent;
import android.view.KeyboardShortcutGroup;
import android.view.KeyboardShortcutInfo;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink_public.common.BlinkFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.KeyboardShortcuts.KeyboardShortcutsSemanticMeaning;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.incognito.IncognitoUtilsJni;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.device.gamepad.GamepadList;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.util.KeyEventUtils;

import java.util.List;

/** Unit tests for {@link KeyboardShortcuts} redirection. */
@RunWith(BaseRobolectricTestRunner.class)
public class KeyboardShortcutsUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private MenuOrKeyboardActionController mController;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private Profile mProfile;
    @Mock private FullscreenManager mFullscreenManager;
    @Mock private IncognitoUtils.Natives mIncognitoUtilsJniMock;
    @Mock private KeyboardShortcuts.Natives mKeyboardShortcutsJniMock;

    @Before
    public void setUp() {
        when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        IncognitoUtilsJni.setInstanceForTesting(mIncognitoUtilsJniMock);
        KeyboardShortcutsJni.setInstanceForTesting(mKeyboardShortcutsJniMock);
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID)
    public void testOpenNewWindow_RedirectsToIncognito_WhenForced() {
        doReturn(true).when(mIncognitoUtilsJniMock).getIncognitoModeForced(any());

        assertTrue(onKeyDown(KeyEvent.KEYCODE_N, KeyEvent.META_CTRL_ON));

        verify(mController)
                .onMenuOrKeyboardAction(eq(R.id.new_incognito_window_menu_id), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID)
    public void testOpenNewTab_RedirectsToIncognito_WhenForced() {
        doReturn(true).when(mIncognitoUtilsJniMock).getIncognitoModeForced(any());
        when(mTabModel.isIncognito()).thenReturn(false);

        assertTrue(onKeyDown(KeyEvent.KEYCODE_T, KeyEvent.META_CTRL_ON));

        verify(mController).onMenuOrKeyboardAction(eq(R.id.new_incognito_tab_menu_id), eq(false));
    }

    @Test
    public void testQuitChrome_TriggersMenuOrKeyboardAction() {
        doReturn(true).when(mController).onMenuOrKeyboardAction(eq(R.id.quit_chrome), eq(false));

        assertTrue(onKeyDown(KeyEvent.KEYCODE_Q, KeyEvent.META_CTRL_ON));

        verify(mController).onMenuOrKeyboardAction(eq(R.id.quit_chrome), eq(false));
    }

    @Test
    public void testDuplicateTab_AltShiftD() {
        KeyEvent event =
                createKeyEvent(KeyEvent.KEYCODE_D, KeyEvent.META_ALT_ON | KeyEvent.META_SHIFT_ON);
        doReturn(true)
                .when(mController)
                .onMenuOrKeyboardAction(eq(R.id.duplicate_tab_menu_id), eq(false));

        assertFalse(
                KeyboardShortcuts.onKeyDown(
                        event,
                        /* isCurrentTabVisible= */ false,
                        /* tabSwitchingEnabled= */ true,
                        mTabModelSelector,
                        mController));
        assertFalse(
                KeyboardShortcuts.onKeyDown(
                        event,
                        /* isCurrentTabVisible= */ true,
                        /* tabSwitchingEnabled= */ false,
                        mTabModelSelector,
                        mController));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());

        assertTrue(onKeyDown(event));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.duplicate_tab_menu_id), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_KEYBOARD_SHORTCUT_OPEN_FILE)
    public void testOpenFile_CtrlO_TriggersOpenFileDialog() {
        KeyEvent event =
                new KeyEvent(
                        SystemClock.uptimeMillis(),
                        SystemClock.uptimeMillis(),
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_O,
                        0,
                        KeyEvent.META_CTRL_ON);

        assertTrue(KeyboardShortcuts.onKeyDown(event, true, true, mTabModelSelector, mController));

        verify(mController).onMenuOrKeyboardAction(eq(R.id.open_file_id), eq(false));
    }

    @Test
    public void testGamepadR1_WhenGamepadApiActive_DoesNotMoveTab() {
        GamepadList.setGamepadApiActiveForTesting(true);

        assertNull(dispatchKeyEvent(KeyEvent.KEYCODE_BUTTON_R1));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());
    }

    @Test
    public void testGamepadL1_WhenGamepadApiActive_DoesNotMoveTab() {
        GamepadList.setGamepadApiActiveForTesting(true);

        assertNull(dispatchKeyEvent(KeyEvent.KEYCODE_BUTTON_L1));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());
    }

    @Test
    public void testGamepadR1_WhenGamepadApiInactive_MovesToNextTab() {
        GamepadList.setGamepadApiActiveForTesting(false);

        assertTrue(dispatchKeyEvent(KeyEvent.KEYCODE_BUTTON_R1));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.select_next_tab), eq(false));
    }

    @Test
    public void testGamepadL1_WhenGamepadApiInactive_MovesToPreviousTab() {
        GamepadList.setGamepadApiActiveForTesting(false);

        assertTrue(dispatchKeyEvent(KeyEvent.KEYCODE_BUTTON_L1));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.select_previous_tab), eq(false));
    }

    @Test
    public void testGamepadButtonB_OnKeyDown_WhenGamepadApiActive_ReturnsFalse() {
        GamepadList.setGamepadApiActiveForTesting(true);

        assertFalse(onKeyDown(KeyEvent.KEYCODE_BUTTON_B));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());
    }

    @Test
    public void testGamepadButtonB_OnKeyDown_WhenGamepadApiInactive_ClosesTab() {
        GamepadList.setGamepadApiActiveForTesting(false);

        assertTrue(onKeyDown(KeyEvent.KEYCODE_BUTTON_B));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.close_tab), eq(false));
    }

    @Test
    @EnableFeatures(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
    public void testKeycodeMenu_DispatchKeyEvent_DeferredWhenFeatureEnabled() {
        assertNull(dispatchKeyEvent(KeyEvent.KEYCODE_MENU));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());
    }

    @Test
    @DisableFeatures(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
    public void testKeycodeMenu_DispatchKeyEvent_HandledWhenFeatureDisabled() {
        assertTrue(dispatchKeyEvent(KeyEvent.KEYCODE_MENU));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.show_menu), eq(false));
    }

    @Test
    @EnableFeatures(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
    public void testKeycodeMenu_OnKeyDown_OpensTabStripContextMenuWhenFocused() {
        doReturn(true)
                .when(mController)
                .onMenuOrKeyboardAction(eq(R.id.open_tab_strip_context_menu), eq(false));

        assertTrue(onKeyDown(KeyEvent.KEYCODE_MENU));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.open_tab_strip_context_menu), eq(false));
        verify(mController, never()).onMenuOrKeyboardAction(eq(R.id.show_menu), eq(false));
    }

    @Test
    @EnableFeatures(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)
    public void testKeycodeMenu_OnKeyDown_OpensAppMenu() {
        assertTrue(onKeyDown(KeyEvent.KEYCODE_MENU));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.show_menu), eq(false));
    }

    @Test
    public void testReloadTab_F5_TriggersReload() {
        // Setup.
        KeyEvent event = createKeyEvent(KeyEvent.KEYCODE_F5, /* metaState= */ 0);

        // Act.
        boolean handled = onKeyDown(event);

        // Verify.
        assertTrue(handled);
        verify(mController).onMenuOrKeyboardAction(eq(R.id.reload_menu_id), eq(false));
    }

    @Test
    public void testReloadTab_ShiftF5_TriggersReloadBypassingCache() {
        // Setup.
        KeyEvent event = createKeyEvent(KeyEvent.KEYCODE_F5, KeyEvent.META_SHIFT_ON);

        // Act.
        boolean handled = onKeyDown(event);

        // Verify.
        assertTrue(handled);
        verify(mController).onMenuOrKeyboardAction(eq(R.id.reload_ignoring_cache), eq(false));
        verify(mController, never()).onMenuOrKeyboardAction(eq(R.id.reload_menu_id), eq(false));
    }

    @Test
    public void testClearBrowsingData_CtrlShiftBackspace_TriggersQuickDelete() {
        // Setup.
        KeyEvent event =
                createKeyEvent(
                        KeyEvent.KEYCODE_DEL, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON);

        // Act.
        boolean handled = onKeyDown(event);

        // Verify.
        assertTrue(handled);
        verify(mController).onMenuOrKeyboardAction(eq(R.id.quick_delete_menu_id), eq(false));
    }

    @Test
    public void testClearBrowsingData_CtrlShiftForwardDelete_TriggersQuickDelete() {
        // Setup.
        KeyEvent event =
                createKeyEvent(
                        KeyEvent.KEYCODE_FORWARD_DEL,
                        KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON);

        // Act.
        boolean handled = onKeyDown(event);

        // Verify.
        assertTrue(handled);
        verify(mController).onMenuOrKeyboardAction(eq(R.id.quick_delete_menu_id), eq(false));
    }

    @Test
    public void testFocusWebContentsPane_CtrlF6_DeferredInDispatchAndHandledInOnKeyDown() {
        KeyEvent event = createKeyEvent(KeyEvent.KEYCODE_F6, KeyEvent.META_CTRL_ON);
        doReturn(true)
                .when(mController)
                .onMenuOrKeyboardAction(eq(R.id.focus_web_contents_pane), eq(false));

        assertNull(
                KeyboardShortcuts.dispatchKeyEvent(
                        event,
                        /* uiInitialized= */ true,
                        /* fullscreenManager= */ null,
                        mController,
                        ApplicationProvider.getApplicationContext()));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());

        assertFalse(
                KeyboardShortcuts.onKeyDown(
                        event,
                        /* isCurrentTabVisible= */ false,
                        /* tabSwitchingEnabled= */ true,
                        mTabModelSelector,
                        mController));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());

        assertTrue(onKeyDown(event));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.focus_web_contents_pane), eq(false));
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    public void testFindInPage_DispatchesActionByKeyCombo() {
        doReturn(true).when(mController).onMenuOrKeyboardAction(anyInt(), eq(false));

        assertTrue(onKeyDown(KeyEvent.KEYCODE_F, KeyEvent.META_CTRL_ON));
        verify(mController).onMenuOrKeyboardAction(R.id.find_in_page_id, false);

        assertTrue(onKeyDown(KeyEvent.KEYCODE_G, KeyEvent.META_CTRL_ON));
        assertTrue(onKeyDown(KeyEvent.KEYCODE_F3));
        verify(mController, times(2)).onMenuOrKeyboardAction(R.id.find_next_id, false);

        assertTrue(onKeyDown(KeyEvent.KEYCODE_G, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
        assertTrue(onKeyDown(KeyEvent.KEYCODE_F3, KeyEvent.META_SHIFT_ON));
        verify(mController, times(2)).onMenuOrKeyboardAction(R.id.find_previous_id, false);
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @EnableFeatures(ChromeFeatureList.ANDROID_KEYBOARD_SHORTCUT_HINTS)
    public void testGetShortcutText_RequiresAlphabeticKeyboard() {
        when(mKeyboardShortcutsJniMock.getShortcutTextForCommandId(ChromeCommandIds.NEW_TAB))
                .thenReturn("Ctrl+T");

        DeviceInput.setSupportsAlphabeticKeyboardForTesting(false);
        assertNull(
                KeyboardShortcuts.getShortcutText(
                        ApplicationProvider.getApplicationContext(), R.id.new_tab_menu_id));

        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);
        assertEquals(
                "Ctrl+T",
                KeyboardShortcuts.getShortcutText(
                        ApplicationProvider.getApplicationContext(), R.id.new_tab_menu_id));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_KEYBOARD_SHORTCUT_HINTS)
    public void testGetShortcutText_ReturnsNullOnPhone() {
        when(mKeyboardShortcutsJniMock.getShortcutTextForCommandId(ChromeCommandIds.NEW_TAB))
                .thenReturn("Ctrl+T");
        DeviceInput.setSupportsAlphabeticKeyboardForTesting(true);

        assertNull(
                KeyboardShortcuts.getShortcutText(
                        ApplicationProvider.getApplicationContext(), R.id.new_tab_menu_id));
    }

    @Test
    @EnableFeatures({
        UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS,
        BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU,
        ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE
    })
    public void testUnifiedShortcutsEnabled_ShortCircuitsAllKeys() {
        GamepadList.setGamepadApiActiveForTesting(false);
        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(false);
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(true);

        assertNull(dispatchKeyEvent(KeyEvent.KEYCODE_SEARCH));
        assertNull(dispatchKeyEvent(KeyEvent.KEYCODE_BUTTON_R1));
        assertNull(dispatchKeyEvent(KeyEvent.KEYCODE_TV));
        assertNull(dispatchKeyEvent(KeyEvent.KEYCODE_F1));
        assertNull(
                KeyboardShortcuts.dispatchKeyEvent(
                        createKeyEvent(KeyEvent.KEYCODE_F11, /* metaState= */ 0),
                        /* uiInitialized= */ true,
                        mFullscreenManager,
                        mController,
                        ApplicationProvider.getApplicationContext()));
        assertFalse(onKeyDown(KeyEvent.KEYCODE_T, KeyEvent.META_CTRL_ON));
        assertFalse(onKeyDown(KeyEvent.KEYCODE_F11));
        assertFalse(onKeyDown(KeyEvent.KEYCODE_BUTTON_B));
        assertFalse(onKeyDown(KeyEvent.KEYCODE_MENU));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    public void testTaskManager_ShiftEscOnlyAndNoSpuriousEscUma() {
        assertTrue(onKeyDown(KeyEvent.KEYCODE_ESCAPE, KeyEvent.META_SHIFT_ON));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.task_manager), eq(false));

        assertFalse(onKeyDown(KeyEvent.KEYCODE_ESCAPE, KeyEvent.META_CTRL_ON));
        try (HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Accessibility.Android.KeyboardShortcut.NoScreenReader8")
                        .build()) {
            assertFalse(onKeyDown(KeyEvent.KEYCODE_ESCAPE));
            assertFalse(
                    onKeyDown(
                            KeyEvent.KEYCODE_ESCAPE,
                            KeyEvent.META_META_ON | KeyEvent.META_SHIFT_ON));
        }
        verify(mController, times(1)).onMenuOrKeyboardAction(anyInt(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testToggleImmersive_F11_EntersInOnKeyDownAndExitsInDispatchWhenFullscreen() {
        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(true);
        KeyEvent event = createKeyEvent(KeyEvent.KEYCODE_F11, /* metaState= */ 0);
        doReturn(true)
                .when(mController)
                .onMenuOrKeyboardAction(eq(R.id.fullscreen_button), eq(false));

        // 1. When not in fullscreen, dispatchKeyEvent defers F11 so web content gets first
        // priority.
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(false);
        assertNull(
                KeyboardShortcuts.dispatchKeyEvent(
                        event,
                        /* uiInitialized= */ true,
                        mFullscreenManager,
                        mController,
                        ApplicationProvider.getApplicationContext()));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());

        // Ignored when no active tab is visible (e.g. in the Hub / tab switcher) or in non-tabbed
        // windows (e.g. Custom Tabs where tabSwitchingEnabled is false).
        assertFalse(
                KeyboardShortcuts.onKeyDown(
                        event,
                        /* isCurrentTabVisible= */ false,
                        /* tabSwitchingEnabled= */ true,
                        mTabModelSelector,
                        mController));
        assertFalse(
                KeyboardShortcuts.onKeyDown(
                        event,
                        /* isCurrentTabVisible= */ true,
                        /* tabSwitchingEnabled= */ false,
                        mTabModelSelector,
                        mController));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());

        // Handled in onKeyDown when active tab is visible and page did not consume F11.
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Accessibility.Android.KeyboardShortcut.NoScreenReader8",
                        KeyboardShortcutsSemanticMeaning.TOGGLE_IMMERSIVE)) {
            assertTrue(onKeyDown(event));
        }
        verify(mController).onMenuOrKeyboardAction(eq(R.id.fullscreen_button), eq(false));

        // 2. When already in fullscreen, dispatchKeyEvent consumes F11 before the page can consume
        // it so web content cannot trap the user in fullscreen.
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(true);
        try (HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Accessibility.Android.KeyboardShortcut.NoScreenReader8",
                        KeyboardShortcutsSemanticMeaning.TOGGLE_IMMERSIVE)) {
            assertTrue(
                    KeyboardShortcuts.dispatchKeyEvent(
                            event,
                            /* uiInitialized= */ true,
                            mFullscreenManager,
                            mController,
                            ApplicationProvider.getApplicationContext()));
        }
        verify(mController, times(2)).onMenuOrKeyboardAction(eq(R.id.fullscreen_button), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    @DisableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    public void testToggleImmersive_F11_IgnoredForNonAlphabeticKeyboard() {
        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(false);
        KeyEvent event = createKeyEvent(KeyEvent.KEYCODE_F11, /* metaState= */ 0);

        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(false);
        assertEquals(
                Boolean.FALSE,
                KeyboardShortcuts.dispatchKeyEvent(
                        event,
                        /* uiInitialized= */ true,
                        mFullscreenManager,
                        mController,
                        ApplicationProvider.getApplicationContext()));
        assertFalse(onKeyDown(event));

        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(true);
        assertEquals(
                Boolean.FALSE,
                KeyboardShortcuts.dispatchKeyEvent(
                        event,
                        /* uiInitialized= */ true,
                        mFullscreenManager,
                        mController,
                        ApplicationProvider.getApplicationContext()));
        assertFalse(onKeyDown(event));

        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testToggleImmersive_F11_DisabledWhenFeatureOff() {
        KeyEventUtils.setIsFromAlphabeticKeyboardForTesting(true);
        KeyEvent event = createKeyEvent(KeyEvent.KEYCODE_F11, /* metaState= */ 0);
        when(mFullscreenManager.getPersistentFullscreenMode()).thenReturn(true);

        assertNull(
                KeyboardShortcuts.dispatchKeyEvent(
                        event,
                        /* uiInitialized= */ true,
                        mFullscreenManager,
                        mController,
                        ApplicationProvider.getApplicationContext()));
        assertFalse(onKeyDown(event));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    @DisableFeatures({
        ChromeFeatureList.TASK_MANAGER_CLANK,
        ContentFeatureList.ANDROID_DEV_TOOLS_FRONTEND,
        UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS
    })
    public void testCreateShortcutGroup_IncludesFullscreenWhenFeatureEnabled() {
        KeyboardShortcutInfo info = findToggleFullscreenShortcut();
        assertNotNull(info);
        assertEquals(KeyEvent.KEYCODE_F11, info.getKeycode());
        assertEquals(0, info.getModifiers());
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE,
        ChromeFeatureList.TASK_MANAGER_CLANK,
        ContentFeatureList.ANDROID_DEV_TOOLS_FRONTEND,
        UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS
    })
    public void testCreateShortcutGroup_ExcludesFullscreenWhenFeatureDisabled() {
        assertNull(findToggleFullscreenShortcut());
    }

    private static KeyboardShortcutInfo findToggleFullscreenShortcut() {
        Context context = ApplicationProvider.getApplicationContext();
        String expectedGroup = context.getString(R.string.keyboard_shortcut_webpage_group_header);
        String expectedLabel = context.getString(R.string.keyboard_shortcut_toggle_fullscreen);
        List<KeyboardShortcutGroup> groups = KeyboardShortcuts.createShortcutGroup(context);
        for (KeyboardShortcutGroup group : groups) {
            if (!expectedGroup.contentEquals(group.getLabel())) continue;
            for (KeyboardShortcutInfo item : group.getItems()) {
                if (expectedLabel.contentEquals(item.getLabel())) return item;
            }
        }
        return null;
    }

    private static KeyEvent createKeyEvent(int keyCode, int metaState) {
        return new KeyEvent(
                SystemClock.uptimeMillis(),
                SystemClock.uptimeMillis(),
                KeyEvent.ACTION_DOWN,
                keyCode,
                /* repeat= */ 0,
                metaState);
    }

    private Boolean dispatchKeyEvent(int keyCode) {
        return KeyboardShortcuts.dispatchKeyEvent(
                createKeyEvent(keyCode, /* metaState= */ 0),
                /* uiInitialized= */ true,
                /* fullscreenManager= */ null,
                mController,
                ApplicationProvider.getApplicationContext());
    }

    private boolean onKeyDown(int keyCode) {
        return onKeyDown(keyCode, /* metaState= */ 0);
    }

    private boolean onKeyDown(int keyCode, int metaState) {
        return onKeyDown(createKeyEvent(keyCode, metaState));
    }

    private boolean onKeyDown(KeyEvent event) {
        return KeyboardShortcuts.onKeyDown(
                event,
                /* isCurrentTabVisible= */ true,
                /* tabSwitchingEnabled= */ true,
                mTabModelSelector,
                mController);
    }
}
