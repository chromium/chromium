// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.chrome.browser.multiwindow.InstanceInfo.Type.CURRENT;
import static org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType.ACTIVE;
import static org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType.OFF_THE_RECORD;
import static org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType.REGULAR;
import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.UNSET_TAB_GROUP_TITLE;
import static org.chromium.ui.listmenu.ListMenuItemProperties.TITLE;
import static org.chromium.ui.listmenu.ListMenuSubmenuItemProperties.SUBMENU_PROVIDER;

import android.app.Activity;
import android.os.Looper;
import android.os.SystemClock;
import android.view.LayoutInflater;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.EditText;
import android.widget.ListAdapter;
import android.widget.ListView;

import androidx.annotation.IdRes;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.compositor.overlays.strip.TabContextMenuCoordinator.TabStripLayoutType;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.InstanceInfo;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.preferences.ProfilePreferenceKeys;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.browser.tasks.tab_management.TabOverflowMenuCoordinator.OnItemClickedCallback;
import org.chromium.chrome.browser.tasks.tab_management.color_picker.TabGroupColorPickerContainer;
import org.chromium.chrome.browser.tasks.tab_management.color_picker.TabGroupColorPickerCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.browser_ui.util.motion.MotionEventTestUtils;
import org.chromium.components.browser_ui.widget.list_view.FakeListViewTouchTracker;
import org.chromium.components.browser_ui.widget.list_view.ListViewTouchTracker;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.ServiceStatus;
import org.chromium.components.data_sharing.member_role.MemberRole;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tab_groups.TabGroupsFeatureMap;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.Clipboard;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListMenuUtils;
import org.chromium.ui.listmenu.ListSectionDividerProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.RectProvider;
import org.chromium.url.GURL;

import java.lang.ref.WeakReference;
import java.util.Arrays;
import java.util.List;
import java.util.Set;
import java.util.concurrent.TimeUnit;
import java.util.function.BiConsumer;

/** Unit tests for {@link TabGroupContextMenuCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({
    ChromeFeatureList.DATA_SHARING,
    ChromeFeatureList.TAB_GROUP_CONTEXT_MENU_LIVE_TITLE_UPDATE
})
@DisableFeatures({TabGroupsFeatureMap.UPDATE_TAB_GROUP_COLORS})
public class TabGroupContextMenuCoordinatorUnitTest {
    private static final int TAB_ID = 1;
    private static final TabGroupId TAB_GROUP_ID = TabGroupId.generateNew();
    private static final String COLLABORATION_ID = "CollaborationId";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    private TabGroupContextMenuCoordinator mTabGroupContextMenuCoordinator;
    private OnItemClickedCallback<TabGroupId> mOnItemClickedCallback;
    private MockTabModel mTabModel;
    private View mMenuView;
    private final SavedTabGroup mSavedTabGroup = new SavedTabGroup();

    // Tab state
    @Mock private TabRemover mTabRemover;
    @Mock private TabUngrouper mTabUngrouper;
    @Mock private TabCreator mTabCreator;

    // Share state
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private CollaborationService mCollaborationService;
    @Mock private ServiceStatus mServiceStatus;
    @Mock private DataSharingTabManager mDataSharingTabManager;
    @Mock private Clipboard mClipboard;

    // Window state
    private static final GURL EXAMPLE_URL = new GURL("https://example.com");
    private static final int INSTANCE_ID_1 = 5;
    private static final int INSTANCE_ID_2 = 6;
    private static final String WINDOW_TITLE_1 = "Window Title 1";
    private static final String WINDOW_TITLE_2 = "Window Title 2";
    private static final String INCOGNITO_WINDOW_TITLE = "Incognito Window";
    private static final int TASK_ID = 7;
    private static final int NUM_TABS = 1;
    private static final int NUM_INCOGNITO_TABS = 0;
    private static final long LAST_ACCESSED_TIME = 100L;
    private static final InstanceInfo INSTANCE_INFO_1 =
            new InstanceInfo(
                    INSTANCE_ID_1,
                    TASK_ID,
                    CURRENT,
                    EXAMPLE_URL.toString(),
                    WINDOW_TITLE_1,
                    /* customTitle= */ null,
                    NUM_TABS,
                    NUM_INCOGNITO_TABS,
                    /* isIncognitoSelected= */ false,
                    LAST_ACCESSED_TIME,
                    /* closureTime= */ 0);

    private static final InstanceInfo INSTANCE_INFO_2 =
            new InstanceInfo(
                    INSTANCE_ID_2,
                    TASK_ID,
                    CURRENT,
                    EXAMPLE_URL.toString(),
                    WINDOW_TITLE_2,
                    /* customTitle= */ null,
                    NUM_TABS,
                    NUM_INCOGNITO_TABS,
                    /* isIncognitoSelected= */ false,
                    LAST_ACCESSED_TIME,
                    /* closureTime= */ 0);

    private static final InstanceInfo INSTANCE_INFO_INCOGNITO =
            new InstanceInfo(
                    INSTANCE_ID_2,
                    TASK_ID,
                    CURRENT,
                    EXAMPLE_URL.toString(),
                    INCOGNITO_WINDOW_TITLE,
                    /* customTitle= */ null,
                    NUM_TABS,
                    NUM_INCOGNITO_TABS,
                    /* isIncognitoSelected= */ true,
                    LAST_ACCESSED_TIME,
                    /* closureTime= */ 0);

    // Other dependencies
    @Mock private Profile mProfile;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private KeyboardVisibilityDelegate mKeyboardVisibilityDelegate;
    @Mock private WeakReference<Activity> mWeakReferenceActivity;
    @Mock private MultiInstanceManager mMultiInstanceManager;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    @Mock private BiConsumer<TabGroupId, Boolean> mReorderFunction;
    @Mock private TabListDataProvider mDataProvider;
    private Activity mActivity;
    private List<Tab> mTabsInGroup;
    private UserActionTester mUserActionTester;

    @Before
    public void setUp() {
        mUserActionTester = new UserActionTester();
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        CollaborationServiceFactory.setForTesting(mCollaborationService);
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(true);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);

        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        mActivity = activity;
        activity.setTheme(R.style.Theme_Chromium_Activity);
        LayoutInflater inflater = LayoutInflater.from(activity);
        mMenuView = inflater.inflate(R.layout.tab_strip_group_menu_layout, null);
        when(mWindowAndroid.getActivity()).thenReturn(mWeakReferenceActivity);
        when(mWeakReferenceActivity.get()).thenReturn(activity);
        mTabModel = spy(new MockTabModel(mProfile, null));
        mTabModel.addTab(0);
        mTabModel.setIndex(0, TabSelectionType.FROM_NEW);
        mTabModel.setTabRemoverForTesting(mTabRemover);
        mTabModel.setTabCreatorForTesting(mTabCreator);
        mTabsInGroup = setUpTabsInGroup();
        when(mProfile.isOffTheRecord()).thenReturn(true);
        mSavedTabGroup.collaborationId = COLLABORATION_ID;
        initializeCoordinatorForTesting(TabStripLayoutType.HORIZONTAL);
        // Set group ids manually to bypass showMenu() call.
        mTabGroupContextMenuCoordinator.setGroupDataForTesting(TAB_GROUP_ID);
    }

    @After
    public void tearDown() {
        mUserActionTester.tearDown();
        mTabGroupContextMenuCoordinator.destroyMenuForTesting();
    }

    private void initializeCoordinatorForTesting(@TabStripLayoutType int layout) {
        initializeCoordinatorWithDataProviderForTesting(layout, /* dataProvider= */ null);
    }

    private void initializeCoordinatorWithDataProviderForTesting(
            @TabStripLayoutType int layout, @Nullable TabListDataProvider dataProvider) {
        if (mTabGroupContextMenuCoordinator != null) {
            mTabGroupContextMenuCoordinator.destroyMenuForTesting();
            mTabGroupContextMenuCoordinator.destroy();
        }
        mOnItemClickedCallback =
                TabGroupContextMenuCoordinator.getMenuItemClickedCallback(
                        mActivity,
                        () -> mTabModel,
                        mMultiInstanceManager,
                        mDataSharingTabManager,
                        TabClosingSource.TABLET_TAB_STRIP,
                        layout,
                        dataProvider);
        mTabGroupContextMenuCoordinator =
                TabGroupContextMenuCoordinator.createContextMenuCoordinator(
                        mTabModel,
                        mMultiInstanceManager,
                        mWindowAndroid,
                        mDataSharingTabManager,
                        mReorderFunction,
                        TabClosingSource.TABLET_TAB_STRIP,
                        layout,
                        /* onMenuDismissedCallback= */ null,
                        dataProvider);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    @SuppressWarnings("DirectInvocationOnMock")
    public void testListMenuItems() {
        setUpShowMenuMocks();
        mTabGroupContextMenuCoordinator.setTabGroupSyncServiceForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.getGroup(any(LocalTabGroupId.class))).thenReturn(null);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // Assert: verify number of items in the model list.
        assertEquals("Number of items in the list menu is incorrect", 8, modelList.size());

        // Assert: verify divider and normal menu items.
        verifyNormalListItems(modelList, 4);

        // Assert: verify share group menu item.
        assertEquals(
                R.id.share_group, modelList.get(3).model.get(ListMenuItemProperties.MENU_ITEM_ID));

        // Assert: verify divider and delete group menu item.
        verifyDivider(modelList.get(6));
        assertEquals(
                R.id.delete_tab_group,
                modelList.get(7).model.get(ListMenuItemProperties.MENU_ITEM_ID));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testListMenuItems_Incognito() {
        setUpCustomViewMocks();
        MultiWindowUtils.setInstanceCountForTesting(1);
        when(mMultiInstanceManager.getInstanceInfo(ACTIVE)).thenReturn(List.of(INSTANCE_INFO_1));
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // Assert: verify number of items in the model list.
        assertEquals("Number of items in the list menu is incorrect", 5, modelList.size());

        // Assert: verify normal menu items.
        verifyNormalListItems(modelList, 3, /* isIncognito= */ true, List.of());
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testListMenuItems_Incognito_multipleWindows_IncognitoOnlyWindows() {
        setUpCustomViewMocks();
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        MultiWindowUtils.setInstanceCountForTesting(2);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(INSTANCE_ID_1);
        when(mMultiInstanceManager.getInstanceInfo(ACTIVE | OFF_THE_RECORD))
                .thenReturn(List.of(INSTANCE_INFO_1, INSTANCE_INFO_INCOGNITO));

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // Assert: verify number of items in the model list.
        assertEquals("Number of items in the list menu is incorrect", 5, modelList.size());

        // Assert: verify normal menu items.
        // Instance 1 should be filtered out because it is the current instance.
        // Only the incognito window should be available as a destination (the non-incognito windows
        // should be filtered out).
        verifyNormalListItems(
                modelList, 3, /* isIncognito= */ true, List.of(INCOGNITO_WINDOW_TITLE));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testListMenuItems_Incognito_multipleWindows_MixedIncognitoWindows() {
        setUpCustomViewMocks();
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(false);
        when(mTabModel.isIncognitoBranded()).thenReturn(true);
        MultiWindowUtils.setInstanceCountForTesting(2);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(INSTANCE_ID_1);
        when(mMultiInstanceManager.getInstanceInfo(ACTIVE))
                .thenReturn(List.of(INSTANCE_INFO_1, INSTANCE_INFO_2, INSTANCE_INFO_INCOGNITO));

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // Assert: verify number of items in the model list.
        assertEquals("Number of items in the list menu is incorrect", 5, modelList.size());

        // Assert: verify normal menu items.
        // All windows except the current window should be shown.
        verifyNormalListItems(
                modelList,
                3,
                /* isIncognito= */ true,
                List.of(WINDOW_TITLE_2, INCOGNITO_WINDOW_TITLE));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testListMenuItems_NonIncognitoOtr_FiltersRegularWindowsWithUnbrandedStyling() {
        setUpCustomViewMocks();
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        doReturn(true).when(mTabModel).isOffTheRecord();
        MultiWindowUtils.setInstanceCountForTesting(2);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(INSTANCE_ID_1);
        when(mMultiInstanceManager.getInstanceInfo(ACTIVE | OFF_THE_RECORD))
                .thenReturn(List.of(INSTANCE_INFO_1, INSTANCE_INFO_INCOGNITO));
        mTabGroupContextMenuCoordinator.setTabGroupSyncServiceForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.getGroup(any(LocalTabGroupId.class))).thenReturn(null);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        verify(mMultiInstanceManager).getInstanceInfo(ACTIVE | OFF_THE_RECORD);
        verify(mMultiInstanceManager, never()).getInstanceInfo(ACTIVE | REGULAR);
        assertEquals("Number of items in the list menu is incorrect", 5, modelList.size());
        verifyNormalListItems(
                modelList, 3, /* isIncognito= */ false, List.of(INCOGNITO_WINDOW_TITLE));
        for (int i = 0; i < modelList.size(); i++) {
            if (modelList.get(i).model.containsKey(ListMenuItemProperties.MENU_ITEM_ID)) {
                int menuItemId = modelList.get(i).model.get(ListMenuItemProperties.MENU_ITEM_ID);
                assertNotEquals(R.id.share_group, menuItemId);
                assertNotEquals(R.id.delete_tab_group, menuItemId);
            }
        }
        assertNotEquals(
                R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                modelList.get(4).model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.DATA_SHARING)
    @Feature("Tab Strip Group Context Menu")
    public void testListMenuItems_DataShareDisabled() {
        setUpCustomViewMocks();
        setUpMultiWindowMocks();
        when(mCollaborationService.getServiceStatus()).thenReturn(mServiceStatus);
        when(mServiceStatus.isAllowedToCreate()).thenReturn(false);
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        doReturn(false).when(mTabModel).isOffTheRecord();
        mTabGroupContextMenuCoordinator.setTabGroupSyncServiceForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.getGroup(any(LocalTabGroupId.class))).thenReturn(null);

        // Build custom view first to setup menu view.
        mTabGroupContextMenuCoordinator.buildCustomView(mMenuView, /* isIncognito= */ false);
        ModelList modelList = new ModelList();
        mTabGroupContextMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_ID);

        // Assert: verify number of items in the model list.
        assertEquals("Number of items in the list menu is incorrect", 7, modelList.size());

        // Assert: verify share group option does not show.
        for (int i = 0; i < modelList.size(); i++) {
            if (modelList.get(i).model.containsKey(ListMenuItemProperties.MENU_ITEM_ID)) {
                assertNotEquals(
                        R.id.share_group,
                        modelList.get(i).model.get(ListMenuItemProperties.MENU_ITEM_ID));
            }
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.DATA_SHARING)
    @Feature("Tab Strip Group Context Menu")
    public void testListMenuItems_belowApi31() {
        setUpCustomViewMocks();
        setUpCollaborationMocks();
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        doReturn(false).when(mTabModel).isOffTheRecord();
        // Build custom view first to setup menu view.
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        mTabGroupContextMenuCoordinator.buildCustomView(mMenuView, /* isIncognito= */ false);
        ModelList modelList = new ModelList();
        mTabGroupContextMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_ID);

        // Assert: verify move group option does not show.
        for (int i = 0; i < modelList.size(); i++) {
            if (modelList.get(i).model.containsKey(ListMenuItemProperties.MENU_ITEM_ID)) {
                assertNotEquals(
                        R.id.move_to_other_window_menu_id,
                        modelList.get(i).model.get(ListMenuItemProperties.MENU_ITEM_ID));
            }
        }
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testCustomMenuItems() {
        setUpCustomViewMocks();
        // Build custom view.
        mTabGroupContextMenuCoordinator.buildCustomView(mMenuView, /* isIncognito= */ false);

        // Verify text input layout.
        EditText groupTitleEditText =
                mTabGroupContextMenuCoordinator.getGroupTitleEditTextForTesting();
        assertNotNull(groupTitleEditText);

        // Verify color picker.
        TabGroupColorPickerCoordinator colorPickerCoordinator =
                mTabGroupContextMenuCoordinator.getTabGroupColorPickerCoordinatorForTesting();
        assertNotNull(colorPickerCoordinator);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testCollaborationMenuItems_Owner() {
        setUpShowMenuMocks();
        mTabGroupContextMenuCoordinator.setTabGroupSyncServiceForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.getGroup(any(LocalTabGroupId.class))).thenReturn(mSavedTabGroup);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(true);
        when(mCollaborationService.getCurrentUserRoleForGroup(COLLABORATION_ID))
                .thenReturn(MemberRole.OWNER);
        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // Assert: verify number of items in the model list.
        assertEquals("Number of items in the list menu is incorrect", 8, modelList.size());

        // Assert: verify collaboration menu items; shared group should not have the option to
        // ungroup.
        verifyCollaborationListItems(modelList, MemberRole.OWNER);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testCollaborationMenuItems_Member() {
        setUpShowMenuMocks();
        mTabGroupContextMenuCoordinator.setTabGroupSyncServiceForTesting(mTabGroupSyncService);
        when(mTabGroupSyncService.getGroup(any(LocalTabGroupId.class))).thenReturn(mSavedTabGroup);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(true);
        when(mCollaborationService.getCurrentUserRoleForGroup(COLLABORATION_ID))
                .thenReturn(MemberRole.MEMBER);
        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // Assert: verify number of items in the model list.
        assertEquals("Number of items in the list menu is incorrect", 8, modelList.size());

        // Assert: verify collaboration menu items; shared group should not have the option to
        // ungroup.
        verifyCollaborationListItems(modelList, MemberRole.MEMBER);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuItemClicked_Ungroup() {
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabUngrouper()).thenReturn(mTabUngrouper);
        // Verify tab group is ungrouped.
        mOnItemClickedCallback.onClick(
                R.id.ungroup_tab,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);
        verify(mTabUngrouper)
                .ungroupTabGroup(TAB_GROUP_ID, /* trailing= */ false, /* allowDialog= */ true);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuItemClicked_CloseGroup_NullListViewTouchTracker() {
        testItemClicked_CloseOrDeleteGroup(
                R.id.close_tab_group,
                /* listViewTouchTracker= */ null,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ true);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuItemClicked_CloseGroup_ClickWithTouch() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createTouchMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testItemClicked_CloseOrDeleteGroup(
                R.id.close_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ true);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuItemClicked_CloseGroup_ClickWithMouse() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createMouseMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testItemClicked_CloseOrDeleteGroup(
                R.id.close_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ false,
                /* shouldHideTabGroups= */ true);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuItemClicked_DeleteGroup_NullListViewTouchTracker() {
        testItemClicked_CloseOrDeleteGroup(
                R.id.delete_tab_group,
                /* listViewTouchTracker= */ null,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ false);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuItemClicked_DeleteGroup_ClickWithTouch() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createTouchMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testItemClicked_CloseOrDeleteGroup(
                R.id.delete_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ true,
                /* shouldHideTabGroups= */ false);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuItemClicked_DeleteGroup_ClickWithMouse() {
        long downMotionTime = SystemClock.uptimeMillis();
        FakeListViewTouchTracker listViewTouchTracker = new FakeListViewTouchTracker();
        listViewTouchTracker.setLastSingleTapUpInfo(
                MotionEventTestUtils.createMouseMotionInfo(
                        downMotionTime,
                        /* eventTime= */ downMotionTime + 50,
                        MotionEvent.ACTION_UP));

        testItemClicked_CloseOrDeleteGroup(
                R.id.delete_tab_group,
                listViewTouchTracker,
                /* shouldAllowUndo= */ false,
                /* shouldHideTabGroups= */ false);
    }

    private void testItemClicked_CloseOrDeleteGroup(
            @IdRes int menuId,
            @Nullable ListViewTouchTracker listViewTouchTracker,
            boolean shouldAllowUndo,
            boolean shouldHideTabGroups) {
        assertTrue(menuId == R.id.close_tab_group || menuId == R.id.delete_tab_group);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);

        // Verify tab group closed.
        mOnItemClickedCallback.onClick(
                menuId, TAB_GROUP_ID, /* collaborationId= */ null, listViewTouchTracker);
        verify(mTabRemover)
                .closeTabs(
                        argThat(
                                params ->
                                        params.tabs.get(0) == mTabsInGroup.get(0)
                                                && (params.allowUndo == shouldAllowUndo)
                                                && (params.hideTabGroups == shouldHideTabGroups)),
                        /* allowDialog= */ eq(true),
                        /* listener= */ any());
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuItemClicked_NewTabInGroup() {
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
        // Verify new tab opened in group.
        mOnItemClickedCallback.onClick(
                R.id.open_new_tab_in_group,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);
        verify(mTabCreator)
                .createNewTab(any(), eq(TabLaunchType.FROM_TAB_GROUP_UI), eq(mTabsInGroup.get(0)));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuItemClicked_MoveGroup() {
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
        doReturn(false).when(mTabModel).isOffTheRecord();
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(INSTANCE_ID_1);
        // Fake a click on the move group action.
        mOnItemClickedCallback.onClick(
                R.id.move_to_other_window_menu_id,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);

        // Verify.
        verify(mMultiInstanceOrchestrator)
                .moveTabGroupToOtherWindow(
                        any(TabGroupMetadata.class), eq(NewWindowAppSource.MENU));
        verify(mMultiInstanceManager).closeChromeWindowIfEmpty(INSTANCE_ID_1);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testUpdateGroupTitleOnKeyboardHide() {
        setUpCustomViewMocks();
        when(mTabModel.getTabCountForGroup(eq(TAB_GROUP_ID))).thenReturn(1);
        mTabGroupContextMenuCoordinator.buildCustomView(mMenuView, /* isIncognito= */ false);

        // Verify default group title.
        EditText groupTitleEditText =
                mTabGroupContextMenuCoordinator.getGroupTitleEditTextForTesting();
        assertEquals("1 tab", groupTitleEditText.getText().toString());

        // Update group title by flipping keyboard visibility to hide.
        String newTitle = "new title";
        groupTitleEditText.setText(newTitle);
        KeyboardVisibilityDelegate.KeyboardVisibilityListener keyboardVisibilityListener =
                mTabGroupContextMenuCoordinator.getKeyboardVisibilityListenerForTesting();
        keyboardVisibilityListener.keyboardObscuringChanged(false);

        // Verify the group title is updated.
        verify(mTabModel).setTabGroupTitle(eq(TAB_GROUP_ID), eq(newTitle));

        // Remove the custom title set by the user by clearing the edit box.
        newTitle = "";
        groupTitleEditText.setText(newTitle);
        keyboardVisibilityListener.keyboardObscuringChanged(false);

        // Verify the previous title is deleted and is default to "N tabs"
        verify(mTabModel).deleteTabGroupTitle(TAB_GROUP_ID);
        assertEquals("1 tab", groupTitleEditText.getText().toString());
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testLiveUpdateGroupTitle_Debounced() {
        setUpCustomViewMocks();
        when(mTabModel.getTabCountForGroup(eq(TAB_GROUP_ID))).thenReturn(1);
        mTabGroupContextMenuCoordinator.buildCustomView(mMenuView, /* isIncognito= */ false);
        EditText groupTitleEditText =
                mTabGroupContextMenuCoordinator.getGroupTitleEditTextForTesting();

        // 1. Rapid typing within 50ms does not commit intermediate text (< 100ms debounce).
        groupTitleEditText.setText("T");
        ShadowLooper.idleMainLooper(50, TimeUnit.MILLISECONDS);
        groupTitleEditText.setText("Test");
        verify(mTabModel, never()).setTabGroupTitle(any(), any());

        // 2. Waiting for the 100ms debounce commits the final text.
        ShadowLooper.idleMainLooper(100, TimeUnit.MILLISECONDS);
        verify(mTabModel).setTabGroupTitle(eq(TAB_GROUP_ID), eq("Test"));

        // 3. Clearing the text deletes the title in TabModel without wiping the active EditText.
        groupTitleEditText.setText("");
        ShadowLooper.idleMainLooper(100, TimeUnit.MILLISECONDS);
        verify(mTabModel).deleteTabGroupTitle(TAB_GROUP_ID);
        assertEquals("", groupTitleEditText.getText().toString());
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testLiveUpdateGroupTitle_RemoteUpdateClearsModifiedTitle() {
        setUpShowMenuMocks();
        mTabGroupContextMenuCoordinator.buildCustomView(mMenuView, /* isIncognito= */ false);
        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        EditText groupTitleEditText =
                mTabGroupContextMenuCoordinator.getGroupTitleEditTextForTesting();

        // User was editing the field locally.
        groupTitleEditText.setText("local edit");

        // A remote sync update arrives while the menu is showing.
        mTabGroupContextMenuCoordinator
                .getTabGroupObserverForTesting()
                .didChangeTabGroupTitle(TAB_GROUP_ID, "Remote Sync Title");
        assertEquals("Remote Sync Title", groupTitleEditText.getText().toString());

        // Dismiss menu without further user edits; verify local edit does not overwrite remote
        // title.
        mTabGroupContextMenuCoordinator.updateTabGroupTitle();
        verify(mTabModel, never()).setTabGroupTitle(eq(TAB_GROUP_ID), eq("local edit"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    @Config(qualifiers = "sw600dp")
    @Feature("Vertical Tabs Tab Group Context Menu")
    public void testKeyboardShowing_ForcesMenuLayoutUpdate() {
        setUpShowMenuMocks();
        ProfileSharedPreferences.getForProfileToken(ProfileTokenProvider.DEFAULT_PROFILE_TOKEN)
                .writeBoolean(ProfilePreferenceKeys.VERTICAL_TABS_ENABLED, true);
        initializeCoordinatorForTesting(TabStripLayoutType.VERTICAL);
        mTabGroupContextMenuCoordinator.setGroupDataForTesting(TAB_GROUP_ID);

        mTabGroupContextMenuCoordinator.buildCustomView(mMenuView, /* isIncognito= */ false);
        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        assertTrue(
                "Menu should be showing initially",
                mTabGroupContextMenuCoordinator.isMenuShowing());
        AnchoredPopupWindow menuWindow = mTabGroupContextMenuCoordinator.getMenuWindowForTesting();
        assertNotNull(menuWindow);
        assertNotEquals(
                WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING,
                menuWindow.getSoftInputModeForTesting());

        // Extract the internal listener that we defined/modified in the constructor.
        KeyboardVisibilityDelegate.KeyboardVisibilityListener listener =
                mTabGroupContextMenuCoordinator.getKeyboardVisibilityListenerForTesting();
        assertNotNull("KeyboardVisibilityListener should not be null", listener);

        // Clear all initialization/inflation tasks so the looper queue is completely empty.
        shadowOf(Looper.getMainLooper()).runToEndOfTasks();
        assertTrue(
                "Looper must be idle before simulating the keyboard event",
                shadowOf(Looper.getMainLooper()).isIdle());

        // Simulate the keyboard surfacing (isShowing = true).
        listener.keyboardObscuringChanged(true);

        // Check if a layout task was successfully scheduled on the looper.
        assertFalse(
                "The keyboard visibility change must schedule a layout task, making the looper"
                        + " non-idle",
                shadowOf(Looper.getMainLooper()).isIdle());

        // Execute the posted layout task cleanly to finish the test cycle.
        shadowOf(Looper.getMainLooper()).runToEndOfTasks();

        assertTrue(
                "Menu should remain displayable after layout update",
                mTabGroupContextMenuCoordinator.isMenuShowing());

        // Simulate the keyboard dismissing (isShowing = false).
        listener.keyboardObscuringChanged(false);

        // For vertical tabs, dismissing the keyboard should NOT schedule a layout task to
        // avoid jarring flip-flop jumping.
        assertTrue(
                "The keyboard dismissal on vertical strip must not schedule a layout task",
                shadowOf(Looper.getMainLooper()).isIdle());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    @Config(qualifiers = "sw600dp")
    @Feature("Vertical Tabs Tab Group Context Menu")
    public void testShowMenu_VerticalTabs_FocusesScrollViewInsteadOfListView() {
        setUpShowMenuMocks();
        initializeCoordinatorForTesting(TabStripLayoutType.VERTICAL);
        mTabGroupContextMenuCoordinator.setGroupDataForTesting(TAB_GROUP_ID);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);

        ViewGroup contentView =
                (ViewGroup) mTabGroupContextMenuCoordinator.getContentViewForTesting();
        assertNotNull(contentView);
        assertTrue(contentView.isFocusable());
        assertTrue(contentView.isFocusableInTouchMode());
        assertEquals(ViewGroup.FOCUS_BEFORE_DESCENDANTS, contentView.getDescendantFocusability());
        assertTrue(
                "ScrollView container itself should hold initial focus in vertical tabs",
                contentView.isFocused());
        assertFalse(
                "Title EditText should not be auto-focused on menu open",
                contentView.findViewById(R.id.tab_group_title).isFocused());
        assertFalse(
                "Action menu ListView should not be focused on menu open to prevent auto-scrolling",
                contentView.findViewById(R.id.tab_group_action_menu_list).isFocused());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @Feature("Tab Strip Group Context Menu")
    public void testShowMenu_HorizontalStrip_FocusesListView() {
        setUpShowMenuMocks();
        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);

        ViewGroup contentView =
                (ViewGroup) mTabGroupContextMenuCoordinator.getContentViewForTesting();
        assertNotNull(contentView);
        assertFalse(contentView.isFocusableInTouchMode());
        assertTrue(contentView.findViewById(R.id.tab_group_action_menu_list).isFocused());
    }

    @Test
    @Config(qualifiers = "sw600dp")
    @Feature("Tab Strip Group Context Menu")
    public void testKeyboardShowing_HorizontalStrip_ForcesMenuLayoutUpdate() {
        setUpShowMenuMocks();
        mTabGroupContextMenuCoordinator.buildCustomView(mMenuView, /* isIncognito= */ false);
        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        assertTrue(
                "Menu should be showing initially",
                mTabGroupContextMenuCoordinator.isMenuShowing());
        AnchoredPopupWindow menuWindow = mTabGroupContextMenuCoordinator.getMenuWindowForTesting();
        assertNotNull(menuWindow);
        assertEquals(
                WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING,
                menuWindow.getSoftInputModeForTesting());

        // Extract the internal listener that we defined/modified in the constructor.
        KeyboardVisibilityDelegate.KeyboardVisibilityListener listener =
                mTabGroupContextMenuCoordinator.getKeyboardVisibilityListenerForTesting();
        assertNotNull("KeyboardVisibilityListener should not be null", listener);

        // Clear all initialization/inflation tasks so the looper queue is completely empty.
        shadowOf(Looper.getMainLooper()).runToEndOfTasks();
        assertTrue(
                "Looper must be idle before simulating the keyboard event",
                shadowOf(Looper.getMainLooper()).isIdle());

        // Simulate the keyboard surfacing (isShowing = true).
        listener.keyboardObscuringChanged(true);

        // Check if a layout task was successfully scheduled on the looper.
        assertFalse(
                "The keyboard visibility change must schedule a layout task, making the looper"
                        + " non-idle",
                shadowOf(Looper.getMainLooper()).isIdle());

        // Execute the posted layout task cleanly to finish the test cycle.
        shadowOf(Looper.getMainLooper()).runToEndOfTasks();

        assertTrue(
                "Menu should remain displayable after layout update",
                mTabGroupContextMenuCoordinator.isMenuShowing());

        // Simulate the keyboard dismissing (isShowing = false) while menu remains open.
        listener.keyboardObscuringChanged(false);

        // For horizontal tabs, dismissing the keyboard must schedule a layout task to restore
        // menu height.
        assertFalse(
                "The keyboard dismissal on horizontal strip must schedule a layout task",
                shadowOf(Looper.getMainLooper()).isIdle());

        shadowOf(Looper.getMainLooper()).runToEndOfTasks();
        assertTrue(mTabGroupContextMenuCoordinator.isMenuShowing());
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveToNewWindow() {
        setUpCollaborationMocks();
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        doReturn(false).when(mTabModel).isOffTheRecord();
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(INSTANCE_ID_1);
        MultiWindowUtils.setInstanceCountForTesting(1);
        when(mMultiInstanceManager.getInstanceInfo(ACTIVE)).thenReturn(List.of(INSTANCE_INFO_1));
        var modelList = new ModelList();
        mTabGroupContextMenuCoordinator.configureMenuItemsForTesting(modelList, TAB_GROUP_ID);

        StripLayoutContextMenuCoordinatorTestUtils.verifyAddToWindowSubmenu(
                modelList,
                5,
                R.plurals.move_group_to_another_window_context_menu_item,
                List.of(),
                mActivity);

        StripLayoutContextMenuCoordinatorTestUtils.clickMoveToNewWindow(
                modelList, 5, mOnItemClickedCallback, TAB_GROUP_ID, COLLABORATION_ID);

        verify(mMultiInstanceOrchestrator)
                .moveTabGroupToOtherWindow(
                        any(TabGroupMetadata.class), eq(NewWindowAppSource.MENU));
        verify(mMultiInstanceManager).closeChromeWindowIfEmpty(INSTANCE_ID_1);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveToWindow() {
        setUpCollaborationMocks();
        setUpMultiWindowMocks();
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        doReturn(false).when(mTabModel).isOffTheRecord();
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
        MultiWindowUtils.setInstanceCountForTesting(2);
        var modelList = new ModelList();
        mTabGroupContextMenuCoordinator.configureMenuItemsForTesting(modelList, TAB_GROUP_ID);

        StripLayoutContextMenuCoordinatorTestUtils.clickMoveToWindowRow(
                modelList, 5, WINDOW_TITLE_2, mMenuView);

        verify(mMultiInstanceOrchestrator)
                .moveTabGroupToWindowByIdChecked(
                        eq(INSTANCE_ID_2),
                        any(TabGroupMetadata.class),
                        eq(TabList.INVALID_TAB_INDEX),
                        eq(true));
        verify(mMultiInstanceManager).closeChromeWindowIfEmpty(INSTANCE_ID_1);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveToWindowItemHidden_WhenOnlyOneWindowAndAllTabsMoving() {
        setUpCollaborationMocks();
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        doReturn(false).when(mTabModel).isOffTheRecord();
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
        // Set instance count to 1.
        MultiWindowUtils.setInstanceCountForTesting(1);
        // Set total tab count to be equal to the group tab count (1).
        when(mTabModel.getTabCountSupplier()).thenReturn(ObservableSuppliers.createNonNull(1));

        var modelList = new ModelList();
        mTabGroupContextMenuCoordinator.configureMenuItemsForTesting(modelList, TAB_GROUP_ID);

        // Verify that move_to_other_window_menu_id is NOT in the model list.
        for (int i = 0; i < modelList.size(); i++) {
            if (modelList.get(i).model.containsKey(ListMenuItemProperties.MENU_ITEM_ID)) {
                assertNotEquals(
                        "Move to another window item should be hidden.",
                        R.id.move_to_other_window_menu_id,
                        modelList.get(i).model.get(ListMenuItemProperties.MENU_ITEM_ID));
            }
        }
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    @EnableFeatures(ChromeFeatureList.TAB_COPY_LINKS)
    public void testCopyLinks() {
        setUpCollaborationMocks();
        setUpMultiWindowMocks();
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mTabModel.isOffTheRecord()).thenReturn(false);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
        Clipboard.setInstanceForTesting(mClipboard);
        var modelList = new ModelList();
        mTabGroupContextMenuCoordinator.configureMenuItemsForTesting(modelList, TAB_GROUP_ID);

        ListItem copyLinksItem =
                findItemByTitle(
                        modelList,
                        mActivity
                                .getResources()
                                .getQuantityString(R.plurals.tab_cxmenu_copy_links, 1));
        assertNotNull(copyLinksItem);
        assertEquals(
                R.id.open_new_tab_in_group,
                modelList.get(1).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(
                R.id.copy_links_menu_id,
                modelList.get(2).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(
                R.id.ungroup_tab, modelList.get(3).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertTrue(copyLinksItem.model.get(ListMenuItemProperties.ENABLED));

        mOnItemClickedCallback.onClick(R.id.copy_links_menu_id, TAB_GROUP_ID, null, null);
        verify(mClipboard)
                .copyUrlsToClipboard(List.of(EXAMPLE_URL), /* isSensitive= */ false, "Link copied");
        assertEquals(1, mUserActionTester.getActionCount("MobileToolbarTabGroupMenu.CopyLinks"));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    @EnableFeatures(ChromeFeatureList.TAB_COPY_LINKS)
    public void testCopyLinks_incognito_marksSensitive() {
        Clipboard.setInstanceForTesting(mClipboard);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
        when(mTabModel.isOffTheRecord()).thenReturn(true);

        mOnItemClickedCallback.onClick(R.id.copy_links_menu_id, TAB_GROUP_ID, null, null);
        verify(mClipboard)
                .copyUrlsToClipboard(List.of(EXAMPLE_URL), /* isSensitive= */ true, "Link copied");
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    @EnableFeatures(ChromeFeatureList.TAB_COPY_LINKS)
    public void testCopyLinks_multipleTabs() {
        setUpCollaborationMocks();
        setUpMultiWindowMocks();
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        when(mTabModel.isOffTheRecord()).thenReturn(false);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        Clipboard.setInstanceForTesting(mClipboard);
        MockTab secondTab = mTabModel.addTab(TAB_ID + 1);
        secondTab.setTabGroupId(TAB_GROUP_ID);
        GURL secondUrl = new GURL("https://chromium.org");
        secondTab.setUrl(secondUrl);
        List<Tab> tabsInGroup = Arrays.asList(mTabsInGroup.get(0), secondTab);
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(tabsInGroup);

        var modelList = new ModelList();
        mTabGroupContextMenuCoordinator.configureMenuItemsForTesting(modelList, TAB_GROUP_ID);

        ListItem copyLinksItem =
                findItemByTitle(
                        modelList,
                        mActivity
                                .getResources()
                                .getQuantityString(R.plurals.tab_cxmenu_copy_links, 2));
        assertNotNull(copyLinksItem);
        assertTrue(copyLinksItem.model.get(ListMenuItemProperties.ENABLED));

        mOnItemClickedCallback.onClick(R.id.copy_links_menu_id, TAB_GROUP_ID, null, null);
        verify(mClipboard)
                .copyUrlsToClipboard(
                        List.of(EXAMPLE_URL, secondUrl), /* isSensitive= */ false, "Links copied");
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    @EnableFeatures(ChromeFeatureList.TAB_COPY_LINKS)
    public void testCopyLinks_noWebUrls_disabled() {
        setUpCollaborationMocks();
        setUpMultiWindowMocks();
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        doReturn(false).when(mTabModel).isOffTheRecord();
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
        ((MockTab) mTabsInGroup.get(0)).setUrl(new GURL("chrome://newtab/"));

        var modelList = new ModelList();
        mTabGroupContextMenuCoordinator.configureMenuItemsForTesting(modelList, TAB_GROUP_ID);

        ListItem copyLinksItem =
                findItemByTitle(
                        modelList,
                        mActivity
                                .getResources()
                                .getQuantityString(R.plurals.tab_cxmenu_copy_links, 1));
        assertNotNull(copyLinksItem);
        assertFalse(copyLinksItem.model.get(ListMenuItemProperties.ENABLED));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    @EnableFeatures(ChromeFeatureList.TAB_COPY_LINKS)
    public void testCopyLinks_verticalTabs_recordsUserAction() {
        Clipboard.setInstanceForTesting(mClipboard);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
        initializeCoordinatorForTesting(TabStripLayoutType.VERTICAL);

        mOnItemClickedCallback.onClick(R.id.copy_links_menu_id, TAB_GROUP_ID, null, null);
        assertEquals(
                1, mUserActionTester.getActionCount("Android.VerticalTabs.GroupMenu.CopyLinks"));
    }

    private List<Tab> setUpTabsInGroup() {
        MockTab tab = mTabModel.addTab(TAB_ID);
        tab.setTabGroupId(TAB_GROUP_ID);
        tab.setUrl(EXAMPLE_URL);
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(UNSET_TAB_GROUP_TITLE);
        return Arrays.asList(tab);
    }

    private void setUpCollaborationMocks() {
        when(mCollaborationService.getServiceStatus()).thenReturn(mServiceStatus);
        when(mServiceStatus.isAllowedToCreate()).thenReturn(true);
    }

    private void setUpMultiWindowMocks() {
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(INSTANCE_ID_1);
        when(mMultiInstanceManager.getInstanceInfo(ACTIVE))
                .thenReturn(List.of(INSTANCE_INFO_1, INSTANCE_INFO_2));
    }

    private void setUpCustomViewMocks() {
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardVisibilityDelegate);
        when(mTabModel.containsTabGroup(TAB_GROUP_ID)).thenReturn(true);
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
    }

    private void setUpShowMenuMocks() {
        setUpCollaborationMocks();
        setUpMultiWindowMocks();
        setUpCustomViewMocks();
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        doReturn(false).when(mTabModel).isOffTheRecord();
    }

    private void verifyGroupReorderOption(
            ModelList modelList,
            String expectedTitle,
            TabGroupId expectedGroupId,
            boolean expectedToStart) {
        ListItem item = findItemByTitle(modelList, expectedTitle);
        assertNotNull("Expected reorder item '" + expectedTitle + "' to be present", item);
        item.model.get(ListMenuItemProperties.CLICK_LISTENER).onClick(mMenuView);
        verify(mReorderFunction).accept(expectedGroupId, expectedToStart);
        Mockito.clearInvocations((Object) mReorderFunction);
    }

    private @Nullable ListItem findItemByTitle(ModelList modelList, String title) {
        for (int i = 0; i < modelList.size(); i++) {
            ListItem item = modelList.get(i);
            if (item.model.containsKey(TITLE) && title.equals(item.model.get(TITLE))) {
                return item;
            }
        }
        return null;
    }

    @SuppressWarnings("DirectInvocationOnMock")
    private void verifyNormalListItems(ModelList modelList, int closeGroupPosition) {
        verifyNormalListItems(modelList, closeGroupPosition, false, List.of(WINDOW_TITLE_2));
    }

    @SuppressWarnings("DirectInvocationOnMock")
    private void verifyNormalListItems(
            ModelList modelList,
            int closeGroupPosition,
            boolean isIncognito,
            List<String> expectedWindowTitles) {
        verifyDivider(modelList.get(0));
        assertEquals(
                R.id.open_new_tab_in_group,
                modelList.get(1).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(
                R.id.ungroup_tab, modelList.get(2).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(
                R.id.close_tab_group,
                modelList.get(closeGroupPosition).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        StripLayoutContextMenuCoordinatorTestUtils.verifyAddToWindowSubmenu(
                modelList,
                closeGroupPosition + 1,
                R.plurals.move_group_to_another_window_context_menu_item,
                expectedWindowTitles,
                mActivity,
                isIncognito);
    }

    @SuppressWarnings("DirectInvocationOnMock")
    private void verifyCollaborationListItems(ModelList modelList, @MemberRole int memberRole) {
        verifyDivider(modelList.get(0));
        assertEquals(
                R.id.open_new_tab_in_group,
                modelList.get(1).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(0, modelList.get(1).model.get(ListMenuItemProperties.START_ICON_ID));
        assertEquals(
                R.id.manage_sharing,
                modelList.get(2).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(0, modelList.get(2).model.get(ListMenuItemProperties.START_ICON_ID));
        assertEquals(
                R.id.recent_activity,
                modelList.get(3).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(0, modelList.get(3).model.get(ListMenuItemProperties.START_ICON_ID));
        assertEquals(
                R.id.close_tab_group,
                modelList.get(4).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        assertEquals(0, modelList.get(4).model.get(ListMenuItemProperties.START_ICON_ID));
        StripLayoutContextMenuCoordinatorTestUtils.verifyAddToWindowSubmenu(
                modelList,
                5,
                R.plurals.move_group_to_another_window_context_menu_item,
                List.of(WINDOW_TITLE_2),
                mActivity);
        verifyDivider(modelList.get(6));

        // Verify delete group or leave group depending on the member role.
        if (memberRole == MemberRole.OWNER) {
            assertEquals(
                    R.id.delete_shared_group,
                    modelList.get(7).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        } else if (memberRole == MemberRole.MEMBER) {
            assertEquals(
                    R.id.leave_group,
                    modelList.get(7).model.get(ListMenuItemProperties.MENU_ITEM_ID));
        }
        assertEquals(0, modelList.get(7).model.get(ListMenuItemProperties.START_ICON_ID));
    }

    private void verifyDivider(ListItem item) {
        assertEquals(ListItemType.DIVIDER, item.type);
        assertEquals(
                "Expected divider item to not have customization",
                0,
                item.model.get(ListSectionDividerProperties.LEFT_PADDING_DIMEN_ID));
        assertEquals(
                "Expected divider item to not have customization",
                0,
                item.model.get(ListSectionDividerProperties.RIGHT_PADDING_DIMEN_ID));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testListMenuItems_moveGroupItems_accessibilityOn() {
        setUpReorderingMocks();

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // 8 original items + 2 new items = 10
        assertEquals("Number of items in the list menu is incorrect", 8, modelList.size());

        ListItem moveLeftItem = modelList.get(6);
        assertEquals(
                "Move toward start item has wrong title",
                mActivity.getString(R.string.move_tab_group_left),
                moveLeftItem.model.get(ListMenuItemProperties.TITLE));

        ListItem moveRightItem = modelList.get(7);
        assertEquals(
                "Move toward end item has wrong title",
                mActivity.getString(R.string.move_tab_group_right),
                moveRightItem.model.get(ListMenuItemProperties.TITLE));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveGroupLeft() {
        setUpReorderingMocks();

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();
        ListItem moveLeftItem = modelList.get(6);
        moveLeftItem.model.get(ListMenuItemProperties.CLICK_LISTENER).onClick(mMenuView);

        verify(mReorderFunction).accept(TAB_GROUP_ID, true);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveGroupRight() {
        setUpReorderingMocks();

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();
        ListItem moveRightItem = modelList.get(7);
        moveRightItem.model.get(ListMenuItemProperties.CLICK_LISTENER).onClick(mMenuView);

        verify(mReorderFunction).accept(TAB_GROUP_ID, false);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testListMenuItems_moveGroupItems_accessibilityOn_RTL() {
        LocalizationUtils.setRtlForTesting(true);
        setUpReorderingMocks();

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        assertEquals("Number of items in the list menu is incorrect", 8, modelList.size());

        ListItem moveStartItem = modelList.get(6);
        assertEquals(
                "Move toward start item has wrong title",
                mActivity.getString(R.string.move_tab_group_right),
                moveStartItem.model.get(ListMenuItemProperties.TITLE));

        ListItem moveEndItem = modelList.get(7);
        assertEquals(
                "Move toward start item has wrong title",
                mActivity.getString(R.string.move_tab_group_left),
                moveEndItem.model.get(ListMenuItemProperties.TITLE));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveGroupLeft_RTL() {
        LocalizationUtils.setRtlForTesting(true);
        setUpReorderingMocks();

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();
        ListItem moveLeftItem = modelList.get(6);
        moveLeftItem.model.get(ListMenuItemProperties.CLICK_LISTENER).onClick(mMenuView);

        verify(mReorderFunction).accept(TAB_GROUP_ID, false);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveGroupRight_RTL() {
        LocalizationUtils.setRtlForTesting(true);
        setUpReorderingMocks();

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();
        ListItem moveRightItem = modelList.get(7);
        moveRightItem.model.get(ListMenuItemProperties.CLICK_LISTENER).onClick(mMenuView);

        verify(mReorderFunction).accept(TAB_GROUP_ID, true);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveGroupLeft_firstGroup() {
        mTabGroupContextMenuCoordinator.setIsGesturesEnabledForTesting(true);
        List<Tab> tabsInGroup = setUpReorderingMocks();
        when(mTabModel.indexOf(tabsInGroup.get(0))).thenReturn(0);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        for (ListItem listItem : modelList) {
            if (!listItem.model.containsKey(ListMenuItemProperties.TITLE)) continue;
            assertNotEquals(
                    "Did not expect any item to have 'Move group left' title",
                    mActivity.getString(R.string.move_tab_group_left),
                    listItem.model.get(ListMenuItemProperties.TITLE));
        }
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveGroupLeft_firstGroup_RTL() {
        LocalizationUtils.setRtlForTesting(true);
        List<Tab> tabsInGroup = setUpReorderingMocks();
        when(mTabModel.indexOf(tabsInGroup.get(0))).thenReturn(0);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // In RTL, moving toward the start is "Move right". This option should not be available for
        // the first group.
        for (ListItem listItem : modelList) {
            if (!listItem.model.containsKey(ListMenuItemProperties.TITLE)) continue;
            assertNotEquals(
                    "Did not expect any item to have 'Move group right' title",
                    mActivity.getString(R.string.move_tab_group_right),
                    listItem.model.get(ListMenuItemProperties.TITLE));
        }
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveGroupRight_lastGroup() {
        mTabGroupContextMenuCoordinator.setIsGesturesEnabledForTesting(true);
        List<Tab> tabsInGroup = setUpReorderingMocks();
        when(mTabModel.indexOf(tabsInGroup.get(tabsInGroup.size() - 1))).thenReturn(4);
        when(mTabModel.getCount()).thenReturn(5);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        for (ListItem listItem : modelList) {
            if (!listItem.model.containsKey(ListMenuItemProperties.TITLE)) continue;
            assertNotEquals(
                    "Did not expect any item to have 'Move group right' title",
                    mActivity.getString(R.string.move_tab_group_right),
                    listItem.model.get(ListMenuItemProperties.TITLE));
        }
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveGroupRight_lastGroup_RTL() {
        LocalizationUtils.setRtlForTesting(true);
        List<Tab> tabsInGroup = setUpReorderingMocks();
        when(mTabModel.indexOf(tabsInGroup.get(tabsInGroup.size() - 1))).thenReturn(4);
        when(mTabModel.getCount()).thenReturn(5);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // In RTL, moving toward the end is "Move left". This option should not be available for
        // the last group.
        for (ListItem listItem : modelList) {
            if (!listItem.model.containsKey(ListMenuItemProperties.TITLE)) continue;
            assertNotEquals(
                    "Did not expect any item to have 'Move group left' title",
                    mActivity.getString(R.string.move_tab_group_left),
                    listItem.model.get(ListMenuItemProperties.TITLE));
        }
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    @Config(qualifiers = "sw600dp")
    public void testVerticalTabs_moveGroupUpDown() {
        initializeCoordinatorForTesting(TabStripLayoutType.VERTICAL);
        mTabGroupContextMenuCoordinator.setGroupDataForTesting(TAB_GROUP_ID);
        setUpReorderingMocks();

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        verifyGroupReorderOption(
                modelList,
                mActivity.getString(R.string.move_tab_group_up),
                TAB_GROUP_ID,
                /* expectedToStart= */ true);
        verifyGroupReorderOption(
                modelList,
                mActivity.getString(R.string.move_tab_group_down),
                TAB_GROUP_ID,
                /* expectedToStart= */ false);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    @Config(qualifiers = "sw600dp")
    public void testVerticalTabs_moveGroupUpDown_RTL() {
        LocalizationUtils.setRtlForTesting(true);
        initializeCoordinatorForTesting(TabStripLayoutType.VERTICAL);
        mTabGroupContextMenuCoordinator.setGroupDataForTesting(TAB_GROUP_ID);
        setUpReorderingMocks();

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // In VT with RTL, "Move tab group up" should still move toward the start (true) without
        // inversion.
        verifyGroupReorderOption(
                modelList,
                mActivity.getString(R.string.move_tab_group_up),
                TAB_GROUP_ID,
                /* expectedToStart= */ true);
        verifyGroupReorderOption(
                modelList,
                mActivity.getString(R.string.move_tab_group_down),
                TAB_GROUP_ID,
                /* expectedToStart= */ false);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    @EnableFeatures(ChromeFeatureList.ANDROID_VERTICAL_TABS)
    @Config(qualifiers = "sw600dp")
    public void testVerticalTabs_moveGroup_boundaries_firstAndLastGroup() {
        initializeCoordinatorForTesting(TabStripLayoutType.VERTICAL);
        mTabGroupContextMenuCoordinator.setGroupDataForTesting(TAB_GROUP_ID);
        mTabGroupContextMenuCoordinator.setIsGesturesEnabledForTesting(true);

        List<Tab> tabsInGroup = setUpReorderingMocks();
        when(mTabModel.indexOf(tabsInGroup.get(0))).thenReturn(0);
        when(mTabModel.getCount()).thenReturn(3);

        String moveUpTitle = mActivity.getString(R.string.move_tab_group_up);
        String moveDownTitle = mActivity.getString(R.string.move_tab_group_down);

        // First group cannot move up.
        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList firstGroupModelList = mTabGroupContextMenuCoordinator.getModelListForTesting();
        assertNull(
                "First group should not have 'Move tab group up'",
                findItemByTitle(firstGroupModelList, moveUpTitle));
        assertNotNull(
                "First group should have 'Move tab group down'",
                findItemByTitle(firstGroupModelList, moveDownTitle));
        mTabGroupContextMenuCoordinator.destroyMenuForTesting();

        // Last group cannot move down.
        initializeCoordinatorForTesting(TabStripLayoutType.VERTICAL);
        mTabGroupContextMenuCoordinator.setGroupDataForTesting(TAB_GROUP_ID);
        mTabGroupContextMenuCoordinator.setIsGesturesEnabledForTesting(true);
        when(mTabModel.indexOf(tabsInGroup.get(0))).thenReturn(2);
        when(mTabModel.indexOf(tabsInGroup.get(tabsInGroup.size() - 1))).thenReturn(2);
        when(mTabModel.getCount()).thenReturn(3);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList lastGroupModelList = mTabGroupContextMenuCoordinator.getModelListForTesting();
        assertNotNull(
                "Last group should have 'Move tab group up'",
                findItemByTitle(lastGroupModelList, moveUpTitle));
        assertNull(
                "Last group should not have 'Move tab group down'",
                findItemByTitle(lastGroupModelList, moveDownTitle));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testListMenuItems_moveGroupItems_incognito() {
        setUpReorderingMocks(/* isIncognito= */ true);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // Indices in incognito:
        // Index 0: Divider
        // Index 1: Open new tab in group
        // Index 2: Ungroup tab
        // Index 3: Close tab group
        // Index 4: Move to window (submenu)
        // Index 5: Move left
        // Index 6: Move right

        ListItem moveLeftItem = modelList.get(5);
        assertEquals(
                "Expected text appearance ID to be set to"
                        + " R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light"
                        + " in incognito",
                R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                moveLeftItem.model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(
                "Expected icon tint to be set to R.color.default_icon_color_light_tint_list in"
                        + " incognito",
                R.color.default_icon_color_light_tint_list,
                moveLeftItem.model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));

        ListItem moveRightItem = modelList.get(6);
        assertEquals(
                "Expected text appearance ID to be set to"
                        + " R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light"
                        + " in incognito",
                R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                moveRightItem.model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        assertEquals(
                "Expected icon tint to be set to R.color.default_icon_color_light_tint_list in"
                        + " incognito",
                R.color.default_icon_color_light_tint_list,
                moveRightItem.model.get(ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveGroupLeft_itemToLeftIsPinned() {
        mTabGroupContextMenuCoordinator.setIsGesturesEnabledForTesting(true);
        setUpReorderingMocks();
        when(mTabModel.indexOf(mTabsInGroup.get(0))).thenReturn(1);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(1);
        when(mTabModel.getCount()).thenReturn(3);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        for (ListItem listItem : modelList) {
            if (!listItem.model.containsKey(ListMenuItemProperties.TITLE)) continue;
            assertNotEquals(
                    "Did not expect any item to have 'Move group left' title",
                    mActivity.getString(R.string.move_tab_group_left),
                    listItem.model.get(ListMenuItemProperties.TITLE));
        }
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveGroupLeft_pinnedTabExistsFurtherLeft() {
        mTabGroupContextMenuCoordinator.setIsGesturesEnabledForTesting(true);
        List<Tab> tabsInGroup = setUpReorderingMocks();

        when(mTabModel.indexOf(tabsInGroup.get(0))).thenReturn(2);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(1);
        when(mTabModel.getCount()).thenReturn(3);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();
        ListItem moveLeftItem = modelList.get(6);
        moveLeftItem.model.get(ListMenuItemProperties.CLICK_LISTENER).onClick(mMenuView);

        verify(mReorderFunction).accept(TAB_GROUP_ID, true);
    }

    private List<Tab> setUpReorderingMocks() {
        return setUpReorderingMocks(/* isIncognito= */ false);
    }

    private List<Tab> setUpReorderingMocks(boolean isIncognito) {
        if (isIncognito) {
            setUpMultiWindowMocks();
            setUpCustomViewMocks();
            when(mTabModel.isIncognitoBranded()).thenReturn(true);
        } else {
            setUpShowMenuMocks();
        }
        mTabGroupContextMenuCoordinator.setIsGesturesEnabledForTesting(true);
        when(mTabModel.indexOf(mTabsInGroup.get(0))).thenReturn(1);
        when(mTabModel.getCount()).thenReturn(3);
        when(mTabModel.findFirstNonPinnedTabIndex()).thenReturn(0);
        return mTabsInGroup;
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveToWindow_NonEmptyCustomWindowTitle() {
        setUpCollaborationMocks();
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        doReturn(false).when(mTabModel).isOffTheRecord();
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(INSTANCE_ID_1);
        final InstanceInfo emptyTitleInstance =
                new InstanceInfo(
                        INSTANCE_ID_2,
                        TASK_ID,
                        CURRENT,
                        EXAMPLE_URL.toString(),
                        /* title= */ "Example",
                        /* customTitle= */ "My window",
                        NUM_TABS,
                        NUM_INCOGNITO_TABS,
                        /* isIncognitoSelected= */ false,
                        LAST_ACCESSED_TIME,
                        /* closureTime= */ 0);

        MultiWindowUtils.setInstanceCountForTesting(2);
        when(mMultiInstanceManager.getInstanceInfo(ACTIVE))
                .thenReturn(List.of(INSTANCE_INFO_1, emptyTitleInstance));
        var modelList = new ModelList();
        mTabGroupContextMenuCoordinator.configureMenuItemsForTesting(modelList, TAB_GROUP_ID);

        ListItem moveToWindowItem = modelList.get(5);
        assertNotNull(moveToWindowItem);

        var subMenu = moveToWindowItem.model.get(SUBMENU_PROVIDER).get();
        assertEquals("Submenu should have 2 items", 2, subMenu.size());

        ListItem otherWindowItem = subMenu.get(1);
        assertEquals(
                "The title for the other window is incorrect.",
                "My window",
                otherWindowItem.model.get(TITLE));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMoveToWindow_EmptyCustomWindowTitle() {
        setUpCollaborationMocks();
        when(mTabModel.isIncognitoBranded()).thenReturn(false);
        doReturn(false).when(mTabModel).isOffTheRecord();
        when(mTabModel.getTabsInGroup(eq(TAB_GROUP_ID))).thenReturn(mTabsInGroup);
        when(mMultiInstanceManager.getCurrentInstanceId()).thenReturn(INSTANCE_ID_1);
        final InstanceInfo emptyTitleInstance =
                new InstanceInfo(
                        INSTANCE_ID_2,
                        TASK_ID,
                        CURRENT,
                        EXAMPLE_URL.toString(),
                        /* title= */ "Example",
                        /* customTitle= */ null,
                        NUM_TABS,
                        NUM_INCOGNITO_TABS,
                        /* isIncognitoSelected= */ false,
                        LAST_ACCESSED_TIME,
                        /* closureTime= */ 0);

        MultiWindowUtils.setInstanceCountForTesting(2);
        when(mMultiInstanceManager.getInstanceInfo(ACTIVE))
                .thenReturn(List.of(INSTANCE_INFO_1, emptyTitleInstance));
        var modelList = new ModelList();
        mTabGroupContextMenuCoordinator.configureMenuItemsForTesting(modelList, TAB_GROUP_ID);

        ListItem moveToWindowItem = modelList.get(5);
        assertNotNull(moveToWindowItem);

        var subMenu = moveToWindowItem.model.get(SUBMENU_PROVIDER).get();
        assertEquals("Submenu should have 2 items", 2, subMenu.size());

        ListItem otherWindowItem = subMenu.get(1);
        assertEquals(
                "The title for the other window is incorrect.",
                "Example",
                otherWindowItem.model.get(TITLE));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuWidthAndTabGroupColorPicker_MainMenu() {
        setUpShowMenuMocks();
        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);

        // 1. Verify visibility of title editor and color picker.
        View contentView = mTabGroupContextMenuCoordinator.getContentViewForTesting();
        assertNotNull(contentView);
        assertEquals(
                "Title editor should be visible",
                View.VISIBLE,
                contentView.findViewById(R.id.tab_group_title).getVisibility());
        assertEquals(
                "Color picker should be visible",
                View.VISIBLE,
                contentView.findViewById(R.id.color_picker_container).getVisibility());

        // 2. Verify menu width.
        verifyMenuWidthAndTabGroupColorPicker(contentView);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testTitleEditor_DoubleTapReselectsText() {
        setUpShowMenuMocks();
        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);

        View contentView = mTabGroupContextMenuCoordinator.getContentViewForTesting();
        assertNotNull(contentView);
        EditText titleEditText = contentView.findViewById(R.id.tab_group_title);
        assertNotNull(titleEditText);
        assertTrue(titleEditText.getText().length() > 0);

        // 1. First double-tap: deselect or place cursor at beginning, then reselect.
        titleEditText.setSelection(0, 0);
        assertEquals(0, titleEditText.getSelectionStart());
        assertEquals(0, titleEditText.getSelectionEnd());

        // Simulate double-tap within double-tap timeout.
        long now = SystemClock.uptimeMillis();
        MotionEvent down1 = MotionEvent.obtain(now, now, MotionEvent.ACTION_DOWN, 10f, 10f, 0);
        MotionEvent up1 = MotionEvent.obtain(now, now + 20, MotionEvent.ACTION_UP, 10f, 10f, 0);
        MotionEvent down2 =
                MotionEvent.obtain(now + 100, now + 100, MotionEvent.ACTION_DOWN, 10f, 10f, 0);
        MotionEvent up2 =
                MotionEvent.obtain(now + 100, now + 120, MotionEvent.ACTION_UP, 10f, 10f, 0);

        titleEditText.dispatchTouchEvent(down1);
        titleEditText.dispatchTouchEvent(up1);
        titleEditText.dispatchTouchEvent(down2);
        titleEditText.dispatchTouchEvent(up2);

        assertEquals(0, titleEditText.getSelectionStart());
        assertEquals(titleEditText.getText().length(), titleEditText.getSelectionEnd());

        down1.recycle();
        up1.recycle();
        down2.recycle();
        up2.recycle();

        // 2. Second double-tap cycle: deselect and wait past double-tap window to verify repeated
        // re-selection.
        titleEditText.setSelection(1, 1);
        assertEquals(1, titleEditText.getSelectionStart());
        assertEquals(1, titleEditText.getSelectionEnd());

        now += 500;
        MotionEvent down3 = MotionEvent.obtain(now, now, MotionEvent.ACTION_DOWN, 10f, 10f, 0);
        MotionEvent up3 = MotionEvent.obtain(now, now + 20, MotionEvent.ACTION_UP, 10f, 10f, 0);
        MotionEvent down4 =
                MotionEvent.obtain(now + 100, now + 100, MotionEvent.ACTION_DOWN, 10f, 10f, 0);
        MotionEvent up4 =
                MotionEvent.obtain(now + 100, now + 120, MotionEvent.ACTION_UP, 10f, 10f, 0);

        titleEditText.dispatchTouchEvent(down3);
        titleEditText.dispatchTouchEvent(up3);
        titleEditText.dispatchTouchEvent(down4);
        titleEditText.dispatchTouchEvent(up4);

        assertEquals(0, titleEditText.getSelectionStart());
        assertEquals(titleEditText.getText().length(), titleEditText.getSelectionEnd());

        down3.recycle();
        up3.recycle();
        down4.recycle();
        up4.recycle();
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuWidthAndVisibility_SubMenu() {
        setUpShowMenuMocks();
        HierarchicalMenuController.setDrillDownOverrideValueForTesting(true);
        MultiWindowUtils.setInstanceCountForTesting(2);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // Click on "Move group to another window" to open a submenu.
        int moveToIndex = -1;
        for (int i = 0; i < modelList.size(); i++) {
            if (modelList.get(i).model.containsKey(SUBMENU_PROVIDER)) {
                moveToIndex = i;
                break;
            }
        }
        assertTrue("Move to window item not found", moveToIndex != -1);
        ListItem moveItem = modelList.get(moveToIndex);
        moveItem.model.get(ListMenuItemProperties.CLICK_LISTENER).onClick(null);

        // 1. Verify visibility of title editor and color picker are GONE in submenu.
        View contentView = mTabGroupContextMenuCoordinator.getContentViewForTesting();
        assertEquals(
                "Title editor should be hidden in submenu",
                View.GONE,
                contentView.findViewById(R.id.tab_group_title).getVisibility());
        assertEquals(
                "Color picker should be hidden in submenu",
                View.GONE,
                contentView.findViewById(R.id.color_picker_container).getVisibility());

        // 2. Verify submenu width is updated (should be <= maxWidth).
        int maxWidthPx =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.tab_strip_group_context_menu_max_width);

        ListView listView = contentView.findViewById(R.id.tab_group_action_menu_list);
        ViewGroup container = (ViewGroup) listView.getParent().getParent();
        int width = container.getLayoutParams().width;
        assertTrue("Submenu width " + width + " should be <= " + maxWidthPx, width <= maxWidthPx);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testMenuRestoration_NavigateBack() {
        setUpShowMenuMocks();
        HierarchicalMenuController.setDrillDownOverrideValueForTesting(true);
        MultiWindowUtils.setInstanceCountForTesting(2);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();

        // Go to submenu.
        int moveToIndex = -1;
        for (int i = 0; i < modelList.size(); i++) {
            if (modelList.get(i).model.containsKey(SUBMENU_PROVIDER)) {
                moveToIndex = i;
                break;
            }
        }
        assertTrue("Move to window item not found", moveToIndex != -1);
        ListItem moveItem = modelList.get(moveToIndex);
        moveItem.model.get(ListMenuItemProperties.CLICK_LISTENER).onClick(null);

        // Go back (by clicking the same item which now acts as a back button in hierarchical menu).
        // Wait, in HierarchicalMenuController, clicking the submenu header usually goes back.
        // Let's find the submenu header and click it.
        ModelList subMenuModelList = mTabGroupContextMenuCoordinator.getModelListForTesting();
        assertEquals(ListItemType.SUBMENU_HEADER, subMenuModelList.get(0).type);
        subMenuModelList.get(0).model.get(ListMenuItemProperties.CLICK_LISTENER).onClick(null);

        // 1. Verify restoration of title editor and color picker.
        View contentView = mTabGroupContextMenuCoordinator.getContentViewForTesting();
        assertEquals(
                "Title editor should be restored",
                View.VISIBLE,
                contentView.findViewById(R.id.tab_group_title).getVisibility());
        assertEquals(
                "Color picker should be restored",
                View.VISIBLE,
                contentView.findViewById(R.id.color_picker_container).getVisibility());

        // 2. Verify menu width.
        verifyMenuWidthAndTabGroupColorPicker(contentView);
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testShowMenu_ReadsTitleColorAndIncognitoFromProvider() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        initializeCoordinatorWithDataProviderForTesting(
                TabStripLayoutType.HORIZONTAL, mDataProvider);
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardVisibilityDelegate);
        when(mDataProvider.getTabGroupTitle(TAB_GROUP_ID)).thenReturn("Work");
        when(mDataProvider.isIncognitoBranded()).thenReturn(true);
        when(mDataProvider.isOffTheRecord()).thenReturn(true);
        when(mDataProvider.getTabGroupColor(TAB_GROUP_ID)).thenReturn(TabGroupColorId.BLUE);

        mTabGroupContextMenuCoordinator.showMenu(new RectProvider(), TAB_GROUP_ID);

        assertEquals(
                "Work",
                mTabGroupContextMenuCoordinator
                        .getGroupTitleEditTextForTesting()
                        .getText()
                        .toString());
        assertEquals(
                Integer.valueOf(TabGroupColorId.BLUE),
                mTabGroupContextMenuCoordinator
                        .getTabGroupColorPickerCoordinatorForTesting()
                        .getSelectedColorSupplier()
                        .get());
        ModelList modelList = mTabGroupContextMenuCoordinator.getModelListForTesting();
        assertEquals(
                R.color.divider_color_light,
                modelList.get(0).model.get(ListSectionDividerProperties.COLOR_ID));
        verify(mCollaborationService, never()).getServiceStatus();
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testBuildTitleEditor_DefaultTitleFromProviderCountsNonClosingTabs() {
        initializeCoordinatorWithDataProviderForTesting(
                TabStripLayoutType.HORIZONTAL, mDataProvider);
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardVisibilityDelegate);
        MockTab closingTab = mTabModel.addTab(TAB_ID + 1);
        closingTab.setClosing(true);
        when(mDataProvider.getTabGroupTitle(TAB_GROUP_ID)).thenReturn(UNSET_TAB_GROUP_TITLE);
        when(mDataProvider.getTabsInGroup(TAB_GROUP_ID))
                .thenReturn(Arrays.asList(mTabsInGroup.get(0), closingTab));

        mTabGroupContextMenuCoordinator.setGroupDataForTesting(TAB_GROUP_ID);
        mTabGroupContextMenuCoordinator.buildCustomView(mMenuView, /* isIncognito= */ false);

        assertEquals(
                "1 tab",
                mTabGroupContextMenuCoordinator
                        .getGroupTitleEditTextForTesting()
                        .getText()
                        .toString());
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testUpdateTabGroupTitle_UsesTabModelWhenProviderDetached() {
        initializeCoordinatorWithDataProviderForTesting(
                TabStripLayoutType.HORIZONTAL, mDataProvider);
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardVisibilityDelegate);
        when(mDataProvider.getTabGroupTitle(TAB_GROUP_ID))
                .thenReturn("Work", "Work", UNSET_TAB_GROUP_TITLE);
        when(mTabModel.getTabGroupTitle(TAB_GROUP_ID)).thenReturn("Work");
        when(mTabModel.getTabCountForGroup(TAB_GROUP_ID)).thenReturn(2);

        mTabGroupContextMenuCoordinator.setGroupDataForTesting(TAB_GROUP_ID);
        mTabGroupContextMenuCoordinator.buildCustomView(mMenuView, /* isIncognito= */ false);

        UserActionTester userActionTester = new UserActionTester();
        try {
            mTabGroupContextMenuCoordinator.updateTabGroupTitle();
            assertTrue(userActionTester.getActions().isEmpty());

            EditText groupTitleEditText =
                    mTabGroupContextMenuCoordinator.getGroupTitleEditTextForTesting();
            assertNotNull(groupTitleEditText);
            groupTitleEditText.setText("2 tabs");
            mTabGroupContextMenuCoordinator.updateTabGroupTitle();
            verify(mTabModel).deleteTabGroupTitle(TAB_GROUP_ID);
        } finally {
            userActionTester.tearDown();
        }
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    @EnableFeatures(ChromeFeatureList.TAB_COPY_LINKS)
    public void testBuildMenuActionItems_CopyLinksAndIncognitoFromProvider() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        initializeCoordinatorWithDataProviderForTesting(
                TabStripLayoutType.HORIZONTAL, mDataProvider);
        when(mDataProvider.isIncognitoBranded()).thenReturn(true);
        when(mDataProvider.isOffTheRecord()).thenReturn(true);
        when(mDataProvider.getTabsInGroup(TAB_GROUP_ID)).thenReturn(mTabsInGroup);

        var modelList = new ModelList();
        mTabGroupContextMenuCoordinator.configureMenuItemsForTesting(modelList, TAB_GROUP_ID);

        assertEquals(
                R.color.divider_color_light,
                modelList.get(0).model.get(ListSectionDividerProperties.COLOR_ID));
        assertEquals(
                R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                modelList.get(1).model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        ListItem copyLinksItem =
                findItemByTitle(
                        modelList,
                        mActivity
                                .getResources()
                                .getQuantityString(R.plurals.tab_cxmenu_copy_links, 1));
        assertNotNull(copyLinksItem);
        assertTrue(copyLinksItem.model.get(ListMenuItemProperties.ENABLED));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    public void testBuildMenuActionItems_NonIncognitoOtrFromProvider() {
        MultiWindowUtils.setMultiInstanceApi31EnabledForTesting(false);
        when(mProfile.isOffTheRecord()).thenReturn(false);
        when(mTabGroupSyncService.getGroup(any(LocalTabGroupId.class))).thenReturn(null);
        initializeCoordinatorWithDataProviderForTesting(
                TabStripLayoutType.HORIZONTAL, mDataProvider);
        mTabGroupContextMenuCoordinator.setTabGroupSyncServiceForTesting(mTabGroupSyncService);
        when(mDataProvider.isIncognitoBranded()).thenReturn(false);
        when(mDataProvider.isOffTheRecord()).thenReturn(true);

        var modelList = new ModelList();
        mTabGroupContextMenuCoordinator.configureMenuItemsForTesting(modelList, TAB_GROUP_ID);

        verify(mCollaborationService, never()).getServiceStatus();
        for (int i = 0; i < modelList.size(); i++) {
            if (modelList.get(i).model.containsKey(ListMenuItemProperties.MENU_ITEM_ID)) {
                int menuItemId = modelList.get(i).model.get(ListMenuItemProperties.MENU_ITEM_ID);
                assertNotEquals(R.id.share_group, menuItemId);
                assertNotEquals(R.id.delete_tab_group, menuItemId);
            }
        }
        assertNotEquals(
                R.color.divider_color_light,
                modelList.get(0).model.get(ListSectionDividerProperties.COLOR_ID));
        assertNotEquals(
                R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                modelList.get(1).model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
    }

    @Test
    @Feature("Tab Strip Group Context Menu")
    @EnableFeatures(ChromeFeatureList.TAB_COPY_LINKS)
    public void testGetMenuItemClickedCallback_CopyLinksFromProvider() {
        Clipboard.setInstanceForTesting(mClipboard);
        when(mProfile.isOffTheRecord()).thenReturn(false);
        initializeCoordinatorWithDataProviderForTesting(
                TabStripLayoutType.HORIZONTAL, mDataProvider);
        when(mDataProvider.getTabModelForTabGroupId(TAB_GROUP_ID)).thenReturn(null);

        mOnItemClickedCallback.onClick(
                R.id.copy_links_menu_id,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);
        Mockito.verifyNoInteractions(mClipboard);

        when(mDataProvider.getTabModelForTabGroupId(TAB_GROUP_ID)).thenReturn(mTabModel);
        when(mDataProvider.getTabsInGroup(TAB_GROUP_ID)).thenReturn(mTabsInGroup);
        when(mDataProvider.isOffTheRecord()).thenReturn(true);

        mOnItemClickedCallback.onClick(
                R.id.copy_links_menu_id,
                TAB_GROUP_ID,
                /* collaborationId= */ null,
                /* listViewTouchTracker= */ null);
        verify(mClipboard)
                .copyUrlsToClipboard(List.of(EXAMPLE_URL), /* isSensitive= */ true, "Link copied");
    }

    private void verifyMenuWidthAndTabGroupColorPicker(View contentView) {
        ListView listView = contentView.findViewById(R.id.tab_group_action_menu_list);
        // Hierarchy: ScrollView -> LinearLayout (container) -> FrameLayout -> ListView
        ViewGroup container = (ViewGroup) listView.getParent().getParent();
        int width = container.getLayoutParams().width;

        TabGroupColorPickerContainer colorPicker =
                container.findViewById(R.id.color_picker_container);

        int minWidthPx = mActivity.getResources().getDimensionPixelSize(R.dimen.menu_width_min);
        int maxWidthPx =
                mActivity
                        .getResources()
                        .getDimensionPixelSize(R.dimen.tab_strip_group_context_menu_max_width);
        int marginPx =
                mActivity.getResources().getDimensionPixelSize(R.dimen.menu_horizontal_margin);
        int windowWidthPx = mActivity.getResources().getDisplayMetrics().widthPixels;

        int expectedWidth;
        int singleRowWidth = colorPicker.getSingleRowWidth();
        if (singleRowWidth < maxWidthPx) {
            expectedWidth = singleRowWidth;
        } else {
            expectedWidth = colorPicker.getDoubleRowWidth();
        }

        // Also considers list item widths.
        ListAdapter listAdapter = listView.getAdapter();
        int[] contentDimensions =
                ListMenuUtils.computeMenuContentDimensions(listAdapter, listView, Set.of());
        expectedWidth = Math.max(expectedWidth, contentDimensions[0]);

        expectedWidth =
                UiUtils.computeMenuWidth(
                        expectedWidth + listView.getPaddingLeft() + listView.getPaddingRight(),
                        minWidthPx,
                        maxWidthPx,
                        marginPx,
                        windowWidthPx);

        assertEquals("Menu width is incorrect", expectedWidth, width);
    }
}
