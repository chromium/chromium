// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.ui.widget.AnchoredPopupWindow.HorizontalOrientation.MAX_AVAILABLE_SPACE;

import android.app.Activity;
import android.content.Context;
import android.content.res.Resources;
import android.view.View;

import androidx.annotation.DrawableRes;
import androidx.annotation.IdRes;
import androidx.annotation.StringRes;
import androidx.annotation.StyleRes;

import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.util.motion.MotionEventInfo;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.data_sharing.member_role.MemberRole;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.widget.AnchoredPopupWindow.HorizontalOrientation;
import org.chromium.ui.widget.RectProvider;
import org.chromium.ui.widget.ViewRectProvider;

import java.util.function.BooleanSupplier;

/**
 * A coordinator for the menu on tab group cards in GTS. It is responsible for creating a list of
 * menu items, setting up the menu and displaying the menu.
 */
@NullMarked
public class TabListGroupMenuCoordinator extends TabGroupOverflowMenuCoordinator {
    private final Activity mActivity;
    private final BooleanSupplier mIsIncognitoSupplier;
    private final BooleanSupplier mIsOffTheRecordSupplier;
    private boolean mIsMenuFocusableUponCreation;

    /**
     * @param onItemClicked A callback for listening to clicks.
     * @param isIncognitoSupplier Supplies whether the tab list uses the incognito look.
     * @param isOffTheRecordSupplier Supplies whether the tab list is off the record.
     * @param tabGroupSyncService Used to checking if a group is shared or synced.
     * @param collaborationService Used to fetch collaboration and group data.
     * @param activity The {@link Context} that the coordinator resides in.
     */
    public TabListGroupMenuCoordinator(
            OnItemClickedCallback<TabGroupId> onItemClicked,
            BooleanSupplier isIncognitoSupplier,
            BooleanSupplier isOffTheRecordSupplier,
            @Nullable TabGroupSyncService tabGroupSyncService,
            CollaborationService collaborationService,
            Activity activity) {
        super(
                R.layout.tab_switcher_action_menu_layout,
                R.layout.tab_switcher_action_menu_layout,
                onItemClicked,
                /* tabModelSupplier= */ null,
                /* multiInstanceManager= */ null,
                tabGroupSyncService,
                collaborationService,
                activity);
        mActivity = activity;
        mIsIncognitoSupplier = isIncognitoSupplier;
        mIsOffTheRecordSupplier = isOffTheRecordSupplier;
    }

    /**
     * Creates a {@link TabActionListener} that creates and shows the tab group overflow menu.
     *
     * @param tabGroupId The {@link TabGroupId} of the tab group.
     * @return The {@link TabActionListener} that opens the overflow menu.
     */
    TabActionListener getTabGroupActionListener(TabGroupId tabGroupId) {
        return new TabActionListener() {
            @Override
            public void run(View view, int tabId, @Nullable MotionEventInfo triggeringMotion) {
                mIsMenuFocusableUponCreation = true;
                createAndShowMenu(
                        new ViewRectProvider(view),
                        tabGroupId,
                        /* horizontalOverlapAnchor= */ true,
                        /* verticalOverlapAnchor= */ true,
                        /* animStyle= */ Resources.ID_NULL,
                        MAX_AVAILABLE_SPACE,
                        mActivity,
                        /* isIncognito= */ mIsIncognitoSupplier.getAsBoolean());
            }

            @Override
            public void run(View view, String syncId, @Nullable MotionEventInfo triggeringMotion) {
                // Intentional no-op.
            }
        };
    }

    /**
     * Show the context menu of the tab group.
     *
     * @param anchorViewRectProvider The context menu's anchor view rect provider. These are screen
     *     coordinates.
     * @param tabGroupId The tab group ID of the interacting tab group.
     * @param focusable True if the menu should be focusable by default, false otherwise.
     */
    public void showMenu(
            ViewRectProvider anchorViewRectProvider, TabGroupId tabGroupId, boolean focusable) {
        mIsMenuFocusableUponCreation = focusable;
        dismiss();

        if (!anchorViewRectProvider.isViewShown()) return;

        createAndShowMenu(
                anchorViewRectProvider,
                tabGroupId,
                /* horizontalOverlapAnchor= */ true,
                /* verticalOverlapAnchor= */ false,
                /* animStyle= */ Resources.ID_NULL,
                MAX_AVAILABLE_SPACE,
                mActivity,
                mIsIncognitoSupplier.getAsBoolean());
    }

    @Override
    protected void createAndShowMenu(
            RectProvider anchorViewRectProvider,
            TabGroupId id,
            boolean horizontalOverlapAnchor,
            boolean verticalOverlapAnchor,
            @StyleRes int animStyle,
            @HorizontalOrientation int horizontalOrientation,
            Activity activity,
            boolean isIncognito) {
        super.createAndShowMenu(
                anchorViewRectProvider,
                id,
                horizontalOverlapAnchor,
                verticalOverlapAnchor,
                animStyle,
                horizontalOrientation,
                activity,
                isIncognito);
        if (isMenuShowing()) {
            RecordUserAction.record("TabGroupItemMenu.Shown");
        }
    }

    @Override
    protected void afterCreate() {
        // Update the focusable state before the menu window is shown to prevent the menu from
        // stealing focus from other components.
        setMenuFocusable(mIsMenuFocusableUponCreation);
    }

    @Override
    protected void buildMenuActionItems(ModelList itemList, TabGroupId tabGroupId) {
        @Nullable String collaborationId = getCollaborationIdOrNull(tabGroupId);
        boolean hasCollaborationData =
                TabShareUtils.isCollaborationIdValid(collaborationId)
                        && mCollaborationService.getServiceStatus().isAllowedToJoin();
        boolean isIncognito = mIsIncognitoSupplier.getAsBoolean();
        boolean isOffTheRecord = mIsOffTheRecordSupplier.getAsBoolean();

        itemList.add(
                buildListItem(
                        R.string.close_tab_group_menu_item,
                        R.id.close_tab_group,
                        R.drawable.ic_tab_close_24dp,
                        isIncognito));
        itemList.add(
                buildListItem(
                        R.string.rename_tab_group_menu_item,
                        R.id.edit_group_name,
                        R.drawable.ic_edit_24dp,
                        isIncognito));

        if (!hasCollaborationData) {
            itemList.add(
                    buildListItem(
                            R.string.ungroup_tab_group_menu_item,
                            R.id.ungroup_tab,
                            R.drawable.ic_ungroup_tabs_24dp,
                            isIncognito));
            if (!isOffTheRecord && mCollaborationService.getServiceStatus().isAllowedToCreate()) {
                itemList.add(
                        buildListItem(
                                R.string.share_tab_group_menu_item,
                                R.id.share_group,
                                R.drawable.ic_group_24dp,
                                /* isIncognito= */ false));
            }
        } else {
            assert !isOffTheRecord;
            itemList.add(
                    buildListItem(
                            R.string.tab_grid_manage_button_text,
                            R.id.manage_sharing,
                            R.drawable.ic_group_24dp,
                            /* isIncognito= */ false));
        }

        // Delete does not make sense for off the record since the tab group is not saved to sync.
        if (mTabGroupSyncService != null && !isOffTheRecord && !hasCollaborationData) {

            itemList.add(
                    buildListItem(
                            R.string.delete_tab_group_menu_item,
                            R.id.delete_tab_group,
                            R.drawable.material_ic_delete_24dp,
                            /* isIncognito= */ false));
        }
    }

    @Override
    public void buildCollaborationMenuItems(ModelList itemList, @MemberRole int memberRole) {
        if (memberRole == MemberRole.OWNER) {

            itemList.add(
                    buildListItem(
                            R.string.delete_tab_group_menu_item,
                            R.id.delete_shared_group,
                            R.drawable.material_ic_delete_24dp,
                            /* isIncognito= */ false));
        } else if (memberRole == MemberRole.MEMBER) {
            itemList.add(
                    buildListItem(
                            R.string.leave_tab_group_menu_item,
                            R.id.leave_group,
                            R.drawable.material_ic_delete_24dp,
                            /* isIncognito= */ false));
        }
    }

    @Override
    protected int getMenuWidth(int anchorViewWidthPx) {
        return getDimensionPixelSize(R.dimen.tab_group_menu_with_icons_width);
    }

    private static ListItem buildListItem(
            @StringRes int titleRes,
            @IdRes int menuId,
            @DrawableRes int startIconId,
            boolean isIncognito) {
        return new ListItemBuilder()
                .withTitleRes(titleRes)
                .withMenuId(menuId)
                .withStartIconRes(startIconId)
                .withIsIncognito(isIncognito)
                .build();
    }
}
