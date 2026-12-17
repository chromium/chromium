// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ButtonType.TEXT;
import static org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.IconPosition.START;
import static org.chromium.chrome.browser.tasks.tab_management.TabListEditorAction.ShowMode.MENU_ONLY;
import static org.chromium.chrome.browser.tasks.tab_management.TabListEditorActionProperties.DESTROYABLE;

import android.app.Activity;
import android.graphics.drawable.Drawable;

import androidx.annotation.StringRes;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeaturesJni;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.TabListMediator.TabListLayoutType;
import org.chromium.components.browser_ui.widget.selectable_list.SelectionDelegate;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.TestActivity;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.function.Supplier;

/** Tests for {@link TabListEditorAddToGroupAction}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabListEditorAddToGroupActionUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private TabGroupCreationDialogManager mTabGroupCreationDialogManager;
    @Mock private TabGroupListBottomSheetCoordinator mCoordinator;
    @Mock private TabModel mTabModel;
    @Mock private Supplier<TabModel> mTabModelSupplier;
    @Mock private SelectionDelegate<TabListEditorItemSelectionId> mSelectionDelegate;
    @Mock private TabListEditorAction.ActionDelegate mActionDelegate;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupSyncFeatures.Natives mTabGroupSyncFeaturesJniMock;
    @Mock private Profile mProfile;
    @Mock private Drawable mDrawable;
    @Mock private Tab mTab1;
    @Mock private Tab mTab2;
    @Mock private TabGroupUiActionHandler mTabGroupUiActionHandler;
    @Mock private TabGroupListBottomSheetCoordinatorFactory mFactory;

    private TabListEditorAddToGroupAction mAction;
    private TabGroupId mTabGroupId;
    private Activity mActivity;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);

        mTabGroupId = TabGroupId.generateNew();
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mTab1.getProfile()).thenReturn(mProfile);
        when(mTabModelSupplier.get()).thenReturn(mTabModel);
        when(mTabModel.getTabById(1)).thenReturn(mTab1);
        when(mTabModel.getTabById(2)).thenReturn(mTab2);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        TabGroupSyncFeaturesJni.setInstanceForTesting(mTabGroupSyncFeaturesJniMock);
        when(mTabGroupSyncFeaturesJniMock.isTabGroupSyncEnabled(mProfile)).thenReturn(true);
        SavedTabGroup savedGroup = new SavedTabGroup();
        savedGroup.syncId = "sync_group_id";
        savedGroup.localId = new LocalTabGroupId(mTabGroupId);
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedGroup.savedTabs.add(savedTab);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[] {"sync_group_id"});
        when(mTabGroupSyncService.getGroup("sync_group_id")).thenReturn(savedGroup);
        when(mTabModel.getTabGroupCount()).thenReturn(1);
        when(mTabModel.containsTabGroup(mTabGroupId)).thenReturn(true);

        mAction =
                new TabListEditorAddToGroupAction(
                        mActivity,
                        mTabGroupCreationDialogManager,
                        MENU_ONLY,
                        TEXT,
                        START,
                        mDrawable,
                        (a, b, c, d, e, f, g, h, i, j) -> mCoordinator,
                        SupplierUtils.ofNull());
        mAction.configure(
                mTabModelSupplier, mSelectionDelegate, mActionDelegate, TabListLayoutType.FLAT);
    }

    @Test
    public void testConfigure() {
        verify(mTabModel).addTabGroupObserver(any());
        verify(mTabModel).addObserver(any());
    }

    @Test
    public void testDestroy() {
        Destroyable destroyable = mAction.getPropertyModel().get(DESTROYABLE);
        destroyable.destroy();
        verify(mTabModel).removeTabGroupObserver(any());
        verify(mTabModel).removeObserver(any());
    }

    @Test
    public void testCreateAction() {
        TabListEditorAction action =
                TabListEditorAddToGroupAction.createAction(
                        mActivity,
                        mTabGroupCreationDialogManager,
                        MENU_ONLY,
                        TEXT,
                        START,
                        SupplierUtils.ofNull());
        when(mTabModel.getTabGroupCount()).thenReturn(1);
        action.configure(
                mTabModelSupplier, mSelectionDelegate, mActionDelegate, TabListLayoutType.FLAT);

        assertTrue(action instanceof TabListEditorAddToGroupAction);
        assertEquals(
                R.plurals.add_tab_to_group_menu_item,
                action.getPropertyModel().get(TabListEditorActionProperties.TITLE_RESOURCE_ID));

        @StringRes
        int resId =
                action.getPropertyModel()
                        .get(TabListEditorActionProperties.CONTENT_DESCRIPTION_RESOURCE_ID);
        assertEquals(R.plurals.accessibility_add_tab_to_group_menu_item, resId);
        assertEquals(
                MENU_ONLY, action.getPropertyModel().get(TabListEditorActionProperties.SHOW_MODE));
        assertEquals(
                TEXT, action.getPropertyModel().get(TabListEditorActionProperties.BUTTON_TYPE));
        assertEquals(
                START, action.getPropertyModel().get(TabListEditorActionProperties.ICON_POSITION));
        assertNotNull(action.getPropertyModel().get(TabListEditorActionProperties.ICON));
    }

    @Test
    public void testCreateAction_NoTabGroups() {
        TabListEditorAction action =
                TabListEditorAddToGroupAction.createAction(
                        mActivity,
                        mTabGroupCreationDialogManager,
                        MENU_ONLY,
                        TEXT,
                        START,
                        SupplierUtils.ofNull());
        when(mTabModel.getTabGroupCount()).thenReturn(0);
        when(mTabModel.containsTabGroup(any())).thenReturn(false);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);
        action.configure(
                mTabModelSupplier, mSelectionDelegate, mActionDelegate, TabListLayoutType.FLAT);

        assertTrue(action instanceof TabListEditorAddToGroupAction);
        assertEquals(
                R.plurals.add_tab_to_new_group_menu_item,
                action.getPropertyModel().get(TabListEditorActionProperties.TITLE_RESOURCE_ID));

        @StringRes
        int resId =
                action.getPropertyModel()
                        .get(TabListEditorActionProperties.CONTENT_DESCRIPTION_RESOURCE_ID);
        assertEquals(R.plurals.accessibility_add_tab_to_new_group_menu_item, resId);
        assertEquals(
                MENU_ONLY, action.getPropertyModel().get(TabListEditorActionProperties.SHOW_MODE));
        assertEquals(
                TEXT, action.getPropertyModel().get(TabListEditorActionProperties.BUTTON_TYPE));
        assertEquals(
                START, action.getPropertyModel().get(TabListEditorActionProperties.ICON_POSITION));
        assertNotNull(action.getPropertyModel().get(TabListEditorActionProperties.ICON));
    }

    @Test
    public void testOnSelectionStateChange() {
        List<TabListEditorItemSelectionId> itemIds =
                new ArrayList<>(
                        Arrays.asList(
                                TabListEditorItemSelectionId.createTabId(1),
                                TabListEditorItemSelectionId.createTabId(2)));
        when(mSelectionDelegate.getSelectedItems()).thenReturn(new HashSet<>(itemIds));
        when(mSelectionDelegate.getSelectedItemsAsList()).thenReturn(itemIds);
        mAction.configure(
                mTabModelSupplier, mSelectionDelegate, mActionDelegate, TabListLayoutType.FLAT);

        assertTrue(mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        assertEquals(2, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));

        itemIds.clear();
        when(mSelectionDelegate.getSelectedItems()).thenReturn(new HashSet<>(itemIds));
        when(mSelectionDelegate.getSelectedItemsAsList()).thenReturn(itemIds);
        mAction.onSelectionStateChange(itemIds);

        assertFalse(mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        assertEquals(0, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));
    }

    @Test
    public void testOnSelectionStateChange_sharedGroupSelected() {
        List<TabListEditorItemSelectionId> itemIds =
                new ArrayList<>(
                        Arrays.asList(
                                TabListEditorItemSelectionId.createTabId(1),
                                TabListEditorItemSelectionId.createTabId(2)));
        when(mTab1.getTabGroupId()).thenReturn(mTabGroupId);

        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.collaborationId = "collaborationId";

        when(mTabGroupSyncService.getGroup(new LocalTabGroupId(mTabGroupId)))
                .thenReturn(savedTabGroup);
        when(mSelectionDelegate.getSelectedItems()).thenReturn(new HashSet<>(itemIds));
        when(mSelectionDelegate.getSelectedItemsAsList()).thenReturn(itemIds);
        mAction.configure(
                mTabModelSupplier, mSelectionDelegate, mActionDelegate, TabListLayoutType.FLAT);

        assertFalse(mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        assertEquals(2, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));

        itemIds.clear();
        when(mSelectionDelegate.getSelectedItems()).thenReturn(new HashSet<>(itemIds));
        when(mSelectionDelegate.getSelectedItemsAsList()).thenReturn(itemIds);
        mAction.onSelectionStateChange(itemIds);

        assertFalse(mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        assertEquals(0, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));
    }

    @Test
    public void testOnSelectionStateChange_groupedTabGroupId_checksSharedAndClosingTabs() {
        when(mTab1.getTabGroupId()).thenReturn(mTabGroupId);
        when(mTab2.getTabGroupId()).thenReturn(mTabGroupId);
        when(mTab2.isClosing()).thenReturn(true);
        when(mTabModel.getTabsInGroup(mTabGroupId)).thenReturn(List.of(mTab1, mTab2));
        when(mTabModel.getTabCountForGroup(mTabGroupId)).thenReturn(2);

        List<TabListEditorItemSelectionId> itemIds =
                List.of(TabListEditorItemSelectionId.createTabGroupId(mTabGroupId));
        when(mSelectionDelegate.getSelectedItems()).thenReturn(new HashSet<>(itemIds));
        when(mSelectionDelegate.getSelectedItemsAsList()).thenReturn(itemIds);
        mAction.configure(
                mTabModelSupplier, mSelectionDelegate, mActionDelegate, TabListLayoutType.GROUPED);

        assertTrue(mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
        assertEquals(2, mAction.getPropertyModel().get(TabListEditorActionProperties.ITEM_COUNT));

        // When every tab in the selected group is closing, the action is disabled.
        when(mTab1.isClosing()).thenReturn(true);
        mAction.onSelectionStateChange(itemIds);
        assertFalse(mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));

        // When a non-closing tab in the group is part of a shared group, the action is disabled.
        when(mTab1.isClosing()).thenReturn(false);
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.collaborationId = "collaborationId";
        when(mTabGroupSyncService.getGroup(new LocalTabGroupId(mTabGroupId)))
                .thenReturn(savedTabGroup);
        mAction.onSelectionStateChange(itemIds);
        assertFalse(mAction.getPropertyModel().get(TabListEditorActionProperties.ENABLED));
    }

    @Test
    public void testPerformAction() {
        List<Tab> tabs = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        when(mTabModel.getTabGroupCount()).thenReturn(1);

        assertTrue(mAction.performAction(tabs, Collections.emptyList()));
        verify(mCoordinator).showBottomSheet(tabs);
        verify(mTabGroupCreationDialogManager, never()).showDialog(any(), any());
    }

    @Test
    public void testPerformAction_NoTabGroups() {
        List<Tab> tabs = new ArrayList<>(Arrays.asList(mTab1, mTab2));
        when(mTab1.getTabGroupId()).thenReturn(mTabGroupId);
        when(mTabModel.getTabGroupCount()).thenReturn(0);
        when(mTabModel.containsTabGroup(any())).thenReturn(false);
        when(mTabGroupSyncService.getAllGroupIds()).thenReturn(new String[0]);

        assertTrue(mAction.performAction(tabs, Collections.emptyList()));
        verify(mTabModel).mergeListOfTabsToGroup(eq(tabs), eq(mTab1), anyInt());
        verify(mTabGroupCreationDialogManager).showDialog(eq(mTabGroupId), eq(mTabModel));
        verify(mCoordinator, never()).showBottomSheet(tabs);
    }

    @Test(expected = AssertionError.class)
    public void testPerformAction_NoTabs() {
        mAction.performAction(Collections.emptyList(), Collections.emptyList());
    }

    @Test
    public void testPerformAction_forwardsUiActionHandler() {
        when(mFactory.create(
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        any(),
                        anyBoolean(),
                        anyBoolean(),
                        any(),
                        any()))
                .thenReturn(mCoordinator);
        when(mTabModel.getProfile()).thenReturn(mProfile);

        TabListEditorAddToGroupAction action =
                new TabListEditorAddToGroupAction(
                        mActivity,
                        mTabGroupCreationDialogManager,
                        MENU_ONLY,
                        TEXT,
                        START,
                        mDrawable,
                        mFactory,
                        () -> mTabGroupUiActionHandler);
        action.configure(
                mTabModelSupplier, mSelectionDelegate, mActionDelegate, TabListLayoutType.FLAT);

        List<TabListEditorItemSelectionId> itemIds =
                List.of(TabListEditorItemSelectionId.createTabId(1));
        when(mSelectionDelegate.getSelectedItems()).thenReturn(new HashSet<>(itemIds));
        when(mSelectionDelegate.getSelectedItemsAsList()).thenReturn(itemIds);
        when(mTab1.getTabGroupId()).thenReturn(null);

        List<Tab> tabs = new ArrayList<>(Arrays.asList(mTab1));
        assertTrue(action.performAction(tabs, Collections.emptyList()));
        verify(mFactory)
                .create(
                        eq(mActivity),
                        eq(mProfile),
                        any(),
                        isNull(),
                        eq(mTabModel),
                        any(),
                        eq(true),
                        eq(true),
                        any(),
                        eq(mTabGroupUiActionHandler));
    }

    @Test
    public void testShouldHideEditorAfterAction() {
        assertTrue(mAction.shouldHideEditorAfterAction());
    }
}
