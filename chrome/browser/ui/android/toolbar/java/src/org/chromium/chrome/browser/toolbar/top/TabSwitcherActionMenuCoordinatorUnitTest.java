// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.top;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.view.View.OnLongClickListener;
import android.widget.ListAdapter;
import android.widget.ListView;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Callback;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.chrome.browser.toolbar.top.TabSwitcherActionMenuCoordinator.MenuItemType;
import org.chromium.chrome.browser.toolbar.top.TabSwitcherActionMenuCoordinator.TabGroupExistenceChecker;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListSectionDividerProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;

import java.util.List;

/** Unit tests for {@link TabSwitcherActionMenuCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
public class TabSwitcherActionMenuCoordinatorUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenario =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private Profile mProfile;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private TabModel mIncognitoTabModel;
    @Mock private TabModel mNormalTabModel;
    @Mock private Callback<Integer> mOnItemClickedCallback;
    @Mock private Tracker mTracker;
    @Mock private Tab mTab;
    @Mock private TabGroupExistenceChecker mTabGroupExistenceChecker;

    private Context mContext;
    private ListMenuButton mAnchorView;
    private final SettableMonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier =
            ObservableSuppliers.createMonotonic();
    private final SettableMonotonicObservableSupplier<Tab> mCurrentTabSupplier =
            ObservableSuppliers.createMonotonic();
    private TabSwitcherActionMenuCoordinator mCoordinator;

    @Before
    public void setUp() {
        mTabModelSelectorSupplier.set(mTabModelSelector);
        mCurrentTabSupplier.set(mTab);
        mActivityScenario
                .getScenario()
                .onActivity(
                        activity -> {
                            activity.setTheme(R.style.Theme_BrowserUI_DayNight);
                            mContext = activity;
                            mAnchorView = new ListMenuButton(activity, null);
                            activity.setContentView(mAnchorView);
                        });

        TrackerFactory.setTrackerForTests(mTracker);
        IncognitoUtils.setEnabledForTesting(true);
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);

        when(mTabModelSelector.getModel(true)).thenReturn(mIncognitoTabModel);
        when(mTabModelSelector.getModel(false)).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mNormalTabModel);
        when(mTabModelSelector.getCurrentTabSupplier()).thenReturn(mCurrentTabSupplier);

        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mNormalTabModel.isTabStateInitialized()).thenReturn(true);

        mCoordinator =
                new TabSwitcherActionMenuCoordinator(
                        mProfile, mTabModelSelectorSupplier, mTabGroupExistenceChecker);
    }

    @Test
    public void testCreateOnLongClickListener() {
        UserActionTester userActionTester = new UserActionTester();
        try {
            OnLongClickListener listener =
                    TabSwitcherActionMenuCoordinator.createOnLongClickListener(
                            mOnItemClickedCallback,
                            mProfile,
                            mTabModelSelectorSupplier,
                            mTabGroupExistenceChecker);
            assertNotNull(listener);

            mCoordinator = spy(mCoordinator);
            ModelList modelList = new ModelList();
            doReturn(modelList).when(mCoordinator).buildMenuItems();

            listener =
                    TabSwitcherActionMenuCoordinator.createOnLongClickListener(
                            mCoordinator, mProfile, mOnItemClickedCallback);
            assertTrue(listener.onLongClick(mAnchorView));

            verify(mCoordinator).buildMenuItems();
            verify(mCoordinator)
                    .displayMenu(
                            eq(mAnchorView.getContext()), eq(mAnchorView), eq(modelList), any());
            verify(mTracker).notifyEvent("tab_switcher_button_long_clicked");
            assertEquals(
                    List.of("MobileToolbarTabSwitcherLongPress"), userActionTester.getActions());
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    public void testDisplayMenu() {
        ModelList modelList = new ModelList();
        mCoordinator.displayMenu(mContext, mAnchorView, modelList, mOnItemClickedCallback);
        assertNotNull(mCoordinator.getContentView());
        assertTrue(mAnchorView.getHost().isMenuShowing());
    }

    @Test
    public void testRecordUserActions_NewWindowAndNewIncognitoWindow() {
        UserActionTester userActionTester = new UserActionTester();
        try {
            OnLongClickListener listener =
                    TabSwitcherActionMenuCoordinator.createOnLongClickListener(
                            mCoordinator, mProfile, mOnItemClickedCallback);

            showMenuAndClickItem(listener, R.id.new_window_menu_id);
            assertEquals(1, userActionTester.getActionCount("MobileMenuNewWindow.LongTapMenu"));
            assertEquals(
                    0, userActionTester.getActionCount("MobileMenuNewIncognitoWindow.LongTapMenu"));
            verify(mOnItemClickedCallback).onResult(R.id.new_window_menu_id);

            showMenuAndClickItem(listener, R.id.new_incognito_window_menu_id);
            assertEquals(
                    1, userActionTester.getActionCount("MobileMenuNewIncognitoWindow.LongTapMenu"));
            verify(mOnItemClickedCallback).onResult(R.id.new_incognito_window_menu_id);
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testBuildMenuItems_NormalMode_NoIncognitoTabs_NoGroups() {
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mNormalTabModel.getTabGroupCount()).thenReturn(0);

        ModelList items = mCoordinator.buildMenuItems();
        assertEquals(5, items.size());

        // Close, Divider, New Tab, New Incognito
        assertEquals(R.id.close_tab, getMenuItemId(items, 0));
        assertEquals(MenuItemType.DIVIDER, items.get(1).type);
        assertEquals(R.id.new_tab_menu_id, getMenuItemId(items, 2));
        assertEquals(R.id.new_incognito_tab_menu_id, getMenuItemId(items, 3));
        assertEquals(R.id.add_tab_to_new_group_menu_id, getMenuItemId(items, 4));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testBuildMenuItems_NormalMode_WithIncognitoTabs_NoGroups_MigrationOff() {
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);
        when(mIncognitoTabModel.getCount()).thenReturn(1);
        when(mNormalTabModel.getTabGroupCount()).thenReturn(0);

        ModelList items = mCoordinator.buildMenuItems();
        assertEquals(5, items.size());

        // Close, Divider, New Tab, New Incognito
        assertEquals(R.id.close_tab, getMenuItemId(items, 0));
        assertEquals(MenuItemType.DIVIDER, items.get(1).type);
        assertEquals(R.id.new_tab_menu_id, getMenuItemId(items, 2));
        assertEquals(R.id.new_incognito_tab_menu_id, getMenuItemId(items, 3));
        assertEquals(R.id.add_tab_to_new_group_menu_id, getMenuItemId(items, 4));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testBuildMenuItems_IncognitoMode_WithIncognitoTabs_NoGroups_MigrationOff() {
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(true);
        when(mIncognitoTabModel.getCount()).thenReturn(1);
        when(mNormalTabModel.getTabGroupCount()).thenReturn(0);

        ModelList items = mCoordinator.buildMenuItems();

        // Close tab, Divider, New tab, New Incognito tab, Add tab to new group
        assertEquals(5, items.size());
        assertEquals(R.id.close_tab, getMenuItemId(items, 0));
        assertEquals(MenuItemType.DIVIDER, items.get(1).type);
        assertEquals(R.id.new_tab_menu_id, getMenuItemId(items, 2));
        assertEquals(R.id.new_incognito_tab_menu_id, getMenuItemId(items, 3));
        assertEquals(R.id.add_tab_to_new_group_menu_id, getMenuItemId(items, 4));
    }

    @Test
    public void testBuildMenuItems_IncognitoMode_WithIncognitoTabs_NoGroups_MigrationOn() {
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(true);
        when(mIncognitoTabModel.getCount()).thenReturn(1);
        when(mNormalTabModel.getTabGroupCount()).thenReturn(0);

        ModelList items = mCoordinator.buildMenuItems();

        // Close tab, Close all Incognito tabs, Divider
        // New Incognito tab, New window, New Incognito window, Add tab to new group
        assertEquals(7, items.size());
        assertEquals(R.id.close_tab, getMenuItemId(items, 0));
        assertEquals(R.id.close_all_incognito_tabs_menu_id, getMenuItemId(items, 1));
        assertEquals(MenuItemType.DIVIDER, items.get(2).type);
        assertEquals(R.id.new_incognito_tab_menu_id, getMenuItemId(items, 3));
        assertEquals(R.id.new_window_menu_id, getMenuItemId(items, 4));
        assertEquals(R.id.new_incognito_window_menu_id, getMenuItemId(items, 5));
        assertEquals(R.id.add_tab_to_new_group_menu_id, getMenuItemId(items, 6));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testBuildMenuItems_NormalMode_TabGroupsExist() {
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mNormalTabModel.getTabGroupCount()).thenReturn(1);
        when(mNormalTabModel.isTabStateInitialized()).thenReturn(true);
        when(mTabGroupExistenceChecker.hasOtherTabGroups(mNormalTabModel, null)).thenReturn(true);

        ModelList items = mCoordinator.buildMenuItems();

        // Close, Divider, New Tab, New Incognito, Add to Group.
        assertEquals(5, items.size());
        assertEquals(R.id.add_tab_to_group_menu_id, getMenuItemId(items, 4));
        verify(mTabGroupExistenceChecker).hasOtherTabGroups(mNormalTabModel, null);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testBuildMenuItems_HasOtherTabGroupsFalse_AddsToNewGroup() {
        when(mTab.getTabGroupId()).thenReturn(null);
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mNormalTabModel.isTabStateInitialized()).thenReturn(true);
        when(mTabGroupExistenceChecker.hasOtherTabGroups(mNormalTabModel, null)).thenReturn(false);

        ModelList items = mCoordinator.buildMenuItems();

        assertEquals(5, items.size());
        assertEquals(R.id.add_tab_to_new_group_menu_id, getMenuItemId(items, 4));
        assertEquals(
                R.string.menu_add_tab_to_new_group,
                items.get(4).model.get(ListMenuItemProperties.TITLE_ID));
        verify(mTabGroupExistenceChecker).hasOtherTabGroups(mNormalTabModel, null);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testBuildMenuItems_HasOtherTabGroupsTrue_TabNotInGroup_AddsToGroup() {
        when(mTab.getTabGroupId()).thenReturn(null);
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mNormalTabModel.isTabStateInitialized()).thenReturn(true);
        when(mTabGroupExistenceChecker.hasOtherTabGroups(mNormalTabModel, null)).thenReturn(true);

        ModelList items = mCoordinator.buildMenuItems();

        assertEquals(5, items.size());
        assertEquals(R.id.add_tab_to_group_menu_id, getMenuItemId(items, 4));
        assertEquals(
                R.string.menu_add_tab_to_group,
                items.get(4).model.get(ListMenuItemProperties.TITLE_ID));
        verify(mTabGroupExistenceChecker).hasOtherTabGroups(mNormalTabModel, null);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testBuildMenuItems_HasOtherTabGroupsTrue_TabInGroup_MovesTabToGroup() {
        TabGroupId groupId = TabGroupId.generateNew();
        when(mTab.getTabGroupId()).thenReturn(groupId);
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mNormalTabModel.isTabStateInitialized()).thenReturn(true);
        when(mTabGroupExistenceChecker.hasOtherTabGroups(mNormalTabModel, groupId))
                .thenReturn(true);

        ModelList items = mCoordinator.buildMenuItems();

        assertEquals(5, items.size());
        assertEquals(R.id.add_tab_to_group_menu_id, getMenuItemId(items, 4));
        assertEquals(
                R.string.menu_move_tab_to_group,
                items.get(4).model.get(ListMenuItemProperties.TITLE_ID));
        verify(mTabGroupExistenceChecker).hasOtherTabGroups(mNormalTabModel, groupId);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testBuildMenuItems_SingleGroup_TabInGroup_HasOtherTabGroupsFalse_AddsToNewGroup() {
        TabGroupId groupId = TabGroupId.generateNew();
        when(mTab.getTabGroupId()).thenReturn(groupId);
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mNormalTabModel.isTabStateInitialized()).thenReturn(true);
        when(mTabGroupExistenceChecker.hasOtherTabGroups(mNormalTabModel, groupId))
                .thenReturn(false);

        ModelList items = mCoordinator.buildMenuItems();

        assertEquals(5, items.size());
        assertEquals(R.id.add_tab_to_new_group_menu_id, getMenuItemId(items, 4));
        assertEquals(
                R.string.menu_add_tab_to_new_group,
                items.get(4).model.get(ListMenuItemProperties.TITLE_ID));
        verify(mTabGroupExistenceChecker).hasOtherTabGroups(mNormalTabModel, groupId);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testBuildMenuItems_NormalMode_NoTabGroups() {
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(true);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mNormalTabModel.getTabGroupCount()).thenReturn(0);
        when(mNormalTabModel.isTabStateInitialized()).thenReturn(true);
        when(mTabGroupExistenceChecker.hasOtherTabGroups(mNormalTabModel, null)).thenReturn(false);

        ModelList items = mCoordinator.buildMenuItems();

        // Close, Divider, New Tab, New Incognito, Add to New Group.
        assertEquals(5, items.size());
        assertEquals(R.id.add_tab_to_new_group_menu_id, getMenuItemId(items, 4));
        verify(mTabGroupExistenceChecker).hasOtherTabGroups(mNormalTabModel, null);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.ANDROID_OPEN_INCOGNITO_AS_WINDOW)
    public void testBuildMenuItems_NormalMode_BeforeTabModelInit() {
        when(mTabModelSelector.isIncognitoBrandedModelSelected()).thenReturn(false);
        when(mTabModelSelector.isTabStateInitialized()).thenReturn(false);
        when(mIncognitoTabModel.getCount()).thenReturn(0);
        when(mNormalTabModel.getTabGroupCount()).thenReturn(-1);
        when(mNormalTabModel.isTabStateInitialized()).thenReturn(false);

        ModelList items = mCoordinator.buildMenuItems();

        // Close, Divider, New Tab, New Incognito.
        assertEquals(4, items.size());
    }

    @Test
    public void testBuildListItemByMenuItemType_CloseTab() {
        ListItem item = mCoordinator.buildListItemByMenuItemType(MenuItemType.CLOSE_TAB);
        assertEquals(R.string.close_tab, item.model.get(ListMenuItemProperties.TITLE_ID));
        assertEquals(R.id.close_tab, item.model.get(ListMenuItemProperties.MENU_ITEM_ID));
    }

    @Test
    public void testBuildListItemByMenuItemType_NewTab() {
        ListItem item = mCoordinator.buildListItemByMenuItemType(MenuItemType.NEW_TAB);
        assertEquals(R.string.menu_new_tab, item.model.get(ListMenuItemProperties.TITLE_ID));
        assertEquals(R.id.new_tab_menu_id, item.model.get(ListMenuItemProperties.MENU_ITEM_ID));
    }

    @Test
    public void testBuildListItemByMenuItemType_NewIncognitoTab_Enabled() {
        ListItem item = mCoordinator.buildListItemByMenuItemType(MenuItemType.NEW_INCOGNITO_TAB);
        assertEquals(
                R.string.menu_new_incognito_tab, item.model.get(ListMenuItemProperties.TITLE_ID));
        assertEquals(
                R.id.new_incognito_tab_menu_id,
                item.model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertTrue(item.model.get(ListMenuItemProperties.ENABLED));
    }

    @Test
    public void testBuildListItemByMenuItemType_NewIncognitoTab_Disabled() {
        IncognitoUtils.setEnabledForTesting(false);
        ListItem item = mCoordinator.buildListItemByMenuItemType(MenuItemType.NEW_INCOGNITO_TAB);
        assertEquals(
                R.string.menu_new_incognito_tab, item.model.get(ListMenuItemProperties.TITLE_ID));
        assertEquals(
                R.id.new_incognito_tab_menu_id,
                item.model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertFalse(item.model.get(ListMenuItemProperties.ENABLED));
    }

    @Test
    public void testBuildListItemByMenuItemType_CloseAllIncognito() {
        ListItem item =
                mCoordinator.buildListItemByMenuItemType(MenuItemType.CLOSE_ALL_INCOGNITO_TABS);
        assertEquals(
                R.string.menu_close_all_incognito_tabs,
                item.model.get(ListMenuItemProperties.TITLE_ID));
        assertEquals(
                R.id.close_all_incognito_tabs_menu_id,
                item.model.get(ListMenuItemProperties.MENU_ITEM_ID));
    }

    @Test
    public void testBuildListItemByMenuItemType_AddToGroup() {
        when(mTab.getTabGroupId()).thenReturn(null);

        ListItem item = mCoordinator.buildListItemByMenuItemType(MenuItemType.ADD_TAB_TO_GROUP);
        assertEquals(
                R.string.menu_add_tab_to_group, item.model.get(ListMenuItemProperties.TITLE_ID));
        assertEquals(
                R.id.add_tab_to_group_menu_id, item.model.get(ListMenuItemProperties.MENU_ITEM_ID));
    }

    @Test
    public void testBuildListItemByMenuItemType_MoveTabToGroup() {
        when(mTab.getTabGroupId()).thenReturn(TabGroupId.generateNew());

        ListItem item = mCoordinator.buildListItemByMenuItemType(MenuItemType.ADD_TAB_TO_GROUP);
        assertEquals(
                R.string.menu_move_tab_to_group, item.model.get(ListMenuItemProperties.TITLE_ID));
        assertEquals(
                R.id.add_tab_to_group_menu_id, item.model.get(ListMenuItemProperties.MENU_ITEM_ID));
    }

    @Test
    public void testBuildListItemByMenuItemType_AddToNewGroup() {
        ListItem item = mCoordinator.buildListItemByMenuItemType(MenuItemType.ADD_TAB_TO_NEW_GROUP);
        assertEquals(
                R.string.menu_add_tab_to_new_group,
                item.model.get(ListMenuItemProperties.TITLE_ID));
        assertEquals(
                R.id.add_tab_to_new_group_menu_id,
                item.model.get(ListMenuItemProperties.MENU_ITEM_ID));
    }

    @Test
    public void testBuildListItemByMenuItemType_Divider() {
        when(mProfile.isIncognitoBranded()).thenReturn(false);
        ListItem item = mCoordinator.buildListItemByMenuItemType(MenuItemType.DIVIDER);
        item.model.containsKey(ListSectionDividerProperties.COLOR_ID);
    }

    private static int getMenuItemId(ModelList items, int index) {
        return items.get(index).model.get(ListMenuItemProperties.MENU_ITEM_ID);
    }

    private void showMenuAndClickItem(OnLongClickListener listener, int menuItemId) {
        assertTrue(listener.onLongClick(mAnchorView));
        ListView menuList = mCoordinator.getContentView().findViewById(R.id.menu_list);
        assertNotNull(menuList);

        ListAdapter adapter = menuList.getAdapter();
        for (int i = 0; i < adapter.getCount(); i++) {
            if (adapter.getItemId(i) == menuItemId) {
                assertTrue(adapter.getView(i, null, menuList).performClick());
                return;
            }
        }
        throw new AssertionError("Menu item not found: " + menuItemId);
    }
}
