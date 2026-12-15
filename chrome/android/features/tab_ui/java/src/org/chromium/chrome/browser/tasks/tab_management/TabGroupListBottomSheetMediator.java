// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.chrome.browser.tabmodel.TabGroupUtils.createNewGroupForTabs;
import static org.chromium.chrome.browser.tabmodel.TabGroupUtils.findSingleTabGroupIfPresent;

import android.content.Context;

import org.chromium.base.Token;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils.TabGroupCreationCallback;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils.TabMovedCallback;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListBottomSheetCoordinator.RowType;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListBottomSheetCoordinator.TabGroupListBottomSheetCoordinatorDelegate;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.List;
import java.util.Objects;

/**
 * Mediator class for the Tab Group List Bottom Sheet. This mediator contains the logic for bottom
 * sheet user interactions.
 */
@NullMarked
public class TabGroupListBottomSheetMediator {
    private final Context mContext;
    private final BottomSheetController mBottomSheetController;
    private final TabGroupListBottomSheetCoordinatorDelegate mDelegate;
    private final ModelList mModelList;
    private final TabModel mTabModel;
    private final @Nullable TabMovedCallback mTabMovedCallback;
    private final TabGroupCreationCallback mTabGroupCreationCallback;
    private final FaviconResolver mFaviconResolver;
    private final @Nullable TabGroupSyncService mTabGroupSyncService;
    private final @Nullable TabGroupUiActionHandler mTabGroupUiActionHandler;
    private final boolean mShowNewGroup;
    private boolean mCurrentlyShowing;

    private final BottomSheetObserver mBottomSheetObserver =
            new BottomSheetObserver() {

                @Override
                public void onSheetClosed(@StateChangeReason int reason) {
                    // This may be called when another bottom sheet was closed in order to show this
                    // bottom sheet.
                    if (!mCurrentlyShowing) return;
                    mCurrentlyShowing = false;
                    mBottomSheetController.removeObserver(mBottomSheetObserver);
                    mModelList.clear();
                    mDelegate.invalidateContentHeight();
                }

                @Override
                public void onSheetStateChanged(
                        @SheetState int newState, @StateChangeReason int reason) {
                    if (newState != SheetState.HIDDEN) return;
                    onSheetClosed(reason);
                }

                @Override
                public void onSheetContentChanged(@Nullable BottomSheetContent newContent) {
                    if (mDelegate.isSameContentView(newContent)) {
                        mCurrentlyShowing = true;
                        if (!mBottomSheetController.hasBottomInset()) {
                            mDelegate.addPadding();
                        }
                    }
                }
            };

    /**
     * @param context The {@link Context} to use.
     * @param modelList Side effect is adding items to this list.
     * @param tabModel Used to read current tab groups.
     * @param tabGroupCreationCallback Used to follow up on tab group creation.
     * @param tabMovedCallback Used to follow up on a tab being moved groups or ungrouped.
     * @param faviconResolver Used to fetch favicon images for some tabs.
     * @param tabGroupSyncService Used to fetch synced copy of tab groups.
     * @param tabGroupUiActionHandler For UI actions on tab groups.
     * @param bottomSheetController Used to interact with the bottom sheet.
     * @param delegate Called on {@link BottomSheetObserver} calls.
     * @param supportsShowNewGroup Whether the 'New Tab Group' row is supported.
     */
    public TabGroupListBottomSheetMediator(
            Context context,
            ModelList modelList,
            TabModel tabModel,
            TabGroupCreationCallback tabGroupCreationCallback,
            @Nullable TabMovedCallback tabMovedCallback,
            FaviconResolver faviconResolver,
            @Nullable TabGroupSyncService tabGroupSyncService,
            @Nullable TabGroupUiActionHandler tabGroupUiActionHandler,
            BottomSheetController bottomSheetController,
            TabGroupListBottomSheetCoordinatorDelegate delegate,
            boolean supportsShowNewGroup) {
        mContext = context;
        mModelList = modelList;
        mTabModel = tabModel;
        mTabGroupCreationCallback = tabGroupCreationCallback;
        mTabMovedCallback = tabMovedCallback;
        mFaviconResolver = faviconResolver;
        mTabGroupSyncService = tabGroupSyncService;
        mTabGroupUiActionHandler = tabGroupUiActionHandler;
        mBottomSheetController = bottomSheetController;
        mDelegate = delegate;
        mShowNewGroup = supportsShowNewGroup;
    }

    /**
     * Requests to show the bottom sheet content. Will not show if the user has already accepted the
     * notice.
     *
     * @param tabs The tabs to be added to a tab group.
     */
    void requestShowContent(List<Tab> tabs) {
        mDelegate.invalidateContentHeight();
        // Populate the list of tabs before sending the show-content request to the delegate.
        // This allows us to know the height of the bottom sheet.
        populateList(tabs);
        mBottomSheetController.addObserver(mBottomSheetObserver);

        @ShowContentResult int showResult = mDelegate.requestShowContent();
        if (showResult == ShowContentResult.QUEUED) {
            // Retract the queued sheet before removing the observer so it is not left in the queue
            // unobserved.
            mDelegate.hide(StateChangeReason.NONE);
        }
        if (showResult != ShowContentResult.SHOWN) {
            mBottomSheetController.removeObserver(mBottomSheetObserver);
        }
    }

    /** Destroys the mediator. */
    void destroy() {
        mBottomSheetController.removeObserver(mBottomSheetObserver);
    }

    /** Hides the bottom sheet. */
    void hide(@StateChangeReason int hideReason) {
        mDelegate.hide(hideReason);
    }

    /**
     * Populates the model list for the tab group list bottom sheet.
     *
     * @param tabs The tabs to be added to a tab group.
     */
    private void populateList(List<Tab> tabs) {
        mModelList.clear();
        @Nullable Token groupToNotBeIncluded =
                TabGroupId.toOptionalToken(findSingleTabGroupIfPresent(tabs));
        if (mShowNewGroup) {
            insertNewGroupRow(tabs);
        }

        populateTabGroups(tabs, groupToNotBeIncluded);
    }

    private void populateTabGroups(List<Tab> tabs, @Nullable Token groupToFilter) {
        Profile profile = mTabModel.getProfile();
        if (profile == null) {
            return;
        }
        GroupWindowChecker windowChecker =
                new GroupWindowChecker(mContext, mTabGroupSyncService, mTabModel);
        List<GroupWindowInfo> sortedTabGroups = windowChecker.getDefaultSortedGroupList();

        for (GroupWindowInfo tabGroup : sortedTabGroups) {
            if (groupToFilter != null && Objects.equals(groupToFilter, tabGroup.localId)) {
                continue;
            }
            if (!TabGroupUiUtils.isValidDestination(
                    profile, tabGroup, mTabGroupSyncService, mTabGroupUiActionHandler)) {
                continue;
            }

            TabGroupListBottomSheetRowMediator rowMediator =
                    new TabGroupListBottomSheetRowMediator(
                            tabGroup,
                            mTabModel,
                            mFaviconResolver,
                            mTabGroupSyncService,
                            mTabGroupUiActionHandler,
                            () -> hide(StateChangeReason.INTERACTION_COMPLETE),
                            mTabMovedCallback,
                            tabs);
            mModelList.add(
                    new MVCListAdapter.ListItem(RowType.EXISTING_GROUP, rowMediator.getModel()));
        }
    }

    private void insertNewGroupRow(List<Tab> tabs) {
        Runnable onClickRunnable =
                () -> {
                    RecordUserAction.record("TabGroupParity.BottomSheetRowSelection.NewGroup");
                    createNewGroupForTabs(
                            tabs, mTabModel, mTabMovedCallback, mTabGroupCreationCallback);
                    hide(BottomSheetController.StateChangeReason.INTERACTION_COMPLETE);
                };

        PropertyModel.Builder builder = new PropertyModel.Builder(TabGroupRowProperties.ALL_KEYS);
        builder.with(TabGroupRowProperties.ROW_CLICK_RUNNABLE, onClickRunnable);
        PropertyModel propertyModel = builder.build();
        mModelList.add(new MVCListAdapter.ListItem(RowType.NEW_GROUP, propertyModel));
    }
}
