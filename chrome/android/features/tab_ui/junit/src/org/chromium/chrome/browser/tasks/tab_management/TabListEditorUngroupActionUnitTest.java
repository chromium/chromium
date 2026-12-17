// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModelActionListener;
import org.chromium.chrome.browser.tabmodel.TabModelActionListener.DialogType;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ActionDelegate;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ActionObserver;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ButtonType;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.IconPosition;
import org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ShowMode;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.browser_ui.widget.ActionConfirmationResult;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;

/** Unit tests for {@link TabListEditorUngroupAction}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabListEditorUngroupActionUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private SelectionDelegate<TabListEditorItemSelectionId> mSelectionDelegate;
    @Mock private TabUngrouper mTabUngrouper;
    @Mock private ActionDelegate mDelegate;
    @Mock private Profile mProfile;
    @Captor private ArgumentCaptor<TabModelActionListener> mTabModelActionListenerCaptor;

    private UserActionTester mActionTester;
    private MockTabModel mTabModel;
    private TabListEditorAction mAction;

    @Before
    public void setUp() {
        mActionTester = new UserActionTester();
        mAction =
                TabListEditorUngroupAction.createAction(
                        RuntimeEnvironment.getApplication(),
                        ShowMode.MENU_ONLY,
                        ButtonType.TEXT,
                        IconPosition.START);
        mTabModel = spy(new MockTabModel(mProfile, null));
        when(mTabModel.getTabUngrouper()).thenReturn(mTabUngrouper);
        mAction.configure(() -> mTabModel, mSelectionDelegate, mDelegate, TabListLayoutType.FLAT);
    }

    @After
    public void tearDown() {
        mActionTester.tearDown();
    }

    @Test
    public void testInherentActionProperties() {
        assertEquals(
                R.id.tab_list_editor_ungroup_menu_item,
                mAction.getPropertyModel().get(TabListEditorActionProperties.MENU_ITEM_ID));
        assertEquals(
                R.plurals.tab_selection_editor_ungroup_tabs,
                mAction.getPropertyModel().get(TabListEditorActionProperties.TITLE_RESOURCE_ID));
        assertEquals(
                true,
                mAction.getPropertyModel().get(TabListEditorActionProperties.TITLE_IS_PLURAL));
        assertEquals(
                R.plurals.accessibility_tab_selection_editor_ungroup_tabs,
                mAction.getPropertyModel()
                        .get(TabListEditorActionProperties.CONTENT_DESCRIPTION_RESOURCE_ID)
                        .intValue());
        assertNotNull(mAction.getPropertyModel().get(TabListEditorActionProperties.ICON));
    }

    @Test
    public void testUngroupActionDisabled() {
        List<TabListEditorItemSelectionId> itemIds = new ArrayList<>();
        mAction.onSelectionStateChange(itemIds);
        assertEquals(false, mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        assertEquals(0, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));
    }

    @Test
    public void testUngroupActionWithTabs() throws Exception {
        List<Integer> tabIds = Arrays.asList(5, 3, 7);
        List<TabListEditorItemSelectionId> itemIds =
                Arrays.asList(
                        TabListEditorItemSelectionId.createTabId(5),
                        TabListEditorItemSelectionId.createTabId(3),
                        TabListEditorItemSelectionId.createTabId(7));
        List<Tab> tabs = new ArrayList<>();
        for (int id : tabIds) {
            tabs.add(mTabModel.addTab(id));
        }
        when(mTabModel.getRelatedTabList(anyInt())).thenReturn(tabs);
        Set<TabListEditorItemSelectionId> itemIdsSet = new LinkedHashSet<>(itemIds);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(itemIdsSet);

        mAction.onSelectionStateChange(itemIds);
        assertEquals(true, mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        assertEquals(3, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));

        final CallbackHelper helper = new CallbackHelper();
        ActionObserver observer =
                new ActionObserver() {
                    @Override
                    public void preProcessSelectedTabs(List<Tab> tabs) {
                        helper.notifyCalled();
                    }
                };
        mAction.addActionObserver(observer);

        assertTrue(mAction.perform());
        verify(mTabUngrouper)
                .ungroupTabs(
                        eq(tabs),
                        eq(/* trailing= */ true),
                        eq(/* allowDialog= */ true),
                        mTabModelActionListenerCaptor.capture());
        verify(mDelegate).hideByAction();

        // Neither action should be recorded before the confirmation dialog result is delivered.
        assertEquals(0, mActionTester.getActionCount("TabMultiSelectV2.UngroupTabs"));
        assertEquals(
                0, mActionTester.getActionCount("TabGridDialog.RemoveFromGroup.TabMultiSelect"));

        TabModelActionListener listener = mTabModelActionListenerCaptor.getValue();
        listener.onConfirmationDialogResult(
                DialogType.SYNC, ActionConfirmationResult.CONFIRMATION_NEGATIVE);
        assertEquals(0, mActionTester.getActionCount("TabMultiSelectV2.UngroupTabs"));
        assertEquals(
                0, mActionTester.getActionCount("TabGridDialog.RemoveFromGroup.TabMultiSelect"));

        listener.onConfirmationDialogResult(
                DialogType.SYNC, ActionConfirmationResult.CONFIRMATION_POSITIVE);
        assertEquals(1, mActionTester.getActionCount("TabMultiSelectV2.UngroupTabs"));
        assertEquals(
                1, mActionTester.getActionCount("TabGridDialog.RemoveFromGroup.TabMultiSelect"));

        listener.onConfirmationDialogResult(
                DialogType.NONE, ActionConfirmationResult.IMMEDIATE_CONTINUE);
        assertEquals(2, mActionTester.getActionCount("TabMultiSelectV2.UngroupTabs"));
        assertEquals(
                2, mActionTester.getActionCount("TabGridDialog.RemoveFromGroup.TabMultiSelect"));

        listener.onConfirmationDialogResult(
                DialogType.COLLABORATION, ActionConfirmationResult.CONFIRMATION_NEGATIVE);
        assertEquals(3, mActionTester.getActionCount("TabMultiSelectV2.UngroupTabs"));
        assertEquals(
                3, mActionTester.getActionCount("TabGridDialog.RemoveFromGroup.TabMultiSelect"));

        helper.waitForOnly();
        mAction.removeActionObserver(observer);

        assertTrue(mAction.perform());
        verify(mTabUngrouper, times(2))
                .ungroupTabs(
                        eq(tabs), eq(/* trailing= */ true), eq(/* allowDialog= */ true), any());
        verify(mDelegate, times(2)).hideByAction();
        assertEquals(1, helper.getCallCount());
    }
}
