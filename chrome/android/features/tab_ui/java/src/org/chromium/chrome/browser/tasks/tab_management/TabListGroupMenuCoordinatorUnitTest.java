// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.res.Resources;
import android.graphics.Rect;
import android.view.View;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tasks.tab_management.TabOverflowMenuCoordinator.OnItemClickedCallback;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.ServiceStatus;
import org.chromium.components.data_sharing.member_role.MemberRole;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.ViewRectProvider;

import java.util.List;

/** Unit tests for {@link TabListGroupMenuCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabListGroupMenuCoordinatorUnitTest {
    private static final int TAB_ID = 123;
    private static final String COLLABORATION_ID1 = "A";
    private static final Token TAB_GROUP_TOKEN = Token.createRandom();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private CollaborationService mCollaborationService;
    @Mock private ServiceStatus mServiceStatus;
    @Mock private ViewRectProvider mViewRectProvider;
    @Mock private OnItemClickedCallback<Token> mOnItemClickedCallback;
    @Mock private MultiInstanceOrchestrator mMultiInstanceOrchestrator;

    @Captor private ArgumentCaptor<ModelList> mModelListCaptor;

    private TabListGroupMenuCoordinator mMenuCoordinator;
    private Activity mActivity;
    private View mView;
    private SavedTabGroup mSavedTabGroup;
    private boolean mIsIncognito;

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(this::onActivity);

        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMultiInstanceOrchestrator);
        TabGroupSyncServiceFactory.setForTesting(mTabGroupSyncService);
        CollaborationServiceFactory.setForTesting(mCollaborationService);
        when(mCollaborationService.getServiceStatus()).thenReturn(mServiceStatus);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(true);
        when(mServiceStatus.isAllowedToCreate()).thenReturn(false);

        mSavedTabGroup = new SavedTabGroup();
        when(mTabGroupSyncService.getGroup(any(LocalTabGroupId.class))).thenReturn(mSavedTabGroup);

        when(mViewRectProvider.getRect()).thenReturn(new Rect());
        when(mViewRectProvider.isViewShown()).thenReturn(true);

        mMenuCoordinator =
                spy(
                        new TabListGroupMenuCoordinator(
                                mOnItemClickedCallback,
                                () -> mIsIncognito,
                                mTabGroupSyncService,
                                mCollaborationService,
                                mActivity));
    }

    private void onActivity(TestActivity activity) {
        mActivity = activity;
        mView = new View(activity);
    }

    private void setCollaborationState(boolean enabled) {
        mSavedTabGroup.collaborationId = enabled ? COLLABORATION_ID1 : null;
    }

    @Test
    public void testBuildMenuItems_withDelete() {
        ModelList modelList = new ModelList();
        when(mServiceStatus.isAllowedToJoin()).thenReturn(false);

        mMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_TOKEN);

        List<Integer> menuIds =
                List.of(
                        R.id.close_tab_group,
                        R.id.edit_group_name,
                        R.id.ungroup_tab,
                        R.id.delete_tab_group);
        assertListMenuItemsAre(modelList, menuIds);
    }

    @Test
    public void testBuildMenuItems_withIcons() {
        ModelList modelList = new ModelList();
        when(mServiceStatus.isAllowedToJoin()).thenReturn(false);

        mMenuCoordinator.showMenu(mViewRectProvider, TAB_GROUP_TOKEN, /* focusable= */ true);
        mMenuCoordinator.destroyMenuForTesting();
        mMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_TOKEN);

        for (int i = 0; i < modelList.size(); i++) {
            PropertyModel propertyModel = modelList.get(i).model;
            assertNotEquals(
                    Resources.ID_NULL, propertyModel.get(ListMenuItemProperties.START_ICON_ID));
        }
    }

    @Test
    public void testBuildMenuItems_viewNotShown() {
        when(mViewRectProvider.isViewShown()).thenReturn(false);

        mMenuCoordinator.showMenu(mViewRectProvider, TAB_GROUP_TOKEN, /* focusable= */ true);
        verify(mMenuCoordinator, never())
                .createAndShowMenu(
                        any(),
                        any(),
                        anyBoolean(),
                        anyBoolean(),
                        anyInt(),
                        anyInt(),
                        any(),
                        anyBoolean());
    }

    @Test
    public void testBuildMenuItems_noDelete() {
        setCollaborationState(true);
        ModelList modelList = new ModelList();
        mMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_TOKEN);

        List<Integer> menuIds =
                List.of(R.id.close_tab_group, R.id.edit_group_name, R.id.manage_sharing);
        assertListMenuItemsAre(modelList, menuIds);

        modelList = new ModelList();
        mMenuCoordinator.setTabGroupSyncServiceForTesting(null);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(false);
        mMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_TOKEN);

        menuIds = List.of(R.id.close_tab_group, R.id.edit_group_name, R.id.ungroup_tab);
        assertListMenuItemsAre(modelList, menuIds);

        modelList = new ModelList();
        mIsIncognito = true;
        mMenuCoordinator.setTabGroupSyncServiceForTesting(mTabGroupSyncService);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(false);
        mMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_TOKEN);

        assertListMenuItemsAre(modelList, menuIds);
    }

    @Test
    public void testBuildMenuItems_share() {
        setCollaborationState(true);
        ModelList modelList = new ModelList();
        when(mServiceStatus.isAllowedToCreate()).thenReturn(false);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(false);
        mMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_TOKEN);

        // Eligible for all menu items except share.
        List<Integer> menuIds =
                List.of(
                        R.id.close_tab_group,
                        R.id.edit_group_name,
                        R.id.ungroup_tab,
                        R.id.delete_tab_group);
        assertListMenuItemsAre(modelList, menuIds);

        modelList = new ModelList();
        when(mServiceStatus.isAllowedToCreate()).thenReturn(true);
        when(mServiceStatus.isAllowedToJoin()).thenReturn(false);
        mMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_TOKEN);

        // Eligible for all menu items.
        menuIds =
                List.of(
                        R.id.close_tab_group,
                        R.id.edit_group_name,
                        R.id.ungroup_tab,
                        R.id.share_group,
                        R.id.delete_tab_group);
        assertListMenuItemsAre(modelList, menuIds);

        modelList = new ModelList();
        mIsIncognito = true;
        mMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_TOKEN);

        // Incognito so is not synced so not deletable or shareable.
        menuIds = List.of(R.id.close_tab_group, R.id.edit_group_name, R.id.ungroup_tab);
        assertListMenuItemsAre(modelList, menuIds);

        modelList = new ModelList();
        mIsIncognito = false;
        when(mServiceStatus.isAllowedToJoin()).thenReturn(true);
        mMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_TOKEN);

        // Already shared and delete depends on collaboration service readback.
        menuIds = List.of(R.id.close_tab_group, R.id.edit_group_name, R.id.manage_sharing);
        assertListMenuItemsAre(modelList, menuIds);
    }

    @Test
    public void testBuildCollaborationMenuItems_unknown() {
        setCollaborationState(true);
        ModelList modelList = new ModelList();
        mMenuCoordinator.buildCollaborationMenuItems(modelList, MemberRole.UNKNOWN);

        assertEquals(0, modelList.size());
    }

    @Test
    public void testBuildAllItems_member() {
        setCollaborationState(true);
        when(mCollaborationService.getCurrentUserRoleForGroup(COLLABORATION_ID1))
                .thenReturn(MemberRole.MEMBER);

        mMenuCoordinator
                .getTabGroupActionListener(TAB_GROUP_TOKEN)
                .run(mView, TAB_ID, /* triggeringMotion= */ null);

        verify(mMenuCoordinator).buildMenuActionItems(any(), eq(TAB_GROUP_TOKEN));
        verify(mMenuCoordinator)
                .buildCollaborationMenuItems(mModelListCaptor.capture(), eq(MemberRole.MEMBER));

        List<Integer> menuIds =
                List.of(
                        R.id.close_tab_group,
                        R.id.edit_group_name,
                        R.id.manage_sharing,
                        R.id.leave_group);
        assertListMenuItemsAre(mModelListCaptor.getValue(), menuIds);

        mMenuCoordinator.dismiss();
    }

    @Test
    public void testBuildAllItems_owner() {
        setCollaborationState(true);
        when(mCollaborationService.getCurrentUserRoleForGroup(COLLABORATION_ID1))
                .thenReturn(MemberRole.OWNER);

        mMenuCoordinator
                .getTabGroupActionListener(TAB_GROUP_TOKEN)
                .run(mView, TAB_ID, /* triggeringMotion= */ null);

        verify(mMenuCoordinator).buildMenuActionItems(any(), eq(TAB_GROUP_TOKEN));
        verify(mMenuCoordinator)
                .buildCollaborationMenuItems(mModelListCaptor.capture(), eq(MemberRole.OWNER));

        List<Integer> menuIds =
                List.of(
                        R.id.close_tab_group,
                        R.id.edit_group_name,
                        R.id.manage_sharing,
                        R.id.delete_shared_group);
        assertListMenuItemsAre(mModelListCaptor.getValue(), menuIds);

        mMenuCoordinator.dismiss();
    }

    @Test
    public void testBuildMenuItems_textAppearance() {
        ModelList modelList = new ModelList();
        mMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_TOKEN);

        for (int i = 0; i < modelList.size(); i++) {
            PropertyModel propertyModel = modelList.get(i).model;
            // The style was removed, so it should now be the default from ListItemBuilder.
            assertEquals(
                    "Should use default non-incognito style",
                    R.style.TextAppearance_BrowserUIListMenuItem,
                    propertyModel.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        }

        modelList = new ModelList();
        mIsIncognito = true;
        mMenuCoordinator.buildMenuActionItems(modelList, TAB_GROUP_TOKEN);

        for (int i = 0; i < modelList.size(); i++) {
            PropertyModel propertyModel = modelList.get(i).model;
            // For incognito, it should be the incognito default from ListItemBuilder.
            assertEquals(
                    "Incognito should use default incognito style",
                    R.style.TextAppearance_DensityAdaptive_TextLarge_Primary_Baseline_Light,
                    propertyModel.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
        }
    }

    @Test
    public void testShowMenu_IncognitoFromSupplier() {
        // The TabModel stays non-incognito, so the menu must ask the supplier.
        mIsIncognito = true;

        mMenuCoordinator.showMenu(mViewRectProvider, TAB_GROUP_TOKEN, /* focusable= */ true);
        verify(mMenuCoordinator)
                .createAndShowMenu(
                        any(),
                        any(),
                        anyBoolean(),
                        anyBoolean(),
                        anyInt(),
                        anyInt(),
                        any(),
                        /* isIncognito= */ eq(true));
        mMenuCoordinator.destroyMenuForTesting();

        mMenuCoordinator
                .getTabGroupActionListener(TAB_GROUP_TOKEN)
                .run(mView, TAB_ID, /* triggeringMotion= */ null);
        verify(mMenuCoordinator, times(2))
                .createAndShowMenu(
                        any(),
                        any(),
                        anyBoolean(),
                        anyBoolean(),
                        anyInt(),
                        anyInt(),
                        any(),
                        /* isIncognito= */ eq(true));
        mMenuCoordinator.dismiss();
    }

    @Test
    public void testShowMenu_recordsUserAction() {
        UserActionTester userActionTester = new UserActionTester();
        try {
            when(mViewRectProvider.isViewShown()).thenReturn(false);
            mMenuCoordinator.showMenu(mViewRectProvider, TAB_GROUP_TOKEN, /* focusable= */ true);
            assertEquals(0, userActionTester.getActionCount("TabGroupItemMenu.Shown"));

            when(mViewRectProvider.isViewShown()).thenReturn(true);
            AnchoredPopupWindow.setShowHookForTesting(() -> {});
            try {
                mMenuCoordinator.showMenu(
                        mViewRectProvider, TAB_GROUP_TOKEN, /* focusable= */ true);
                assertEquals(0, userActionTester.getActionCount("TabGroupItemMenu.Shown"));
                // The show hook prevents the popup from showing, so dismiss() does not fire
                // the onDismissListener that normally destroys mMenuHolder.
                mMenuCoordinator.dismiss();
                mMenuCoordinator.destroyMenuForTesting();
            } finally {
                AnchoredPopupWindow.setShowHookForTesting(null);
            }

            mMenuCoordinator.showMenu(mViewRectProvider, TAB_GROUP_TOKEN, /* focusable= */ true);
            assertEquals(1, userActionTester.getActionCount("TabGroupItemMenu.Shown"));
            mMenuCoordinator.destroyMenuForTesting();

            mMenuCoordinator
                    .getTabGroupActionListener(TAB_GROUP_TOKEN)
                    .run(mView, TAB_ID, /* triggeringMotion= */ null);
            assertEquals(2, userActionTester.getActionCount("TabGroupItemMenu.Shown"));
            mMenuCoordinator.dismiss();
        } finally {
            userActionTester.tearDown();
        }
    }

    private void assertListMenuItemsAre(ModelList modelList, List<Integer> menuIds) {
        assertEquals(menuIds.size(), modelList.size());
        for (int i = 0; i < menuIds.size(); i++) {
            PropertyModel propertyModel = modelList.get(i).model;
            assertEquals(
                    "Unexpected id for item " + i,
                    (int) menuIds.get(i),
                    (int) propertyModel.get(ListMenuItemProperties.MENU_ITEM_ID));
        }
    }
}
