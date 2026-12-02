// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.chromium.base.ui.KeyboardUtils.ALT;
import static org.chromium.base.ui.KeyboardUtils.CTRL;
import static org.chromium.base.ui.KeyboardUtils.NO_MODIFIER;
import static org.chromium.base.ui.KeyboardUtils.SHIFT;

import android.content.Context;
import android.content.res.Resources;
import android.util.SparseArray;
import android.view.KeyEvent;
import android.view.KeyboardShortcutGroup;
import android.view.KeyboardShortcutInfo;

import androidx.annotation.IdRes;
import androidx.annotation.IntDef;
import androidx.annotation.StringRes;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.ui.KeyboardUtils;
import org.chromium.blink_public.common.BlinkFeatures;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.bookmarks.bar.BookmarkBarUtils;
import org.chromium.chrome.browser.devtools.DevToolsWindowAndroid;
import org.chromium.chrome.browser.feedback.FeedbackPolicyManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.task_manager.TaskManager;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.content_public.browser.ContentFeatureMap;
import org.chromium.device.gamepad.GamepadList;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.DeviceInput;
import org.chromium.ui.base.UiAndroidFeatureList;
import org.chromium.ui.util.KeyEventUtils;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;

/** Implements app-level keyboard shortcuts for ChromeTabbedActivity and DocumentActivity. */
public class KeyboardShortcuts {

    private static final int[] SELECT_TAB_ACTION_IDS = {
        R.id.select_tab_0,
        R.id.select_tab_1,
        R.id.select_tab_2,
        R.id.select_tab_3,
        R.id.select_tab_4,
        R.id.select_tab_5,
        R.id.select_tab_6,
        R.id.select_tab_7,
    };

    private static final LinkedHashMap<Integer, KeyboardShortcutDefinition>
            KEYBOARD_SHORTCUT_DEFINITION_MAP = new LinkedHashMap<>();
    private static final HashMap<Integer, Integer> KEYBOARD_SHORTCUT_SEMANTIC_MAP = new HashMap<>();

    private KeyboardShortcuts() {}

    // KeyboardShortcutsSemanticMeaning defined in
    // tools/metrics/histograms/metadata/accessibility/enums.xml.
    // Changing this also requires creating a new histogram: See
    // https://chromium.googlesource.com/chromium/src/+/HEAD/tools/metrics/histograms/README.md#revising.
    // LINT.IfChange(KeyboardShortcutsSemanticMeaning)
    @IntDef({
        KeyboardShortcutsSemanticMeaning.UNKNOWN,
        KeyboardShortcutsSemanticMeaning.OPEN_RECENTLY_CLOSED_TAB,
        KeyboardShortcutsSemanticMeaning.OPEN_NEW_TAB,
        KeyboardShortcutsSemanticMeaning.OPEN_NEW_TAB_INCOGNITO,
        KeyboardShortcutsSemanticMeaning.OPEN_NEW_WINDOW,
        KeyboardShortcutsSemanticMeaning.OPEN_NEW_WINDOW_INCOGNITO,
        KeyboardShortcutsSemanticMeaning.RELOAD_TAB,
        KeyboardShortcutsSemanticMeaning.RELOAD_TAB_BYPASSING_CACHE,
        KeyboardShortcutsSemanticMeaning.MOVE_TO_TAB_LEFT,
        KeyboardShortcutsSemanticMeaning.MOVE_TO_TAB_RIGHT,
        KeyboardShortcutsSemanticMeaning.MOVE_TO_SPECIFIC_TAB,
        KeyboardShortcutsSemanticMeaning.MOVE_TO_LAST_TAB,
        // KeyboardShortcutsSemanticMeaning.TAB_SEARCH,
        KeyboardShortcutsSemanticMeaning.TAB_SEARCH_SIDE_UI,
        KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_TOGGLE_MULTITASK_MENU,
        KeyboardShortcutsSemanticMeaning.CLOSE_TAB,
        KeyboardShortcutsSemanticMeaning.CLOSE_WINDOW,
        KeyboardShortcutsSemanticMeaning.QUIT_CHROME,
        KeyboardShortcutsSemanticMeaning.JUMP_TO_OMNIBOX,
        KeyboardShortcutsSemanticMeaning.JUMP_TO_SEARCH,
        KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_WEB_CONTENTS_PANE,
        KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_SCROLL_DOWN,
        KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_SCROLL_UP,
        KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_TOOLBAR,
        KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_BOOKMARKS,
        KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_SWITCH_ROW_OF_TOP_ELEMENTS,
        KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_SWITCH_ROW_OF_TOP_ELEMENTS_REVERSE,
        KeyboardShortcutsSemanticMeaning.FOCUSED_TAB_STRIP_ITEM_OPEN_CONTEXT_MENU,
        KeyboardShortcutsSemanticMeaning.FOCUSED_TAB_STRIP_ITEM_REORDER_LEFT,
        KeyboardShortcutsSemanticMeaning.FOCUSED_TAB_STRIP_ITEM_REORDER_RIGHT,
        KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_CURRENT_OPEN_TAB_REORDER_LEFT,
        KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_CURRENT_OPEN_TAB_REORDER_RIGHT,
        KeyboardShortcutsSemanticMeaning.TOGGLE_CARET_BROWSING,
        KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_FOCUS_ON_INACTIVE_DIALOGS,
        KeyboardShortcutsSemanticMeaning.OPEN_BOOKMARKS,
        KeyboardShortcutsSemanticMeaning.BOOKMARK_PAGE,
        KeyboardShortcutsSemanticMeaning.BOOKMARK_ALL_TABS,
        KeyboardShortcutsSemanticMeaning.TOGGLE_BOOKMARK_BAR,
        KeyboardShortcutsSemanticMeaning.TOGGLE_IMMERSIVE,
        KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_EXIT_IMMERSIVE,
        KeyboardShortcutsSemanticMeaning.DEV_TOOLS,
        KeyboardShortcutsSemanticMeaning.DEV_TOOLS_CONSOLE,
        KeyboardShortcutsSemanticMeaning.DEV_TOOLS_INSPECT,
        KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_DEV_TOOLS_TOGGLE,
        KeyboardShortcutsSemanticMeaning.VIEW_SOURCE,
        KeyboardShortcutsSemanticMeaning.TASK_MANAGER,
        KeyboardShortcutsSemanticMeaning.SAVE_PAGE,
        KeyboardShortcutsSemanticMeaning.SHOW_DOWNLOADS,
        KeyboardShortcutsSemanticMeaning.OPEN_HISTORY,
        KeyboardShortcutsSemanticMeaning.HISTORY_GO_BACK,
        KeyboardShortcutsSemanticMeaning.HISTORY_GO_FORWARD,
        KeyboardShortcutsSemanticMeaning.CLEAR_BROWSING_DATA,
        KeyboardShortcutsSemanticMeaning.PRINT,
        KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_BASIC_PRINT,
        KeyboardShortcutsSemanticMeaning.ZOOM_IN,
        KeyboardShortcutsSemanticMeaning.ZOOM_OUT,
        KeyboardShortcutsSemanticMeaning.ZOOM_RESET,
        KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_AVATAR_MENU,
        KeyboardShortcutsSemanticMeaning.FEEDBACK_FORM,
        KeyboardShortcutsSemanticMeaning.FIND_IN_PAGE,
        KeyboardShortcutsSemanticMeaning.OPEN_HOME_PAGE,
        KeyboardShortcutsSemanticMeaning.OPEN_HELP,
        KeyboardShortcutsSemanticMeaning.OPEN_MENU,
        KeyboardShortcutsSemanticMeaning.CUSTOM_EXTENSION_SHORTCUT,
        KeyboardShortcutsSemanticMeaning.TOGGLE_MULTISELECT,
        // KeyboardShortcutsSemanticMeaning.ZOOM_IN_LEGACY,
        // KeyboardShortcutsSemanticMeaning.ZOOM_OUT_LEGACY,
        KeyboardShortcutsSemanticMeaning.FOCUS_APP_MENU_BUTTON,
        KeyboardShortcutsSemanticMeaning.OPEN_FILE,
        KeyboardShortcutsSemanticMeaning.TOGGLE_VERTICAL_TABS_COLLAPSE
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface KeyboardShortcutsSemanticMeaning {
        // TODO(crbug.com/402775002): Implement more of these!
        // Unrecognized key combination.
        int UNKNOWN = 0;

        // Tab/window creation.
        int OPEN_RECENTLY_CLOSED_TAB = 1;
        int OPEN_NEW_TAB = 2;
        int OPEN_NEW_TAB_INCOGNITO = 3;
        int OPEN_NEW_WINDOW = 4;
        int OPEN_NEW_WINDOW_INCOGNITO = 5;

        // Tab control.
        int RELOAD_TAB = 6;
        int RELOAD_TAB_BYPASSING_CACHE = 7;
        int MOVE_TO_TAB_LEFT = 8;
        int MOVE_TO_TAB_RIGHT = 9;
        int MOVE_TO_SPECIFIC_TAB = 10;
        int MOVE_TO_LAST_TAB = 11;
        // Tab search in Hub UI (deprecated in favor of TAB_SEARCH_SIDE_UI).
        // int TAB_SEARCH = 12;
        int NOT_IMPLEMENTED_TOGGLE_MULTITASK_MENU = 13;

        // Closing.
        int CLOSE_TAB = 14;
        int CLOSE_WINDOW = 15;
        int QUIT_CHROME = 16;

        // Navigation controls.
        int JUMP_TO_OMNIBOX = 17;
        int JUMP_TO_SEARCH = 18;
        int KEYBOARD_FOCUS_WEB_CONTENTS_PANE = 19;
        int NOT_IMPLEMENTED_SCROLL_DOWN = 20;
        int NOT_IMPLEMENTED_SCROLL_UP = 21;

        // Top controls.
        int KEYBOARD_FOCUS_TOOLBAR = 22;
        int KEYBOARD_FOCUS_BOOKMARKS = 23;
        int KEYBOARD_FOCUS_SWITCH_ROW_OF_TOP_ELEMENTS = 24;
        int FOCUSED_TAB_STRIP_ITEM_OPEN_CONTEXT_MENU = 25;
        int FOCUSED_TAB_STRIP_ITEM_REORDER_LEFT = 26;
        int FOCUSED_TAB_STRIP_ITEM_REORDER_RIGHT = 27;
        int NOT_IMPLEMENTED_CURRENT_OPEN_TAB_REORDER_LEFT = 28;
        int NOT_IMPLEMENTED_CURRENT_OPEN_TAB_REORDER_RIGHT = 29;

        // Accessibility.
        int TOGGLE_CARET_BROWSING = 30;
        int NOT_IMPLEMENTED_FOCUS_ON_INACTIVE_DIALOGS = 31;

        // Bookmarks.
        int OPEN_BOOKMARKS = 32;
        int BOOKMARK_PAGE = 33;
        int BOOKMARK_ALL_TABS = 34;
        int TOGGLE_BOOKMARK_BAR = 35;

        // Fullscreen.
        int TOGGLE_IMMERSIVE = 36;
        int NOT_IMPLEMENTED_EXIT_IMMERSIVE = 37;

        // Developer tools.
        int DEV_TOOLS = 38;
        int DEV_TOOLS_CONSOLE = 39;
        int DEV_TOOLS_INSPECT = 40;
        int NOT_IMPLEMENTED_DEV_TOOLS_TOGGLE = 41;
        int VIEW_SOURCE = 42;
        int TASK_MANAGER = 43;

        // Downloads.
        int SAVE_PAGE = 44;
        int SHOW_DOWNLOADS = 45;

        // History.
        int OPEN_HISTORY = 46;
        int HISTORY_GO_BACK = 47;
        int HISTORY_GO_FORWARD = 48;
        int CLEAR_BROWSING_DATA = 49;

        // Print.
        int PRINT = 50;
        int NOT_IMPLEMENTED_BASIC_PRINT = 51;

        // Zoom controls.
        int ZOOM_IN = 52;
        int ZOOM_OUT = 53;
        int ZOOM_RESET = 54;

        // Misc.
        int NOT_IMPLEMENTED_AVATAR_MENU = 55;
        int FEEDBACK_FORM = 56;
        int FIND_IN_PAGE = 57;
        int OPEN_HOME_PAGE = 58;
        int OPEN_HELP = 59;
        int OPEN_MENU = 60;

        // Custom keyboard shortcut used by extensions.
        // This enum isn't precisely a single semantic meaning, but we want to report metrics.
        int CUSTOM_EXTENSION_SHORTCUT = 61;

        // Tab strip shortcuts.
        int TOGGLE_MULTISELECT = 62;

        // Visual (Legacy) zoom controls.
        // int ZOOM_IN_LEGACY = 63;
        // int ZOOM_OUT_LEGACY = 64;

        // App menu button keyboard shortcut.
        int FOCUS_APP_MENU_BUTTON = 65;

        // Tab search start anchored side UI.
        int TAB_SEARCH_SIDE_UI = 66;

        // Top controls switch row reverse.
        int KEYBOARD_FOCUS_SWITCH_ROW_OF_TOP_ELEMENTS_REVERSE = 67;

        // Open file shortcut.
        int OPEN_FILE = 68;

        // Toggle vertical tabs collapse state.
        int TOGGLE_VERTICAL_TABS_COLLAPSE = 69;

        // Number of entries.
        int NUM_ENTRIES = 70;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/accessibility/enums.xml:KeyboardShortcutsSemanticMeaning, //tools/metrics/histograms/metadata/accessibility/histograms.xml:KeyboardShortcutsSemanticMeaning)

    private static @KeyboardShortcutsSemanticMeaning int getKeyboardSemanticMeaning(
            KeyEvent event) {
        int keyCodeAndMeta = event.getKeyCode() | KeyboardUtils.getMetaState(event);
        if (KEYBOARD_SHORTCUT_SEMANTIC_MAP.containsKey(keyCodeAndMeta)) {
            return KEYBOARD_SHORTCUT_SEMANTIC_MAP.get(keyCodeAndMeta);
        }

        return KeyboardShortcutsSemanticMeaning.UNKNOWN;
    }

    private static void recordKeyboardShortcutUma(
            @KeyboardShortcutsSemanticMeaning int semanticMeaning) {
        RecordHistogram.recordEnumeratedHistogram(
                AccessibilityState.isKnownScreenReaderEnabled()
                        ? "Accessibility.Android.KeyboardShortcut.ScreenReaderRunning8"
                        : "Accessibility.Android.KeyboardShortcut.NoScreenReader8",
                semanticMeaning,
                KeyboardShortcutsSemanticMeaning.NUM_ENTRIES);
    }

    /**
     * {@code KeyCombo} defines the structure for representing a single combination (keycode +
     * modifier) for a keyboard shortcut.
     */
    @NullMarked
    private static class KeyCombo {
        final int mKeyCode;
        final int mModifier;
        final int mMetaStateAndKeyCode;

        /**
         * Constructs a new {@link KeyCombo} object.
         *
         * @param keyCode An integer representing the key code of the primary key that triggers the
         *     shortcut (e.g. "KeyEvent.KEYCODE_K", "KeyEvent.KEYCODE_F5", etc.)
         * @param modifier An integer representing the modifier keys (e.g., Ctrl, Shift, Alt) held
         *     down in combination with the keycode.
         */
        private KeyCombo(int keyCode, int modifier) {
            mKeyCode = keyCode;
            mModifier = modifier;
            mMetaStateAndKeyCode = (getMetaState(modifier) | keyCode);
        }

        private int getMetaState(int modifier) {
            int metaState = 0;
            if ((modifier & KeyEvent.META_CTRL_ON) != 0) {
                metaState |= CTRL;
            }
            if ((modifier & KeyEvent.META_ALT_ON) != 0) {
                metaState |= ALT;
            }
            if ((modifier & KeyEvent.META_SHIFT_ON) != 0) {
                metaState |= SHIFT;
            }
            return metaState;
        }
    }

    /**
     * {@link KeyboardShortcutDefinition} defines the structure for representing information about a
     * single keyboard shortcut. This class is intended to hold details such as the trigger key
     * combination, the action performed by the shortcut, and potentially a docstring and category
     * for organization.
     *
     * <p>Instances of this class are typically used to store and manage the definitions of
     * available keyboard shortcuts for ChromeTabbedActivity and DocumentActivity.
     */
    @NullMarked
    private static class KeyboardShortcutDefinition {

        private final KeyCombo mPrimaryShortcut;
        private final @StringRes int mResId;
        private final @StringRes int mGroupId;

        /**
         * Constructs a new {@link KeyboardShortcutDefinition} object.
         *
         * @param semanticMeaning An integer representing the meaning or purpose of the shortcut.
         * @param primaryShortcut A KeyCombo object that contains the keycode and modifier for the
         *     shortcut. This shortcut will be added to the semantic map and the keyboard shortcut
         *     helper window.
         * @param resId An integer representing the @StringRes docstring for the shortcut.
         * @param groupId An integer representing the @StringRes docstring describing the shortcut
         *     group and associated header for the shortcut (e.g. "Developer shortcuts, Navigation
         *     shortcuts, etc.").
         * @param alternateShortcuts An array of KeyCombo objects that contain alternative keycode
         *     and modifier combinations for the shortcut. These will be added to the semantic map
         *     but will not be displayed in the keyboard shortcut helper window.
         */
        private KeyboardShortcutDefinition(
                @KeyboardShortcutsSemanticMeaning int semanticMeaning,
                KeyCombo primaryShortcut,
                @StringRes int resId,
                @StringRes int groupId,
                KeyCombo[] alternateShortcuts) {
            mPrimaryShortcut = primaryShortcut;
            mResId = resId;
            mGroupId = groupId;

            KEYBOARD_SHORTCUT_DEFINITION_MAP.put(primaryShortcut.mMetaStateAndKeyCode, this);
            KEYBOARD_SHORTCUT_SEMANTIC_MAP.put(
                    primaryShortcut.mMetaStateAndKeyCode, semanticMeaning);

            // Add alternate combinations to the semantic map, but not to the shortcut helper.
            for (var alternateShortcut : alternateShortcuts) {
                KEYBOARD_SHORTCUT_SEMANTIC_MAP.put(
                        alternateShortcut.mMetaStateAndKeyCode, semanticMeaning);
            }
        }

        /**
         * Build a new instance with no alternate key combinations.
         *
         * @param semanticMeaning An integer representing the meaning or purpose of the shortcut.
         * @param primaryShortcut A KeyCombo object that contains the keycode and modifier for the
         *     shortcut.
         * @param resId An integer representing the @StringRes docstring for the shortcut.
         * @param groupId An integer representing the shortcut group and associated header for the
         *     shortcut (e.g. "Developer shortcuts, Navigation shortcuts, etc.").
         */
        KeyboardShortcutDefinition(
                @KeyboardShortcutsSemanticMeaning int semanticMeaning,
                KeyCombo primaryShortcut,
                @StringRes int resId,
                @StringRes int groupId) {
            this(
                    semanticMeaning,
                    primaryShortcut,
                    resId,
                    groupId,
                    /* alternateShortcuts= */ new KeyCombo[] {});
        }

        /**
         * Build a new instance with no alternate key combinations and null integer values for resId
         * and groupId.
         *
         * @param semanticMeaning An integer representing the meaning or purpose of the shortcut.
         * @param primaryShortcut A KeyCombo object that contains the keycode and modifier for the
         *     shortcut.
         */
        KeyboardShortcutDefinition(
                @KeyboardShortcutsSemanticMeaning int semanticMeaning, KeyCombo primaryShortcut) {
            this(
                    semanticMeaning,
                    primaryShortcut,
                    /* resId= */ Resources.ID_NULL,
                    /* groupId= */ Resources.ID_NULL);
        }
    }

    // Adds all shortcuts to KEYBOARD_SHORTCUT_DEFINITION_MAP to be referenced by
    // createShortcutGroup() and KEYBOARD_SHORTCUT_SEMANTIC_MAP to be referenced by onKeyDown().
    // LINT.IfChange(KeyboardShortcutsHelperDefinitions)
    static {
        // Tab control shortcuts (keyboard_shortcut_tab_group_header).
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.OPEN_NEW_WINDOW,
                new KeyCombo(KeyEvent.KEYCODE_N, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_open_new_window,
                R.string.keyboard_shortcut_tab_group_header);
        // TODO(crbug.com/402775002): Change fn signature to allow (Alt + F then X) or
        // Command+Q
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.CLOSE_WINDOW,
                new KeyCombo(KeyEvent.KEYCODE_W, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                R.string.keyboard_shortcut_close_window,
                R.string.keyboard_shortcut_tab_group_header,
                new KeyCombo[] {new KeyCombo(KeyEvent.KEYCODE_F4, KeyEvent.META_ALT_ON)});
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.QUIT_CHROME,
                new KeyCombo(KeyEvent.KEYCODE_Q, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_quit_chrome,
                R.string.keyboard_shortcut_tab_group_header);

        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.OPEN_NEW_TAB,
                new KeyCombo(KeyEvent.KEYCODE_T, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_open_new_tab,
                R.string.keyboard_shortcut_tab_group_header);
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.OPEN_RECENTLY_CLOSED_TAB,
                new KeyCombo(KeyEvent.KEYCODE_T, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                R.string.keyboard_shortcut_reopen_new_tab,
                R.string.keyboard_shortcut_tab_group_header);
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            new KeyboardShortcutDefinition(
                    KeyboardShortcutsSemanticMeaning.OPEN_NEW_WINDOW_INCOGNITO,
                    new KeyCombo(
                            KeyEvent.KEYCODE_N, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                    R.string.keyboard_shortcut_new_incognito_window,
                    R.string.keyboard_shortcut_tab_group_header);
        } else {
            new KeyboardShortcutDefinition(
                    KeyboardShortcutsSemanticMeaning.OPEN_NEW_TAB_INCOGNITO,
                    new KeyCombo(
                            KeyEvent.KEYCODE_N, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                    R.string.keyboard_shortcut_new_incognito_tab,
                    R.string.keyboard_shortcut_tab_group_header);
        }

        // Reload tabs.
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.RELOAD_TAB,
                new KeyCombo(KeyEvent.KEYCODE_R, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_reload_page,
                R.string.keyboard_shortcut_tab_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_F5, NO_MODIFIER),
                    new KeyCombo(KeyEvent.KEYCODE_REFRESH, NO_MODIFIER)
                });
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.RELOAD_TAB_BYPASSING_CACHE,
                new KeyCombo(KeyEvent.KEYCODE_R, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                R.string.keyboard_shortcut_reload_no_cache,
                R.string.keyboard_shortcut_tab_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_F5, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_F5, KeyEvent.META_SHIFT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_REFRESH, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_REFRESH, KeyEvent.META_SHIFT_ON)
                });

        // Close tabs.
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.CLOSE_TAB,
                new KeyCombo(KeyEvent.KEYCODE_W, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_close_tab,
                R.string.keyboard_shortcut_tab_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_F4, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_BUTTON_B, NO_MODIFIER),
                });

        // Tab search start anchored side UI is opened with Ctrl+Shift+A or Alt+Shift+A.
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.TAB_SEARCH_SIDE_UI,
                new KeyCombo(KeyEvent.KEYCODE_A, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                R.string.keyboard_shortcut_tab_search,
                R.string.keyboard_shortcut_tab_group_header,
                new KeyCombo[] {
                    new KeyCombo(
                            KeyEvent.KEYCODE_A, (KeyEvent.META_ALT_ON | KeyEvent.META_SHIFT_ON)),
                });
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.TOGGLE_VERTICAL_TABS_COLLAPSE,
                new KeyCombo(KeyEvent.KEYCODE_L, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));

        // Navigation shortcuts (keyboard_shortcut_tab_navigation_group_header).
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.MOVE_TO_TAB_RIGHT,
                new KeyCombo(KeyEvent.KEYCODE_TAB, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_next_tab,
                R.string.keyboard_shortcut_tab_navigation_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_PAGE_DOWN, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_BUTTON_R1, NO_MODIFIER)
                });
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.MOVE_TO_TAB_LEFT,
                new KeyCombo(
                        KeyEvent.KEYCODE_TAB, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                R.string.keyboard_shortcut_prev_tab,
                R.string.keyboard_shortcut_tab_navigation_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_PAGE_UP, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_BUTTON_L1, NO_MODIFIER)
                });

        // Move to specific tab (1-8)
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.MOVE_TO_SPECIFIC_TAB,
                new KeyCombo(KeyEvent.KEYCODE_1, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_specific_tab,
                R.string.keyboard_shortcut_tab_navigation_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_2, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_3, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_4, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_5, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_6, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_7, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_8, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_1, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_2, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_3, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_4, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_5, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_6, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_7, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_8, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_1, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_2, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_3, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_4, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_5, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_6, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_7, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_8, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_1, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_2, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_3, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_4, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_5, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_6, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_7, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_8, KeyEvent.META_ALT_ON),
                });

        // Move to last tab.
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.MOVE_TO_LAST_TAB,
                new KeyCombo(KeyEvent.KEYCODE_9, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_last_tab,
                R.string.keyboard_shortcut_tab_navigation_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_9, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_9, KeyEvent.META_CTRL_ON),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_9, KeyEvent.META_ALT_ON),
                });

        // Chrome feature shortcuts (keyboard_shortcut_chrome_feature_group_header).
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.JUMP_TO_OMNIBOX,
                new KeyCombo(KeyEvent.KEYCODE_L, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_address_bar,
                R.string.keyboard_shortcut_chrome_feature_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_D, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_BUTTON_X, NO_MODIFIER)
                });
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.JUMP_TO_SEARCH,
                new KeyCombo(KeyEvent.KEYCODE_E, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_search,
                R.string.keyboard_shortcut_chrome_feature_group_header,
                new KeyCombo[] {new KeyCombo(KeyEvent.KEYCODE_K, KeyEvent.META_CTRL_ON)});
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.FIND_IN_PAGE,
                new KeyCombo(KeyEvent.KEYCODE_F, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_find_bar,
                R.string.keyboard_shortcut_chrome_feature_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_G, KeyEvent.META_CTRL_ON),
                    new KeyCombo(
                            KeyEvent.KEYCODE_G, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                    new KeyCombo(KeyEvent.KEYCODE_F3, NO_MODIFIER),
                    new KeyCombo(KeyEvent.KEYCODE_F3, KeyEvent.META_SHIFT_ON)
                });
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.OPEN_MENU,
                new KeyCombo(KeyEvent.KEYCODE_E, KeyEvent.META_ALT_ON),
                R.string.keyboard_shortcut_open_menu,
                R.string.keyboard_shortcut_chrome_feature_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_F, KeyEvent.META_ALT_ON),
                    new KeyCombo(KeyEvent.KEYCODE_BUTTON_Y, NO_MODIFIER)
                });
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.FEEDBACK_FORM,
                new KeyCombo(KeyEvent.KEYCODE_I, KeyEvent.META_ALT_ON | KeyEvent.META_SHIFT_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.SHOW_DOWNLOADS,
                new KeyCombo(KeyEvent.KEYCODE_J, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_show_downloads,
                R.string.keyboard_shortcut_chrome_feature_group_header);
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.TOGGLE_CARET_BROWSING,
                new KeyCombo(KeyEvent.KEYCODE_F7, NO_MODIFIER),
                R.string.keyboard_shortcut_toggle_caret_browsing,
                R.string.keyboard_shortcut_chrome_feature_group_header);
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.TOGGLE_IMMERSIVE,
                new KeyCombo(KeyEvent.KEYCODE_F11, NO_MODIFIER));

        // History shortcuts
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.OPEN_HISTORY,
                new KeyCombo(KeyEvent.KEYCODE_H, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_history_manager,
                R.string.keyboard_shortcut_chrome_feature_group_header);
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.HISTORY_GO_BACK,
                new KeyCombo(KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.META_ALT_ON),
                R.string.keyboard_shortcut_history_go_back,
                R.string.keyboard_shortcut_chrome_feature_group_header);
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.HISTORY_GO_FORWARD,
                new KeyCombo(KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.META_ALT_ON),
                R.string.keyboard_shortcut_history_go_forward,
                R.string.keyboard_shortcut_chrome_feature_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_FORWARD, NO_MODIFIER),
                    new KeyCombo(KeyEvent.KEYCODE_BUTTON_START, NO_MODIFIER)
                });
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.CLEAR_BROWSING_DATA,
                new KeyCombo(
                        KeyEvent.KEYCODE_DEL, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                R.string.keyboard_shortcut_clear_browsing_data,
                R.string.keyboard_shortcut_chrome_feature_group_header,
                new KeyCombo[] {
                    new KeyCombo(
                            KeyEvent.KEYCODE_FORWARD_DEL,
                            (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON))
                });

        // Top controls.
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_TOOLBAR,
                new KeyCombo(KeyEvent.KEYCODE_T, KeyEvent.META_ALT_ON | KeyEvent.META_SHIFT_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_BOOKMARKS,
                new KeyCombo(KeyEvent.KEYCODE_B, KeyEvent.META_ALT_ON | KeyEvent.META_SHIFT_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_SWITCH_ROW_OF_TOP_ELEMENTS,
                new KeyCombo(KeyEvent.KEYCODE_F6, NO_MODIFIER));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_SWITCH_ROW_OF_TOP_ELEMENTS_REVERSE,
                new KeyCombo(KeyEvent.KEYCODE_F6, KeyEvent.META_SHIFT_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_WEB_CONTENTS_PANE,
                new KeyCombo(KeyEvent.KEYCODE_F6, KeyEvent.META_CTRL_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.FOCUSED_TAB_STRIP_ITEM_OPEN_CONTEXT_MENU,
                new KeyCombo(KeyEvent.KEYCODE_F10, KeyEvent.META_SHIFT_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.FOCUSED_TAB_STRIP_ITEM_REORDER_LEFT,
                new KeyCombo(KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.META_CTRL_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.FOCUSED_TAB_STRIP_ITEM_REORDER_RIGHT,
                new KeyCombo(KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.META_CTRL_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.FOCUS_APP_MENU_BUTTON,
                new KeyCombo(KeyEvent.KEYCODE_F10, NO_MODIFIER));

        // Bookmark shortcuts.
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.TOGGLE_BOOKMARK_BAR,
                new KeyCombo(KeyEvent.KEYCODE_B, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON),
                /* resId= */ Resources.ID_NULL, // Purposefully setting to null
                // so that the shortcut is not shown in the helper unless the user has enabled it.
                /* groupId= */ Resources.ID_NULL);
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.BOOKMARK_PAGE,
                new KeyCombo(KeyEvent.KEYCODE_D, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_bookmark_page,
                R.string.keyboard_shortcut_chrome_feature_group_header);
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.OPEN_BOOKMARKS,
                new KeyCombo(KeyEvent.KEYCODE_O, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                R.string.keyboard_shortcut_bookmark_manager,
                R.string.keyboard_shortcut_chrome_feature_group_header);

        // Developer tools.
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.VIEW_SOURCE,
                new KeyCombo(KeyEvent.KEYCODE_U, KeyEvent.META_CTRL_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.DEV_TOOLS,
                new KeyCombo(KeyEvent.KEYCODE_I, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.DEV_TOOLS_CONSOLE,
                new KeyCombo(KeyEvent.KEYCODE_J, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.DEV_TOOLS_INSPECT,
                new KeyCombo(KeyEvent.KEYCODE_C, (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.TASK_MANAGER,
                new KeyCombo(KeyEvent.KEYCODE_ESCAPE, KeyEvent.META_CTRL_ON));

        // Webpage shortcuts (keyboard_shortcut_webpage_group_header).
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.PRINT,
                new KeyCombo(KeyEvent.KEYCODE_P, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_print_page,
                R.string.keyboard_shortcut_webpage_group_header);
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.SAVE_PAGE,
                new KeyCombo(KeyEvent.KEYCODE_S, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_save_page,
                R.string.keyboard_shortcut_webpage_group_header);
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.ZOOM_IN,
                new KeyCombo(KeyEvent.KEYCODE_PLUS, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_zoom_in,
                R.string.keyboard_shortcut_webpage_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_ZOOM_IN, NO_MODIFIER),
                    new KeyCombo(KeyEvent.KEYCODE_EQUALS, KeyEvent.META_CTRL_ON),
                    new KeyCombo(
                            KeyEvent.KEYCODE_PLUS,
                            (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                    new KeyCombo(
                            KeyEvent.KEYCODE_EQUALS,
                            (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_ADD, KeyEvent.META_CTRL_ON)
                });
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.ZOOM_OUT,
                new KeyCombo(KeyEvent.KEYCODE_MINUS, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_zoom_out,
                R.string.keyboard_shortcut_webpage_group_header,
                new KeyCombo[] {
                    new KeyCombo(KeyEvent.KEYCODE_ZOOM_OUT, NO_MODIFIER),
                    new KeyCombo(
                            KeyEvent.KEYCODE_MINUS,
                            (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON)),
                    new KeyCombo(KeyEvent.KEYCODE_NUMPAD_SUBTRACT, KeyEvent.META_CTRL_ON)
                });
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.ZOOM_RESET,
                new KeyCombo(KeyEvent.KEYCODE_0, KeyEvent.META_CTRL_ON),
                R.string.keyboard_shortcut_reset_zoom,
                R.string.keyboard_shortcut_webpage_group_header);
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.OPEN_HELP,
                new KeyCombo(KeyEvent.KEYCODE_F1, NO_MODIFIER),
                R.string.keyboard_shortcut_help_center,
                R.string.keyboard_shortcut_webpage_group_header,
                new KeyCombo[] {
                    new KeyCombo(
                            KeyEvent.KEYCODE_SLASH,
                            (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON))
                });

        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.TOGGLE_MULTISELECT,
                new KeyCombo(KeyEvent.KEYCODE_H, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON),
                R.string.keyboard_shortcut_toggle_multiselect,
                R.string.keyboard_shortcut_tab_navigation_group_header);

        // Unimplemented shortcuts.
        // TODO(crbug.com/402775002): Figure out what shortcut does TOGGLE_MULTITASK_MENU.
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_SCROLL_DOWN,
                new KeyCombo(KeyEvent.KEYCODE_SPACE, NO_MODIFIER));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_SCROLL_UP,
                new KeyCombo(KeyEvent.KEYCODE_SPACE, KeyEvent.META_SHIFT_ON));
        // TODO(crbug.com/402775002): Change fn signature to allow CTRL+SHIFT+FN+UpArrow.
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_CURRENT_OPEN_TAB_REORDER_LEFT,
                new KeyCombo(
                        KeyEvent.KEYCODE_PAGE_UP, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
        // TODO(crbug.com/402775002): Change fn signature to allow CTRL+SHIFT+FN+DownArrow.
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_CURRENT_OPEN_TAB_REORDER_RIGHT,
                new KeyCombo(
                        KeyEvent.KEYCODE_PAGE_DOWN,
                        KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.BOOKMARK_ALL_TABS,
                new KeyCombo(KeyEvent.KEYCODE_D, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_DEV_TOOLS_TOGGLE,
                new KeyCombo(KeyEvent.KEYCODE_F12, NO_MODIFIER));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_BASIC_PRINT,
                new KeyCombo(KeyEvent.KEYCODE_P, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.NOT_IMPLEMENTED_AVATAR_MENU,
                new KeyCombo(KeyEvent.KEYCODE_M, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.OPEN_HOME_PAGE,
                new KeyCombo(KeyEvent.KEYCODE_HOME, KeyEvent.META_ALT_ON));
        new KeyboardShortcutDefinition(
                KeyboardShortcutsSemanticMeaning.OPEN_FILE,
                new KeyCombo(KeyEvent.KEYCODE_O, KeyEvent.META_CTRL_ON));
    }

    // LINT.ThenChange(:KeyboardShortcutsHelperUnified)

    /**
     * This should be called from the Activity's dispatchKeyEvent() to handle keyboard shortcuts.
     *
     * <p>Note: dispatchKeyEvent() is called before the active view or web page gets a chance to
     * handle the key event. So the keys handled here cannot be overridden by any view or web page.
     *
     * @param event The KeyEvent to handle.
     * @param uiInitialized Whether the UI has been initialized. If this is false, most keys will
     *     not be handled.
     * @param fullscreenManager Manages fullscreen state.
     * @param menuOrKeyboardActionController Controls keyboard actions.
     * @param context The android context.
     * @return True if the event was handled. False if the event was ignored. Null if the event
     *     should be handled by the activity's parent class.
     */
    public static Boolean dispatchKeyEvent(
            KeyEvent event,
            boolean uiInitialized,
            FullscreenManager fullscreenManager,
            MenuOrKeyboardActionController menuOrKeyboardActionController,
            Context context) {
        int keyCode = event.getKeyCode();
        if (!uiInitialized) {
            if (keyCode == KeyEvent.KEYCODE_SEARCH || keyCode == KeyEvent.KEYCODE_MENU) {
                return true;
            }
            return null;
        }

        if (KeyEvent.isGamepadButton(keyCode)) {
            if (GamepadList.isGamepadAPIActive()) {
                return null;
            }
        }

        switch (keyCode) {
            case KeyEvent.KEYCODE_SEARCH:
                if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) {
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.focus_url_bar, false);
                }
                // Always consume the SEARCH key events to prevent android from showing
                // the default app search UI, which locks up Chrome.
                return true;
            case KeyEvent.KEYCODE_MENU:
                if (ContentFeatureMap.isEnabled(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)) {
                    break;
                }
                if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) {
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.show_menu, false);
                }
                return true;
            case KeyEvent.KEYCODE_ESCAPE:
                if (UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()) {
                    break;
                }
                if (event.getAction() != KeyEvent.ACTION_DOWN || event.getRepeatCount() != 0) {
                    break;
                }

                if (KeyboardUtils.getMetaState(event) == 0) {
                    if (menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.esc_key, false)) {
                        return true;
                    }
                }

                break;
            case KeyEvent.KEYCODE_TAB:
            case KeyEvent.KEYCODE_PAGE_DOWN:
            case KeyEvent.KEYCODE_PAGE_UP:
                if (UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()) {
                    break;
                }
            // fall through
            case KeyEvent.KEYCODE_BUTTON_R1:
            case KeyEvent.KEYCODE_BUTTON_L1:
                @KeyboardShortcutsSemanticMeaning int meaning = getKeyboardSemanticMeaning(event);

                if (meaning != KeyboardShortcutsSemanticMeaning.MOVE_TO_TAB_RIGHT
                        && meaning != KeyboardShortcutsSemanticMeaning.MOVE_TO_TAB_LEFT) {
                    break;
                }

                if (event.getAction() != KeyEvent.ACTION_DOWN || event.getRepeatCount() != 0) {
                    return true;
                }

                if (meaning == KeyboardShortcutsSemanticMeaning.MOVE_TO_TAB_RIGHT) {
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.select_next_tab, false);
                } else {
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.select_previous_tab, false);
                }

                return true;
            case KeyEvent.KEYCODE_TV:
            case KeyEvent.KEYCODE_GUIDE:
            case KeyEvent.KEYCODE_DVR:
            case KeyEvent.KEYCODE_AVR_INPUT:
            case KeyEvent.KEYCODE_AVR_POWER:
            case KeyEvent.KEYCODE_STB_INPUT:
            case KeyEvent.KEYCODE_STB_POWER:
            case KeyEvent.KEYCODE_TV_INPUT:
            case KeyEvent.KEYCODE_TV_POWER:
            case KeyEvent.KEYCODE_WINDOW:
                // Do not consume the AV device-related keys so that the system will take
                // an appropriate action, such as switching to TV mode.
                return false;
            case KeyEvent.KEYCODE_F1:
                // Do not consume F1 from non-alphabetic hardware buttons (e.g. physical side
                // buttons mapped to KEYCODE_F1) so the system can handle actions like screenshots.
                if (!KeyEventUtils.isFromAlphabeticKeyboard(event)) {
                    return false;
                }
                break;
            case KeyEvent.KEYCODE_F11:
                // Instead of immediately consuming F11, let it fall through to the webpage for
                // these cases.
                if (UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()
                        || !ChromeFeatureList.sAndroidZoomImmersive.isEnabled()
                        || fullscreenManager == null
                        || !fullscreenManager.getPersistentFullscreenMode()
                        || KeyboardUtils.getMetaState(event) != NO_MODIFIER) {
                    break;
                }

                // Safeguard: Only fire the toggle on first key-down.
                if (event.getAction() != KeyEvent.ACTION_DOWN || event.getRepeatCount() != 0) {
                    return true;
                }
                if (menuOrKeyboardActionController.onMenuOrKeyboardAction(
                        R.id.fullscreen_button, /* fromMenu= */ false)) {
                    recordKeyboardShortcutUma(KeyboardShortcutsSemanticMeaning.TOGGLE_IMMERSIVE);
                    return true;
                }
                break;
        }

        return null;
    }

    /**
     * This method should be called when overriding from {@link
     * android.app.Activity#onProvideKeyboardShortcuts(List, android.view.Menu, int)} in an
     * activity. It will return a list of the possible shortcuts. If someone adds a shortcut they
     * also need to add an explanation in the appropriate group in this method so the user can see
     * it when this method is called.
     *
     * <p>Preventing inlining since this uses APIs only available on Android N, and this causes dex
     * validation failures on earlier versions if inlined.
     *
     * @param context We need an activity so we can call the strings from our resource.
     * @return a list of shortcuts organized into groups.
     */
    public static List<KeyboardShortcutGroup> createShortcutGroup(Context context) {
        if (UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()) {
            return createUnifiedShortcutGroup(context);
        }

        // LINT.IfChange(KeyboardShortcutsHelperLegacy)
        LinkedHashMap<Integer, KeyboardShortcutGroup> shortcutGroupsById = new LinkedHashMap<>();
        for (KeyboardShortcutDefinition shortcutDefinition :
                KEYBOARD_SHORTCUT_DEFINITION_MAP.values()) {
            if (shortcutDefinition.mGroupId == Resources.ID_NULL) {
                continue;
            }
            addShortcut(
                    context,
                    shortcutGroupsById,
                    shortcutDefinition.mGroupId,
                    shortcutDefinition.mResId,
                    shortcutDefinition.mPrimaryShortcut.mKeyCode,
                    shortcutDefinition.mPrimaryShortcut.mModifier);
        }

        // The scroll to top and scroll to bottom shortcuts are handled via
        // Blink in
        // third_party/blink/renderer/core/input/keyboard_event_manager.cc.
        addShortcut(
                context,
                shortcutGroupsById,
                R.string.keyboard_shortcut_chrome_feature_group_header,
                R.string.keyboard_shortcut_scroll_to_top,
                KeyEvent.KEYCODE_DPAD_UP,
                (KeyEvent.META_CTRL_ON | KeyEvent.META_ALT_ON));
        addShortcut(
                context,
                shortcutGroupsById,
                R.string.keyboard_shortcut_chrome_feature_group_header,
                R.string.keyboard_shortcut_scroll_to_bottom,
                KeyEvent.KEYCODE_DPAD_DOWN,
                (KeyEvent.META_CTRL_ON | KeyEvent.META_ALT_ON));

        if (BookmarkBarUtils.isDeviceBookmarkBarCompatible(context)) {
            addShortcut(
                    context,
                    shortcutGroupsById,
                    R.string.keyboard_shortcut_chrome_feature_group_header,
                    R.string.keyboard_shortcut_toggle_bookmark_bar,
                    KeyEvent.KEYCODE_B,
                    (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
        }
        if (VerticalTabUtils.isVerticalTabsEnabled(context)) {
            addShortcut(
                    context,
                    shortcutGroupsById,
                    R.string.keyboard_shortcut_tab_group_header,
                    R.string.keyboard_shortcut_toggle_vertical_tabs_collapse,
                    KeyEvent.KEYCODE_L,
                    (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
        }
        if (FeedbackPolicyManager.getInstance().isUserFeedbackAllowed()) {
            addShortcut(
                    context,
                    shortcutGroupsById,
                    R.string.keyboard_shortcut_chrome_feature_group_header,
                    R.string.keyboard_shortcut_send_feedback,
                    KeyEvent.KEYCODE_I,
                    KeyEvent.META_ALT_ON | KeyEvent.META_SHIFT_ON);
        }
        if (ChromeFeatureList.sAndroidZoomImmersive.isEnabled()) {
            addShortcut(
                    context,
                    shortcutGroupsById,
                    R.string.keyboard_shortcut_webpage_group_header,
                    R.string.keyboard_shortcut_toggle_fullscreen,
                    KeyEvent.KEYCODE_F11,
                    NO_MODIFIER);
        }
        if (DevToolsWindowAndroid.isDevToolsAvailable(context)) {
            addShortcut(
                    context,
                    shortcutGroupsById,
                    R.string.keyboard_shortcut_developer_group_header,
                    R.string.keyboard_shortcut_view_source,
                    KeyEvent.KEYCODE_U,
                    KeyEvent.META_CTRL_ON);
            addShortcut(
                    context,
                    shortcutGroupsById,
                    R.string.keyboard_shortcut_developer_group_header,
                    R.string.keyboard_shortcut_developer_tools,
                    KeyEvent.KEYCODE_I,
                    (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
            addShortcut(
                    context,
                    shortcutGroupsById,
                    R.string.keyboard_shortcut_developer_group_header,
                    R.string.keyboard_shortcut_developer_tools_console,
                    KeyEvent.KEYCODE_J,
                    (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
            addShortcut(
                    context,
                    shortcutGroupsById,
                    R.string.keyboard_shortcut_developer_group_header,
                    R.string.keyboard_shortcut_developer_tools_inspect,
                    KeyEvent.KEYCODE_C,
                    (KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON));
        }
        if (TaskManager.isEnabled()) {
            addShortcut(
                    context,
                    shortcutGroupsById,
                    R.string.keyboard_shortcut_developer_group_header,
                    R.string.keyboard_shortcut_task_manager,
                    KeyEvent.KEYCODE_ESCAPE,
                    KeyEvent.META_CTRL_ON);
        }
        // LINT.ThenChange(:KeyboardShortcutsHelperUnified)
        return new ArrayList<>(shortcutGroupsById.values());
    }

    // LINT.IfChange(KeyboardShortcutsHelperUnified)
    private static List<KeyboardShortcutGroup> createUnifiedShortcutGroup(Context context) {
        ShortcutGroupBuilder builder = new ShortcutGroupBuilder(context);
        KeyboardShortcutGroup tabs =
                builder.startGroup(R.string.keyboard_shortcut_tab_group_header);
        builder.add(tabs, R.string.keyboard_shortcut_open_new_window, ChromeCommandIds.NEW_WINDOW);
        builder.add(tabs, R.string.keyboard_shortcut_close_window, ChromeCommandIds.CLOSE_WINDOW);
        builder.add(tabs, R.string.keyboard_shortcut_quit_chrome, ChromeCommandIds.EXIT);
        builder.add(tabs, R.string.keyboard_shortcut_open_new_tab, ChromeCommandIds.NEW_TAB);
        builder.add(tabs, R.string.keyboard_shortcut_reopen_new_tab, ChromeCommandIds.RESTORE_TAB);
        builder.add(
                tabs,
                IncognitoUtils.shouldOpenIncognitoAsWindow()
                        ? R.string.keyboard_shortcut_new_incognito_window
                        : R.string.keyboard_shortcut_new_incognito_tab,
                ChromeCommandIds.NEW_INCOGNITO_WINDOW);
        builder.add(tabs, R.string.keyboard_shortcut_reload_page, ChromeCommandIds.RELOAD);
        builder.add(
                tabs,
                R.string.keyboard_shortcut_reload_no_cache,
                ChromeCommandIds.RELOAD_BYPASSING_CACHE);
        builder.add(tabs, R.string.keyboard_shortcut_close_tab, ChromeCommandIds.CLOSE_TAB);
        builder.add(tabs, R.string.keyboard_shortcut_tab_search, ChromeCommandIds.TAB_SEARCH);
        if (VerticalTabUtils.isVerticalTabsEnabled(context)) {
            builder.add(
                    tabs,
                    R.string.keyboard_shortcut_toggle_vertical_tabs_collapse,
                    ChromeCommandIds.TOGGLE_VERTICAL_TABS_COLLAPSE);
        }
        KeyboardShortcutGroup nav =
                builder.startGroup(R.string.keyboard_shortcut_tab_navigation_group_header);
        builder.add(nav, R.string.keyboard_shortcut_next_tab, ChromeCommandIds.CYCLE_TO_NEXT_TAB);
        builder.add(nav, R.string.keyboard_shortcut_prev_tab, ChromeCommandIds.CYCLE_TO_PREV_TAB);
        builder.add(nav, R.string.keyboard_shortcut_specific_tab, ChromeCommandIds.SELECT_TAB_0);
        builder.add(nav, R.string.keyboard_shortcut_last_tab, ChromeCommandIds.SELECT_LAST_TAB);
        builder.add(
                nav,
                R.string.keyboard_shortcut_toggle_multiselect,
                ChromeCommandIds.TOGGLE_MULTISELECT);
        KeyboardShortcutGroup features =
                builder.startGroup(R.string.keyboard_shortcut_chrome_feature_group_header);
        builder.add(
                features, R.string.keyboard_shortcut_address_bar, ChromeCommandIds.FOCUS_LOCATION);
        builder.add(features, R.string.keyboard_shortcut_search, ChromeCommandIds.FOCUS_SEARCH);
        builder.add(features, R.string.keyboard_shortcut_find_bar, ChromeCommandIds.FIND);
        builder.add(features, R.string.keyboard_shortcut_open_menu, ChromeCommandIds.SHOW_APP_MENU);
        builder.add(
                features,
                R.string.keyboard_shortcut_show_downloads,
                ChromeCommandIds.SHOW_DOWNLOADS);
        builder.add(
                features,
                R.string.keyboard_shortcut_toggle_caret_browsing,
                ChromeCommandIds.CARET_BROWSING_TOGGLE);
        builder.add(
                features,
                R.string.keyboard_shortcut_history_manager,
                ChromeCommandIds.SHOW_HISTORY);
        builder.add(features, R.string.keyboard_shortcut_history_go_back, ChromeCommandIds.BACK);
        builder.add(
                features, R.string.keyboard_shortcut_history_go_forward, ChromeCommandIds.FORWARD);
        builder.add(
                features,
                R.string.keyboard_shortcut_clear_browsing_data,
                ChromeCommandIds.CLEAR_BROWSING_DATA);
        builder.add(
                features,
                R.string.keyboard_shortcut_bookmark_page,
                ChromeCommandIds.BOOKMARK_THIS_TAB);
        builder.add(
                features,
                R.string.keyboard_shortcut_bookmark_manager,
                ChromeCommandIds.SHOW_BOOKMARK_MANAGER);
        // Scroll to top and scroll to bottom are handled in Blink
        // (third_party/blink/renderer/core/input/keyboard_event_manager.cc).
        builder.addKeyCombo(
                features,
                R.string.keyboard_shortcut_scroll_to_top,
                KeyEvent.KEYCODE_DPAD_UP,
                KeyEvent.META_CTRL_ON | KeyEvent.META_ALT_ON);
        builder.addKeyCombo(
                features,
                R.string.keyboard_shortcut_scroll_to_bottom,
                KeyEvent.KEYCODE_DPAD_DOWN,
                KeyEvent.META_CTRL_ON | KeyEvent.META_ALT_ON);
        if (BookmarkBarUtils.isDeviceBookmarkBarCompatible(context)) {
            builder.add(
                    features,
                    R.string.keyboard_shortcut_toggle_bookmark_bar,
                    ChromeCommandIds.SHOW_BOOKMARK_BAR);
        }
        if (FeedbackPolicyManager.getInstance().isUserFeedbackAllowed()) {
            builder.add(
                    features, R.string.keyboard_shortcut_send_feedback, ChromeCommandIds.FEEDBACK);
        }
        KeyboardShortcutGroup page =
                builder.startGroup(R.string.keyboard_shortcut_webpage_group_header);
        builder.add(page, R.string.keyboard_shortcut_print_page, ChromeCommandIds.PRINT);
        builder.add(page, R.string.keyboard_shortcut_save_page, ChromeCommandIds.SAVE_PAGE);
        builder.add(page, R.string.keyboard_shortcut_zoom_in, ChromeCommandIds.ZOOM_PLUS);
        builder.add(page, R.string.keyboard_shortcut_zoom_out, ChromeCommandIds.ZOOM_MINUS);
        builder.add(page, R.string.keyboard_shortcut_reset_zoom, ChromeCommandIds.ZOOM_NORMAL);
        builder.add(
                page,
                R.string.keyboard_shortcut_help_center,
                ChromeCommandIds.HELP_PAGE_VIA_KEYBOARD);
        if (ChromeFeatureList.sAndroidZoomImmersive.isEnabled()) {
            builder.add(
                    page,
                    R.string.keyboard_shortcut_toggle_fullscreen,
                    ChromeCommandIds.FULLSCREEN);
        }
        KeyboardShortcutGroup dev =
                builder.startGroup(R.string.keyboard_shortcut_developer_group_header);
        if (DevToolsWindowAndroid.isDevToolsAvailable(context)) {
            builder.add(dev, R.string.keyboard_shortcut_view_source, ChromeCommandIds.VIEW_SOURCE);
            builder.add(
                    dev, R.string.keyboard_shortcut_developer_tools, ChromeCommandIds.DEV_TOOLS);
            builder.add(
                    dev,
                    R.string.keyboard_shortcut_developer_tools_console,
                    ChromeCommandIds.DEV_TOOLS_CONSOLE);
            builder.add(
                    dev,
                    R.string.keyboard_shortcut_developer_tools_inspect,
                    ChromeCommandIds.DEV_TOOLS_INSPECT);
        }
        if (TaskManager.isEnabled()) {
            builder.add(
                    dev,
                    R.string.keyboard_shortcut_task_manager,
                    ChromeCommandIds.TASK_MANAGER_SHORTCUT);
        }
        return builder.build();
    }

    // LINT.ThenChange(:KeyboardShortcutsHelperDefinitions, :KeyboardShortcutsHelperLegacy)

    private static void addShortcut(
            Context context,
            LinkedHashMap<Integer, KeyboardShortcutGroup> shortcutGroupsById,
            int groupId,
            int resId,
            int keyCode,
            int keyModifier) {
        if (!shortcutGroupsById.containsKey(groupId)) {
            shortcutGroupsById.put(groupId, new KeyboardShortcutGroup(context.getString(groupId)));
        }
        KeyboardShortcutGroup shortcutGroup = shortcutGroupsById.get(groupId);
        shortcutGroup.addItem(
                new KeyboardShortcutInfo(context.getString(resId), keyCode, keyModifier));
    }

    @NullMarked
    private static class ShortcutGroupBuilder {
        private final Context mContext;
        private final SparseArray<KeyCombo> mAccelerators;
        private final List<KeyboardShortcutGroup> mGroups = new ArrayList<>();

        ShortcutGroupBuilder(Context context) {
            mContext = context;
            int[] data = KeyboardShortcutsJni.get().getAccelerators();
            assert data.length % 3 == 0;
            mAccelerators = new SparseArray<>(data.length / 3);
            for (int i = 0; i < data.length; i += 3) {
                mAccelerators.put(data[i], new KeyCombo(data[i + 1], data[i + 2]));
            }
        }

        KeyboardShortcutGroup startGroup(@StringRes int groupResId) {
            KeyboardShortcutGroup group = new KeyboardShortcutGroup(mContext.getString(groupResId));
            mGroups.add(group);
            return group;
        }

        void add(KeyboardShortcutGroup group, @StringRes int labelResId, int commandId) {
            KeyCombo combo = mAccelerators.get(commandId);
            assert combo != null;
            addKeyCombo(group, labelResId, combo.mKeyCode, combo.mModifier);
        }

        void addKeyCombo(
                KeyboardShortcutGroup group,
                @StringRes int labelResId,
                int keyCode,
                int modifiers) {
            assert mGroups.contains(group);
            group.addItem(
                    new KeyboardShortcutInfo(mContext.getString(labelResId), keyCode, modifiers));
        }

        List<KeyboardShortcutGroup> build() {
            mGroups.removeIf(group -> group.getItems().isEmpty());
            return mGroups;
        }
    }

    /**
     * This should be called from the Activity's onKeyDown() to handle keyboard shortcuts.
     *
     * <p>Note: onKeyDown() is called after the active view or web page has had a chance to handle
     * the key event. So the keys handled here *can* be overridden by any view or web page.
     *
     * @param event The KeyEvent to handle.
     * @param isCurrentTabVisible Whether page-related actions are valid, e.g. reload, zoom in. This
     *     should be false when in the tab switcher.
     * @param tabSwitchingEnabled Whether shortcuts that switch between tabs are enabled (e.g.
     *     Ctrl+Tab, Ctrl+3).
     * @param tabModelSelector The current tab modelSelector.
     * @param menuOrKeyboardActionController Controls keyboard actions.
     * @return Whether the key event was handled.
     */
    public static boolean onKeyDown(
            KeyEvent event,
            boolean isCurrentTabVisible,
            boolean tabSwitchingEnabled,
            TabModelSelector tabModelSelector,
            MenuOrKeyboardActionController menuOrKeyboardActionController) {
        int keyCode = event.getKeyCode();
        if (event.getRepeatCount() != 0 || KeyEvent.isModifierKey(keyCode)) {
            return false;
        }
        if (keyCode == KeyEvent.KEYCODE_MENU) {
            if (KeyboardUtils.getMetaState(event) == NO_MODIFIER
                    && ContentFeatureMap.isEnabled(BlinkFeatures.ANDROID_KEYBOARD_CONTEXT_MENU)) {
                if (isCurrentTabVisible
                        && menuOrKeyboardActionController.onMenuOrKeyboardAction(
                                R.id.open_tab_strip_context_menu, /* fromMenu= */ false)) {
                    return true;
                }
                menuOrKeyboardActionController.onMenuOrKeyboardAction(
                        R.id.show_menu, /* fromMenu= */ false);
                return true;
            }
            return false;
        }
        if (KeyEvent.isGamepadButton(keyCode)) {
            if (GamepadList.isGamepadAPIActive()) {
                return false;
            }
        } else if (!event.isCtrlPressed()
                && !event.isAltPressed()
                && keyCode != KeyEvent.KEYCODE_F1
                && keyCode != KeyEvent.KEYCODE_F3
                && keyCode != KeyEvent.KEYCODE_F5
                && keyCode != KeyEvent.KEYCODE_F6
                && keyCode != KeyEvent.KEYCODE_F7
                && keyCode != KeyEvent.KEYCODE_F10
                && keyCode != KeyEvent.KEYCODE_F11
                && keyCode != KeyEvent.KEYCODE_FORWARD
                && keyCode != KeyEvent.KEYCODE_REFRESH) {
            return false;
        }

        @KeyboardShortcutsSemanticMeaning int semanticMeaning = getKeyboardSemanticMeaning(event);

        recordKeyboardShortcutUma(semanticMeaning);

        if (UiAndroidFeatureList.sAndroidUnifiedKeyboardShortcuts.isEnabled()
                && !KeyEvent.isGamepadButton(keyCode)) {
            return false;
        }

        TabModel currentTabModel = tabModelSelector.getCurrentModel();

        // Legacy shortcut dispatch; see migration note at the end of this switch block.
        // LINT.IfChange(KeyboardShortcutsOnKeyDown)
        switch (semanticMeaning) {
            case KeyboardShortcutsSemanticMeaning.OPEN_RECENTLY_CLOSED_TAB:
                menuOrKeyboardActionController.onMenuOrKeyboardAction(
                        R.id.open_recently_closed_tab, false);
                return true;
            case KeyboardShortcutsSemanticMeaning.OPEN_NEW_TAB:
                {
                    boolean forced =
                            IncognitoUtils.isIncognitoModeForced(
                                    tabModelSelector.getCurrentModel().getProfile());
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            (forced || currentTabModel.isIncognito())
                                    ? R.id.new_incognito_tab_menu_id
                                    : R.id.new_tab_menu_id,
                            false);
                    return true;
                }
            case KeyboardShortcutsSemanticMeaning.OPEN_NEW_WINDOW:
                if (MultiWindowUtils.isMultiInstanceApi31Enabled()) {
                    boolean forced =
                            IncognitoUtils.isIncognitoModeForced(
                                    tabModelSelector.getCurrentModel().getProfile());
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            forced ? R.id.new_incognito_window_menu_id : R.id.new_window_menu_id,
                            false);
                    return true;
                } else {
                    break;
                }
            case KeyboardShortcutsSemanticMeaning.VIEW_SOURCE:
                menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.view_source, false);
                return true;
            case KeyboardShortcutsSemanticMeaning.DEV_TOOLS:
                menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.dev_tools, false);
                return true;
            case KeyboardShortcutsSemanticMeaning.DEV_TOOLS_CONSOLE:
                menuOrKeyboardActionController.onMenuOrKeyboardAction(
                        R.id.dev_tools_console, false);
                return true;
            case KeyboardShortcutsSemanticMeaning.DEV_TOOLS_INSPECT:
                menuOrKeyboardActionController.onMenuOrKeyboardAction(
                        R.id.dev_tools_inspect, false);
                return true;
            case KeyboardShortcutsSemanticMeaning.TASK_MANAGER:
                menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.task_manager, false);
                return true;
            case KeyboardShortcutsSemanticMeaning.SAVE_PAGE:
                menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.offline_page_id, false);
                return true;
            case KeyboardShortcutsSemanticMeaning.OPEN_NEW_TAB_INCOGNITO:
                menuOrKeyboardActionController.onMenuOrKeyboardAction(
                        R.id.new_incognito_tab_menu_id, false);
                return true;
            case KeyboardShortcutsSemanticMeaning.OPEN_NEW_WINDOW_INCOGNITO:
                menuOrKeyboardActionController.onMenuOrKeyboardAction(
                        R.id.new_incognito_window_menu_id, false);
                return true;
            // Alt+E represents a special character ´ (latin code: &#180) in Android.
            // If an EditText or ContentView has focus, Alt+E will be swallowed by
            // the default dispatchKeyEvent and cannot open the menu.
            case KeyboardShortcutsSemanticMeaning.OPEN_MENU:
                menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.show_menu, false);
                return true;
            case KeyboardShortcutsSemanticMeaning.FEEDBACK_FORM:
                if (FeedbackPolicyManager.getInstance().isUserFeedbackAllowed()) {
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.feedback_form, false);
                }
                return true;
            case KeyboardShortcutsSemanticMeaning.TOGGLE_BOOKMARK_BAR:
                return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                        R.id.toggle_bookmark_bar, /* fromMenu= */ false);
            case KeyboardShortcutsSemanticMeaning.CLOSE_WINDOW:
                return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                        R.id.close_window, /* fromMenu= */ false);
            case KeyboardShortcutsSemanticMeaning.QUIT_CHROME:
                return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                        R.id.quit_chrome, /* fromMenu= */ false);
        }

        if (isCurrentTabVisible) {
            switch (semanticMeaning) {
                case KeyboardShortcutsSemanticMeaning.OPEN_HOME_PAGE:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.open_home_page, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.TAB_SEARCH_SIDE_UI:
                    int actionId =
                            ChromeFeatureList.sTabSearchForDesktop.isEnabled()
                                    ? R.id.tab_search_side_ui
                                    : R.id.tab_search;
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(actionId, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.MOVE_TO_SPECIFIC_TAB:
                    if (tabSwitchingEnabled) {
                        int numCode =
                                (KeyEvent.KEYCODE_1 <= keyCode && keyCode <= KeyEvent.KEYCODE_8)
                                        ? keyCode - KeyEvent.KEYCODE_0
                                        : keyCode - KeyEvent.KEYCODE_NUMPAD_0;
                        // Keep this condition to make sure that if we're not using keyboard number
                        // keys, we're still in the right bounds for numpad keys.
                        if (numCode > 0 && numCode <= SELECT_TAB_ACTION_IDS.length) {
                            menuOrKeyboardActionController.onMenuOrKeyboardAction(
                                    SELECT_TAB_ACTION_IDS[numCode - 1], /* fromMenu= */ false);
                        }
                    }
                    return true;
                case KeyboardShortcutsSemanticMeaning.MOVE_TO_LAST_TAB:
                    if (tabSwitchingEnabled) {
                        menuOrKeyboardActionController.onMenuOrKeyboardAction(
                                R.id.select_last_tab, /* fromMenu= */ false);
                    }
                    return true;
                case KeyboardShortcutsSemanticMeaning.CLOSE_TAB:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.close_tab, /* fromMenu= */ false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.FIND_IN_PAGE:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.find_in_page_id, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.JUMP_TO_OMNIBOX:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.focus_url_bar, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.JUMP_TO_SEARCH:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.focus_and_clear_url_bar, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.OPEN_BOOKMARKS:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.all_bookmarks_menu_id, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.BOOKMARK_PAGE:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.bookmark_this_page_id, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.BOOKMARK_ALL_TABS:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.bookmark_all_tabs, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.OPEN_HISTORY:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.open_history_menu_id, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.SHOW_DOWNLOADS:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.downloads_menu_id, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.CLEAR_BROWSING_DATA:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.quick_delete_menu_id, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.PRINT:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.print_id, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.ZOOM_IN:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.zoom_in, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.ZOOM_OUT:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.zoom_out, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.ZOOM_RESET:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.zoom_reset, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.RELOAD_TAB:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.reload_menu_id, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.RELOAD_TAB_BYPASSING_CACHE:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.reload_ignoring_cache, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.HISTORY_GO_BACK:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.back_menu_id, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.HISTORY_GO_FORWARD:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.forward_menu_id, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.TOGGLE_CARET_BROWSING:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.toggle_caret_browsing, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.TOGGLE_IMMERSIVE:
                    if (tabSwitchingEnabled
                            && ChromeFeatureList.sAndroidZoomImmersive.isEnabled()) {
                        return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                                R.id.fullscreen_button, /* fromMenu= */ false);
                    }
                    return false;
                case KeyboardShortcutsSemanticMeaning.OPEN_HELP:
                    menuOrKeyboardActionController.onMenuOrKeyboardAction(R.id.help_id, false);
                    return true;
                case KeyboardShortcutsSemanticMeaning.OPEN_FILE:
                    if (ChromeFeatureList.sAndroidKeyboardShortcutOpenFile.isEnabled()) {
                        menuOrKeyboardActionController.onMenuOrKeyboardAction(
                                R.id.open_file_id, false);
                        return true;
                    }
                    return false;
                case KeyboardShortcutsSemanticMeaning.FOCUS_APP_MENU_BUTTON:
                    return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.focus_app_menu_button, /* fromMenu= */ false);
                case KeyboardShortcutsSemanticMeaning.FOCUSED_TAB_STRIP_ITEM_OPEN_CONTEXT_MENU:
                    return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.open_tab_strip_context_menu, /* fromMenu= */ false);
                case KeyboardShortcutsSemanticMeaning.FOCUSED_TAB_STRIP_ITEM_REORDER_LEFT:
                    return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.reorder_tab_strip_item_left, /* fromMenu= */ false);
                case KeyboardShortcutsSemanticMeaning.FOCUSED_TAB_STRIP_ITEM_REORDER_RIGHT:
                    return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.reorder_tab_strip_item_right, /* fromMenu= */ false);
                case KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_TOOLBAR:
                    return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.focus_toolbar, /* fromMenu= */ false);
                case KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_BOOKMARKS:
                    return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.focus_bookmarks, /* fromMenu= */ false);
                case KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_SWITCH_ROW_OF_TOP_ELEMENTS:
                    return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.switch_keyboard_focus_row, /* fromMenu= */ false);
                case KeyboardShortcutsSemanticMeaning
                        .KEYBOARD_FOCUS_SWITCH_ROW_OF_TOP_ELEMENTS_REVERSE:
                    return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.switch_keyboard_focus_row_reverse, /* fromMenu= */ false);
                case KeyboardShortcutsSemanticMeaning.KEYBOARD_FOCUS_WEB_CONTENTS_PANE:
                    return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.focus_web_contents_pane, /* fromMenu= */ false);
                case KeyboardShortcutsSemanticMeaning.TOGGLE_MULTISELECT:
                    return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.toggle_tab_strip_multiselect, /* fromMenu= */ false);
                case KeyboardShortcutsSemanticMeaning.TOGGLE_VERTICAL_TABS_COLLAPSE:
                    return menuOrKeyboardActionController.onMenuOrKeyboardAction(
                            R.id.toggle_vertical_tabs_collapse, /* fromMenu= */ false);
            }
        }
        // LINT.ThenChange(//chrome/android/java/src/org/chromium/chrome/browser/shortcuts/BrowserCommandDelegate.java:BrowserCommandDelegateCommands)
        // Android keyboard shortcuts are migrating to the shared C++ accelerator table and
        // BrowserCommandDelegate behind sAndroidUnifiedKeyboardShortcuts (crbug.com/542609750).
        // New shortcuts added here should also be wired in:
        //   1. chrome/browser/ui/accelerator_table.cc (enable on Android, e.g. kAcceleratorMap)
        //   2. chrome/android/java/src/org/chromium/chrome/browser/ChromeCommandIds.template
        //   3. BrowserCommandDelegate.java (isCommandEnabled and getActionIdForCommand)

        return false;
    }

    /**
     * Returns the localized keyboard shortcut text (e.g., "Ctrl+T") for the given menu item ID, or
     * {@code null} if keyboard shortcut hints should not be shown or the menu item has no
     * associated keyboard shortcut.
     *
     * @param context The {@link Context} of the window displaying the menu.
     * @param menuItemId The {@code R.id.*} resource ID of the menu item.
     * @return The formatted shortcut text, or {@code null}.
     */
    public static @Nullable String getShortcutText(Context context, @IdRes int menuItemId) {
        if (!shouldShowShortcutHints(context)) {
            return null;
        }

        int commandId;
        if (menuItemId == R.id.contextmenu_back) {
            commandId = ChromeCommandIds.BACK;
        } else if (menuItemId == R.id.contextmenu_forward) {
            commandId = ChromeCommandIds.FORWARD;
        } else if (menuItemId == R.id.contextmenu_reload) {
            commandId = ChromeCommandIds.RELOAD;
        } else if (menuItemId == R.id.new_window_menu_id) {
            commandId = ChromeCommandIds.NEW_WINDOW;
        } else if (menuItemId == R.id.new_incognito_window_menu_id) {
            commandId = ChromeCommandIds.NEW_INCOGNITO_WINDOW;
        } else if (menuItemId == R.id.new_incognito_tab_menu_id) {
            commandId =
                    IncognitoUtils.shouldOpenIncognitoAsWindow()
                            ? ChromeCommandIds.NEW_TAB
                            : ChromeCommandIds.NEW_INCOGNITO_WINDOW;
        } else if (menuItemId == R.id.new_tab_menu_id) {
            commandId = ChromeCommandIds.NEW_TAB;
        } else if (menuItemId == R.id.close_tab) {
            commandId = ChromeCommandIds.CLOSE_TAB;
        } else if (menuItemId == R.id.reopen_closed_entry) {
            commandId = ChromeCommandIds.RESTORE_TAB;
        } else if (menuItemId == R.id.bookmark_this_page_id
                || menuItemId == R.id.bookmark_this_page_menu_id) {
            commandId = ChromeCommandIds.BOOKMARK_THIS_TAB;
        } else if (menuItemId == R.id.bookmark_all_tabs) {
            commandId = ChromeCommandIds.BOOKMARK_ALL_TABS;
        } else if (menuItemId == R.id.contextmenu_view_page_source) {
            commandId = ChromeCommandIds.VIEW_SOURCE;
        } else if (menuItemId == R.id.print_id || menuItemId == R.id.contextmenu_print_page) {
            commandId = ChromeCommandIds.PRINT;
        } else if (menuItemId == R.id.offline_page_id
                || menuItemId == R.id.download_page_id
                || menuItemId == R.id.contextmenu_save_page) {
            commandId = ChromeCommandIds.SAVE_PAGE;
        } else if (menuItemId == R.id.select_action_menu_cut) {
            commandId = ChromeCommandIds.CUT;
        } else if (menuItemId == R.id.select_action_menu_copy) {
            commandId = ChromeCommandIds.COPY;
        } else if (menuItemId == android.R.id.paste) {
            commandId = ChromeCommandIds.PASTE;
        } else if (menuItemId == R.id.find_in_page_id) {
            commandId = ChromeCommandIds.FIND;
        } else if (menuItemId == R.id.dev_tools) {
            commandId = ChromeCommandIds.DEV_TOOLS;
        } else if (menuItemId == R.id.toggle_bookmark_bar
                || menuItemId == R.id.toggle_bookmarks_bar_menu_id) {
            commandId = ChromeCommandIds.SHOW_BOOKMARK_BAR;
        } else if (menuItemId == R.id.open_history_menu_id) {
            commandId = ChromeCommandIds.SHOW_HISTORY;
        } else if (menuItemId == R.id.all_bookmarks_menu_id) {
            commandId = ChromeCommandIds.SHOW_BOOKMARK_MANAGER;
        } else if (menuItemId == R.id.downloads_menu_id) {
            commandId = ChromeCommandIds.SHOW_DOWNLOADS;
        } else if (menuItemId == R.id.quick_delete_menu_id) {
            commandId = ChromeCommandIds.CLEAR_BROWSING_DATA;
        } else if (menuItemId == R.id.help_id) {
            commandId = ChromeCommandIds.HELP_PAGE_VIA_KEYBOARD;
        } else if (menuItemId == R.id.task_manager) {
            commandId = ChromeCommandIds.TASK_MANAGER_SHORTCUT;
        } else if (menuItemId == R.id.select_action_menu_select_all) {
            commandId = ChromeCommandIds.CONTENT_CONTEXT_SELECTALL;
        } else if (menuItemId == android.R.id.pasteAsPlainText) {
            commandId = ChromeCommandIds.CONTENT_CONTEXT_PASTE_AND_MATCH_STYLE;
        } else {
            return null;
        }

        String shortcutText = KeyboardShortcutsJni.get().getShortcutTextForCommandId(commandId);
        return shortcutText.isEmpty() ? null : shortcutText;
    }

    private static boolean shouldShowShortcutHints(Context context) {
        return ChromeFeatureList.sAndroidKeyboardShortcutHints.isEnabled()
                && DeviceInput.supportsAlphabeticKeyboard()
                && DeviceFormFactor.isNonMultiDisplayContextOnTablet(context);
    }

    @CalledByNative
    private static boolean isChromeAccelerator(KeyEvent event) {
        return getKeyboardSemanticMeaning(event) != KeyboardShortcutsSemanticMeaning.UNKNOWN;
    }

    @NativeMethods
    public interface Natives {
        @JniType("std::u16string")
        String getShortcutTextForCommandId(int commandId);

        @JniType("std::vector<int32_t>")
        int[] getAccelerators();
    }
}
