// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.shortcuts;

import static org.junit.Assert.assertFalse;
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

import android.view.View;

import androidx.activity.ComponentDialog;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeCommandIds;
import org.chromium.chrome.browser.feedback.FeedbackPolicyManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.incognito.IncognitoUtilsJni;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link BrowserCommandDelegate}. */
@RunWith(BaseRobolectricTestRunner.class)
public class BrowserCommandDelegateUnitTest {
    private static class NoOpPresenter extends ModalDialogManager.Presenter {
        @Override
        protected void addDialogView(
                PropertyModel model,
                @Nullable Callback<ComponentDialog> onDialogCreatedCallback,
                @Nullable Callback<View> onDialogShownCallback) {}

        @Override
        protected void removeDialogView(@Nullable PropertyModel model) {}
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private MenuOrKeyboardActionController mController;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private Profile mProfile;
    @Mock private IncognitoUtils.Natives mIncognitoUtilsJniMock;
    @Mock private FeedbackPolicyManager mFeedbackPolicyManager;
    @Mock private ModalDialogProperties.Controller mDialogController;

    private boolean mIsCurrentTabVisible = true;
    private boolean mIsFullscreen;
    private ModalDialogManager mModalDialogManager;
    private PropertyModel mDialogModel;
    private BrowserCommandDelegate mTabbedDelegate;
    private BrowserCommandDelegate mCustomTabDelegate;

    @Before
    public void setUp() {
        IncognitoUtilsJni.setInstanceForTesting(mIncognitoUtilsJniMock);
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        FeedbackPolicyManager.setInstanceForTesting(mFeedbackPolicyManager);

        mModalDialogManager = new ModalDialogManager(new NoOpPresenter(), ModalDialogType.APP);
        mModalDialogManager.registerPresenter(new NoOpPresenter(), ModalDialogType.TAB);
        mDialogModel =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, mDialogController)
                        .build();

        mTabbedDelegate =
                new BrowserCommandDelegate(
                        () -> mIsCurrentTabVisible,
                        () -> mIsFullscreen,
                        /* tabbedBrowserCommandsSupported= */ true,
                        () -> mTabModelSelector,
                        () -> mModalDialogManager,
                        mController);
        mCustomTabDelegate =
                new BrowserCommandDelegate(
                        () -> mIsCurrentTabVisible,
                        () -> mIsFullscreen,
                        /* tabbedBrowserCommandsSupported= */ false,
                        () -> mTabModelSelector,
                        () -> mModalDialogManager,
                        mController);
    }

    private void stubCurrentTabModelWithProfile() {
        when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        when(mTabModel.getProfile()).thenReturn(mProfile);
    }

    private void stubControllerAcceptsActions() {
        when(mController.onMenuOrKeyboardAction(anyInt(), anyBoolean())).thenReturn(true);
    }

    @Test
    public void testHubMode_EnablesWindowCommands_DisablesActiveTabCommands() {
        stubCurrentTabModelWithProfile();
        stubControllerAcceptsActions();
        mIsCurrentTabVisible = false;

        // One representative command per category is tested below:
        // 1. Always-enabled window command.
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.SHOW_APP_MENU));
        // 2. Tabbed-window command that does not require a visible tab.
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.NEW_TAB));
        // 3. Tabbed-window command that requires a visible tab.
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FOCUS_LOCATION));
        // 4. Single-tab command that requires a visible tab.
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FIND_NEXT));
        assertFalse(mTabbedDelegate.executeCommand(ChromeCommandIds.FIND_NEXT));
        // 5. FIND remains enabled in Hub for tabbed windows (to trigger Hub Search), but is
        // disabled whenever no profile is available, or in Custom Tabs when no tab is visible.
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.FIND));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.find_in_page_id), eq(false));
        assertFalse(mCustomTabDelegate.isCommandEnabled(ChromeCommandIds.FIND));
        when(mTabModel.getProfile()).thenReturn(null);
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FIND));
    }

    @Test
    public void testCustomTab_DisablesTabbedCommands_EnablesSingleTabCommands() {
        stubCurrentTabModelWithProfile();
        // One representative command per category is tested below:
        // 1. Tabbed-window command (disabled in Custom Tabs / PWAs).
        assertFalse(mCustomTabDelegate.isCommandEnabled(ChromeCommandIds.NEW_TAB));
        // 2. Tabbed-window + visible-tab command (disabled in Custom Tabs / PWAs).
        assertFalse(mCustomTabDelegate.isCommandEnabled(ChromeCommandIds.FOCUS_LOCATION));
        // 3. Single-tab command (enabled in Custom Tabs / PWAs).
        assertTrue(mCustomTabDelegate.isCommandEnabled(ChromeCommandIds.FIND));
        // 4. Always-enabled window command (enabled in Custom Tabs / PWAs).
        assertTrue(mCustomTabDelegate.isCommandEnabled(ChromeCommandIds.SHOW_APP_MENU));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID)
    public void testNewTab_RoutesBasedOnIncognitoStateAndPolicy() {
        stubCurrentTabModelWithProfile();
        stubControllerAcceptsActions();

        when(mTabModel.isIncognito()).thenReturn(false);
        doReturn(false).when(mIncognitoUtilsJniMock).getIncognitoModeForced(any());
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.NEW_TAB));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.new_tab_menu_id), eq(false));

        // Forced incognito takes precedence even when the current tab model is not incognito.
        doReturn(true).when(mIncognitoUtilsJniMock).getIncognitoModeForced(any());
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.NEW_TAB));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.new_incognito_tab_menu_id), eq(false));

        doReturn(false).when(mIncognitoUtilsJniMock).getIncognitoModeForced(any());
        when(mTabModel.isIncognito()).thenReturn(true);
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.NEW_TAB));
        verify(mController, times(2))
                .onMenuOrKeyboardAction(eq(R.id.new_incognito_tab_menu_id), eq(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID)
    public void testNewWindow_RespectsMultiInstanceAndIncognitoForced() {
        stubCurrentTabModelWithProfile();
        stubControllerAcceptsActions();

        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.NEW_WINDOW));

        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        doReturn(false).when(mIncognitoUtilsJniMock).getIncognitoModeForced(any());
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.NEW_WINDOW));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.new_window_menu_id), eq(false));

        doReturn(true).when(mIncognitoUtilsJniMock).getIncognitoModeForced(any());
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.NEW_WINDOW));
        verify(mController)
                .onMenuOrKeyboardAction(eq(R.id.new_incognito_window_menu_id), eq(false));
    }

    @Test
    public void testFeedback_RespectsPolicy() {
        stubControllerAcceptsActions();
        when(mFeedbackPolicyManager.isUserFeedbackAllowed()).thenReturn(true);
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FEEDBACK));
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.FEEDBACK));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.feedback_form), eq(false));

        when(mFeedbackPolicyManager.isUserFeedbackAllowed()).thenReturn(false);
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FEEDBACK));
        assertFalse(mTabbedDelegate.executeCommand(ChromeCommandIds.FEEDBACK));
    }

    @Test
    public void testCloseFindOrStop() {
        when(mController.onMenuOrKeyboardAction(eq(R.id.esc_key), eq(false))).thenReturn(true);
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.CLOSE_FIND_OR_STOP));

        when(mController.onMenuOrKeyboardAction(eq(R.id.esc_key), eq(false))).thenReturn(false);
        assertFalse(mTabbedDelegate.executeCommand(ChromeCommandIds.CLOSE_FIND_OR_STOP));
    }

    @Test
    public void testAppModalDialog_DisablesAllCommandsAndRestoresOnDismiss() {
        mModalDialogManager.showDialog(mDialogModel, ModalDialogType.APP);
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.CLOSE_FIND_OR_STOP));
        assertFalse(mTabbedDelegate.executeCommand(ChromeCommandIds.NEW_TAB));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());

        mModalDialogManager.dismissAllDialogs(DialogDismissalCause.UNKNOWN);
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.CLOSE_FIND_OR_STOP));
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.NEW_TAB));
    }

    @Test
    public void testTabModalDialog_BlocksMenuFindAndPrint_KeepsOtherCommands() {
        stubCurrentTabModelWithProfile();
        mModalDialogManager.showDialog(mDialogModel, ModalDialogType.TAB);
        for (int blockedCommand :
                new int[] {
                    ChromeCommandIds.FIND,
                    ChromeCommandIds.FIND_NEXT,
                    ChromeCommandIds.FIND_PREVIOUS,
                    ChromeCommandIds.PRINT,
                    ChromeCommandIds.SHOW_APP_MENU,
                    ChromeCommandIds.FOCUS_MENU_BAR
                }) {
            assertFalse(mTabbedDelegate.isCommandEnabled(blockedCommand));
        }
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.CLOSE_FIND_OR_STOP));
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.NEW_TAB));
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FOCUS_LOCATION));
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.SAVE_PAGE));

        // After dismissal, ModalDialogManager.getCurrentType() retains ModalDialogType.TAB;
        // verify isShowing() is checked first so blocked commands re-enable.
        mModalDialogManager.dismissAllDialogs(DialogDismissalCause.UNKNOWN);
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.SHOW_APP_MENU));
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FIND));
    }

    @Test
    public void testFocusPaneCommands() {
        stubControllerAcceptsActions();
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.FOCUS_NEXT_PANE));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.switch_keyboard_focus_row), eq(false));
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.FOCUS_PREVIOUS_PANE));
        verify(mController)
                .onMenuOrKeyboardAction(eq(R.id.switch_keyboard_focus_row_reverse), eq(false));
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.FOCUS_WEB_CONTENTS_PANE));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.focus_web_contents_pane), eq(false));

        int[] paneCommands = {
            ChromeCommandIds.FOCUS_NEXT_PANE,
            ChromeCommandIds.FOCUS_PREVIOUS_PANE,
            ChromeCommandIds.FOCUS_WEB_CONTENTS_PANE
        };
        for (int command : paneCommands) {
            assertFalse(mCustomTabDelegate.isCommandEnabled(command));
        }
        mIsCurrentTabVisible = false;
        for (int command : paneCommands) {
            assertFalse(mTabbedDelegate.isCommandEnabled(command));
        }
    }

    @Test
    public void testFullscreen_DisablesTopChromeCommands_KeepsTabAndPageCommands() {
        stubCurrentTabModelWithProfile();
        mIsFullscreen = true;

        // One representative command per fullscreen-disabled category:
        assertFalse(mTabbedDelegate.executeCommand(ChromeCommandIds.SHOW_APP_MENU));
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FEEDBACK));
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.SHOW_BOOKMARK_BAR));
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FOCUS_LOCATION));
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FOCUS_MENU_BAR));
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FOCUS_TOOLBAR));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());

        // Representative window, tab, and page commands remain enabled:
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.CLOSE_FIND_OR_STOP));
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.NEW_TAB));
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.TAB_SEARCH));
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FIND));

        mIsFullscreen = false;
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.SHOW_APP_MENU));
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FOCUS_LOCATION));
    }

    @Test
    public void testToggleVerticalTabsCollapse() {
        stubControllerAcceptsActions();
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.TOGGLE_VERTICAL_TABS_COLLAPSE));
        verify(mController)
                .onMenuOrKeyboardAction(eq(R.id.toggle_vertical_tabs_collapse), eq(false));

        assertFalse(
                mCustomTabDelegate.isCommandEnabled(
                        ChromeCommandIds.TOGGLE_VERTICAL_TABS_COLLAPSE));
        mIsCurrentTabVisible = false;
        assertFalse(
                mTabbedDelegate.isCommandEnabled(ChromeCommandIds.TOGGLE_VERTICAL_TABS_COLLAPSE));
    }

    @Test
    public void testTabSearch() {
        stubControllerAcceptsActions();
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.TAB_SEARCH));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.tab_search), eq(false));
    }

    @Test
    public void testDuplicateTab() {
        stubControllerAcceptsActions();
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.DUPLICATE_TAB));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.duplicate_tab_menu_id), eq(false));

        assertFalse(mCustomTabDelegate.isCommandEnabled(ChromeCommandIds.DUPLICATE_TAB));
        mIsCurrentTabVisible = false;
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.DUPLICATE_TAB));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testFullscreen_EnabledWhenFeatureOnAndTabVisible() {
        stubControllerAcceptsActions();
        assertTrue(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FULLSCREEN));
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.FULLSCREEN));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.fullscreen_button), eq(false));

        assertFalse(mCustomTabDelegate.isCommandEnabled(ChromeCommandIds.FULLSCREEN));
        mIsCurrentTabVisible = false;
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FULLSCREEN));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_ZOOM_IMMERSIVE)
    public void testFullscreen_DisabledWhenFeatureOff() {
        assertFalse(mTabbedDelegate.isCommandEnabled(ChromeCommandIds.FULLSCREEN));
        assertFalse(mTabbedDelegate.executeCommand(ChromeCommandIds.FULLSCREEN));
        verify(mController, never()).onMenuOrKeyboardAction(anyInt(), anyBoolean());
    }

    @Test
    public void testFindCommands() {
        stubCurrentTabModelWithProfile();
        stubControllerAcceptsActions();
        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.FIND));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.find_in_page_id), eq(false));

        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.FIND_NEXT));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.find_next_id), eq(false));

        assertTrue(mTabbedDelegate.executeCommand(ChromeCommandIds.FIND_PREVIOUS));
        verify(mController).onMenuOrKeyboardAction(eq(R.id.find_previous_id), eq(false));
    }
}
