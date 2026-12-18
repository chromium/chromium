// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static android.view.View.GONE;
import static android.view.View.VISIBLE;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils.isTitleUnset;
import static org.chromium.ui.listmenu.BasicListMenu.buildMenuDivider;
import static org.chromium.ui.listmenu.ListItemType.SUBMENU_HEADER;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.Context;
import android.content.res.Resources;
import android.database.DataSetObserver;
import android.os.Handler;
import android.os.Looper;
import android.text.Editable;
import android.view.GestureDetector;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.ListAdapter;
import android.widget.ListView;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.compositor.overlays.strip.TabContextMenuCoordinator.TabStripLayoutType;
import org.chromium.chrome.browser.compositor.overlays.strip.TabStripMenuMetricsUtils.GroupMenuAction;
import org.chromium.chrome.browser.data_sharing.DataSharingTabManager;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.InstanceInfo;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParamsUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadata;
import org.chromium.chrome.browser.tabmodel.TabGroupMetadataExtractor;
import org.chromium.chrome.browser.tabmodel.TabGroupObserver;
import org.chromium.chrome.browser.tabmodel.TabGroupTitleUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tasks.tab_management.TabOverflowMenuHolder;
import org.chromium.chrome.browser.tasks.tab_management.TabShareUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabStripReorderingHelper;
import org.chromium.chrome.browser.tasks.tab_management.TabUiUtils;
import org.chromium.chrome.browser.tasks.tab_management.color_picker.TabGroupColorPickerContainer;
import org.chromium.chrome.browser.tasks.tab_management.color_picker.TabGroupColorPickerCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.color_picker.TabGroupColorPickerCoordinator.TabGroupColorPickerLayoutType;
import org.chromium.chrome.browser.tasks.tab_management.color_picker.TabGroupColorPickerType;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.collaboration.CollaborationServiceLeaveOrDeleteEntryPoint;
import org.chromium.components.collaboration.CollaborationServiceShareOrManageEntryPoint;
import org.chromium.components.data_sharing.member_role.MemberRole;
import org.chromium.components.tab_group_sync.EitherId.EitherGroupId;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.KeyboardVisibilityDelegate.KeyboardVisibilityListener;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.modelutil.MVCListAdapter;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.text.EmptyTextWatcher;
import org.chromium.ui.util.MotionEventUtils;
import org.chromium.ui.widget.AnchoredPopupWindow.HorizontalOrientation;
import org.chromium.ui.widget.RectProvider;

import java.util.List;
import java.util.Objects;
import java.util.function.BiConsumer;
import java.util.function.Supplier;

/**
 * A coordinator for the context menu on the tab strip by long-pressing on the group titles. It is
 * responsible for creating a list of menu items, setting up the menu and displaying the menu.
 */
@NullMarked
public class TabGroupContextMenuCoordinator extends TabStripReorderingHelper<TabGroupId> {
    private static final long LIVE_TITLE_UPDATE_DEBOUNCE_MS = 100;

    private final Context mContext;
    private @MonotonicNonNull View mContentView;
    private @MonotonicNonNull EditText mGroupTitleEditText;
    private @MonotonicNonNull TabGroupColorPickerCoordinator mTabGroupColorPickerCoordinator;
    private TabGroupId mTabGroupId;

    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private final Runnable mDebouncedLiveUpdateRunnable = this::applyLiveTitleUpdate;

    // Title currently modified by the user through the edit box. This does not include previously
    // updated or default title.
    private @Nullable String mCurrentModifiedTitle;
    private boolean mIsPresetTitleUsed;
    private @Nullable String mInitialTitle;
    private final WindowAndroid mWindowAndroid;
    private final @TabStripLayoutType int mTabStripLayout;
    private @Nullable Runnable mOnMenuDismissedCallback;
    private final KeyboardVisibilityListener mKeyboardVisibilityListener;
    private final @Nullable TabListDataProvider mDataProvider;

    @SuppressWarnings("HidingField")
    protected CollaborationService mCollaborationService;

    private final TabGroupObserver mTabGroupObserver =
            new TabGroupObserver() {
                @Override
                public void didChangeTabGroupTitle(TabGroupId tabGroupId, String newTitle) {
                    if (isMenuShowing() && mTabGroupId.equals(tabGroupId)) {
                        if (mGroupTitleEditText != null) {
                            String currentText = mGroupTitleEditText.getText().toString();
                            boolean isTextUnchanged = currentText.equals(newTitle);
                            boolean isLocalReset =
                                    isTitleUnset(newTitle)
                                            && (currentText.isEmpty()
                                                    || currentText.equals(getDefaultTitle()));

                            // Suppress setText if the change originated from local editing in the
                            // EditText to prevent resetting cursor position and breaking active
                            // input.
                            if (isTextUnchanged || isLocalReset) {
                                return;
                            }
                        }
                        mInitialTitle = newTitle == null ? "" : newTitle;
                        setExistingOrDefaultTitle(newTitle);
                    }
                }

                @Override
                public void didChangeTabGroupColor(
                        TabGroupId tabGroupId, @TabGroupColorId int newColor) {
                    if (isMenuShowing() && mTabGroupId.equals(tabGroupId)) {
                        setSelectedColorItem(newColor);
                    }
                }
            };

    private TabGroupContextMenuCoordinator(
            Supplier<TabModel> tabModelSupplier,
            MultiInstanceManager multiInstanceManager,
            WindowAndroid windowAndroid,
            @Nullable TabGroupSyncService tabGroupSyncService,
            DataSharingTabManager dataSharingTabManager,
            CollaborationService collaborationService,
            BiConsumer<TabGroupId, Boolean> reorderFunction,
            @TabClosingSource int tabClosingSource,
            @TabStripLayoutType int tabStripLayout,
            @Nullable Runnable onMenuDismissedCallback,
            @Nullable TabListDataProvider dataProvider) {
        super(
                R.layout.tab_strip_group_menu_layout,
                R.layout.tab_switcher_action_menu_layout,
                getMenuItemClickedCallback(
                        assumeNonNull(windowAndroid.getActivity().get()),
                        tabModelSupplier,
                        multiInstanceManager,
                        dataSharingTabManager,
                        tabClosingSource,
                        tabStripLayout,
                        dataProvider),
                tabModelSupplier,
                multiInstanceManager,
                tabGroupSyncService,
                collaborationService,
                assumeNonNull(windowAndroid.getActivity().get()),
                reorderFunction);
        mWindowAndroid = windowAndroid;
        mContext = windowAndroid.getActivity().get();
        mTabStripLayout = tabStripLayout;
        mOnMenuDismissedCallback = onMenuDismissedCallback;
        mDataProvider = dataProvider;
        mKeyboardVisibilityListener =
                new KeyboardVisibilityListener() {
                    @Override
                    public void keyboardObscuringChanged(boolean isObscuring) {
                        if (!isObscuring) {
                            updateTabGroupTitle();
                        }

                        // Determine whether to update the menu layout based on visibility and
                        // layout
                        // type. Only update on menu show for vertical tabs; re-laying out on hide
                        // causes vertical tabs to flip-flop above/below the anchor and jump
                        // jarringly.
                        boolean shouldUpdateLayout =
                                !isObscuring
                                        ? mTabStripLayout == TabStripLayoutType.HORIZONTAL
                                        : isMenuShowing();

                        if (shouldUpdateLayout) {
                            // Using .post() to ensure the Android OS has finished resizing the
                            // window (shrinking the visible viewport) to accommodate the keyboard
                            // before we calculate the menu's new positioning coordinates (layout
                            // pass).
                            assumeNonNull(mContentView)
                                    .post(TabGroupContextMenuCoordinator.this::updateMenuLayout);
                        }
                    }
                };
        getTabModel().addTabGroupObserver(mTabGroupObserver);
        mCollaborationService = collaborationService;
    }

    /**
     * Creates the TabGroupContextMenuCoordinator object.
     *
     * @param tabModel The {@link TabModel} to act on. Should have a {@link Profile}.
     * @param multiInstanceManager The {@link MultiInstanceManager} that may be used to move the
     *     group to another window.
     * @param windowAndroid The {@link WindowAndroid} current window.
     * @param dataSharingTabManager The {@link DataSharingTabManager} managing communication between
     *     UI and DataSharing services.
     * @param reorderFunction Callback to run when reordering tabs.
     * @param tabClosingSource The {@link TabClosingSource} indicating where the tab is closed from.
     * @param tabStripLayout The active {@link TabStripLayoutType}.
     * @param onMenuDismissedCallback Callback invoked when the context menu is dismissed.
     * @param dataProvider The {@link TabListDataProvider} for the list, or {@code null} without
     *     one.
     */
    public static TabGroupContextMenuCoordinator createContextMenuCoordinator(
            TabModel tabModel,
            MultiInstanceManager multiInstanceManager,
            WindowAndroid windowAndroid,
            DataSharingTabManager dataSharingTabManager,
            BiConsumer<TabGroupId, Boolean> reorderFunction,
            @TabClosingSource int tabClosingSource,
            @TabStripLayoutType int tabStripLayout,
            @Nullable Runnable onMenuDismissedCallback,
            @Nullable TabListDataProvider dataProvider) {
        Profile profile = assumeNonNull(tabModel.getProfile());

        @Nullable TabGroupSyncService tabGroupSyncService =
                profile.isOffTheRecord() ? null : TabGroupSyncServiceFactory.getForProfile(profile);

        CollaborationService collaborationService =
                CollaborationServiceFactory.getForProfile(profile);

        return new TabGroupContextMenuCoordinator(
                () -> tabModel,
                multiInstanceManager,
                windowAndroid,
                tabGroupSyncService,
                dataSharingTabManager,
                collaborationService,
                reorderFunction,
                tabClosingSource,
                tabStripLayout,
                onMenuDismissedCallback,
                dataProvider);
    }

    @VisibleForTesting
    static OnItemClickedCallback<TabGroupId> getMenuItemClickedCallback(
            Activity activity,
            Supplier<TabModel> tabModelSupplier,
            MultiInstanceManager multiInstanceManager,
            DataSharingTabManager dataSharingTabManager,
            @TabClosingSource int tabClosingSource,
            @TabStripLayoutType int tabStripLayout,
            @Nullable TabListDataProvider dataProvider) {
        return (menuId, tabGroupId, collaborationId, listViewTouchTracker) -> {
            TabModel tabModel = tabModelSupplier.get();
            if (dataProvider != null
                    ? dataProvider.getTabModelForTabGroupId(tabGroupId) == null
                    : !tabModel.containsTabGroup(tabGroupId)) {
                return;
            }

            EitherGroupId eitherId = EitherGroupId.createLocalId(new LocalTabGroupId(tabGroupId));

            if (menuId == R.id.ungroup_tab) {
                TabUiUtils.ungroupTabGroup(tabModel, tabGroupId);
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.UNGROUP, tabStripLayout);
            } else if (menuId == R.id.copy_links_menu_id) {
                List<Tab> tabs =
                        dataProvider != null
                                ? dataProvider.getTabsInGroup(tabGroupId)
                                : tabModel.getTabsInGroup(tabGroupId);
                boolean isOffTheRecord =
                        dataProvider != null
                                ? dataProvider.isOffTheRecord()
                                : tabModel.isOffTheRecord();
                TabCopyLinksUtils.copyLinks(activity, tabs, isOffTheRecord);
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.COPY_LINKS, tabStripLayout);
            } else if (menuId == R.id.close_tab_group) {
                boolean allowUndo = TabClosureParamsUtils.shouldAllowUndo(listViewTouchTracker);
                TabUiUtils.closeTabGroup(
                        tabModel,
                        tabGroupId,
                        tabClosingSource,
                        allowUndo,
                        /* hideTabGroups= */ true,
                        /* didCloseCallback= */ null);
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.CLOSE_GROUP, tabStripLayout);
            } else if (menuId == R.id.delete_tab_group) {
                boolean allowUndo = TabClosureParamsUtils.shouldAllowUndo(listViewTouchTracker);
                TabUiUtils.closeTabGroup(
                        tabModel,
                        tabGroupId,
                        tabClosingSource,
                        allowUndo,
                        /* hideTabGroups= */ false,
                        /* didCloseCallback= */ null);
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.DELETE_GROUP, tabStripLayout);
            } else if (menuId == R.id.open_new_tab_in_group) {
                UrlConstantResolver resolver =
                        UrlConstantResolverFactory.getForProfile(tabModel.getProfile());
                TabGroupUtils.openUrlInGroup(
                        tabModel,
                        resolver.getNtpUrl(),
                        tabGroupId,
                        TabLaunchType.FROM_TAB_GROUP_UI);
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.NEW_TAB_IN_GROUP, tabStripLayout);
            } else if (menuId == R.id.move_to_other_window_menu_id) {
                boolean isOffTheRecord =
                        dataProvider != null
                                ? dataProvider.isOffTheRecord()
                                : tabModel.isOffTheRecord();
                if (MultiWindowUtils.getInstanceCount(
                                getActiveInstanceTypeForProfileType(isOffTheRecord))
                        == 1) {
                    TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                            GroupMenuAction.MOVE_GROUP_TO_NEW_WINDOW, tabStripLayout);
                } else {
                    TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                            GroupMenuAction.MOVE_GROUP_TO_ANOTHER_WINDOW, tabStripLayout);
                }
                TabModel currentTabModel = tabModelSupplier.get();
                @Nullable TabGroupMetadata tabGroupMetadata =
                        TabGroupMetadataExtractor.extractTabGroupMetadata(
                                currentTabModel,
                                currentTabModel.getTabsInGroup(tabGroupId),
                                TabWindowManagerSingleton.getInstance().getIdForWindow(activity),
                                assumeNonNull(currentTabModel.getTabAt(currentTabModel.index()))
                                        .getId());
                if (tabGroupMetadata != null) {
                    moveAndCleanupSource(
                            multiInstanceManager,
                            () ->
                                    MultiInstanceOrchestratorFactory.getInstance()
                                            .moveTabGroupToOtherWindow(
                                                    tabGroupMetadata, NewWindowAppSource.MENU));
                }
            } else if (menuId == R.id.share_group) {
                // Create the group share flow and display the share bottom sheet.
                dataSharingTabManager.createOrManageFlow(
                        eitherId,
                        CollaborationServiceShareOrManageEntryPoint
                                .ANDROID_TAB_GROUP_CONTEXT_MENU_SHARE,
                        /* createGroupFinishedCallback= */ null);
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.SHARE_GROUP, tabStripLayout);
            } else if (menuId == R.id.manage_sharing) {
                dataSharingTabManager.createOrManageFlow(
                        eitherId,
                        CollaborationServiceShareOrManageEntryPoint
                                .ANDROID_TAB_GROUP_CONTEXT_MENU_MANAGE,
                        /* createGroupFinishedCallback= */ null);
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.MANAGE_SHARING, tabStripLayout);
            } else if (menuId == R.id.recent_activity
                    && TabShareUtils.isCollaborationIdValid(collaborationId)) {
                dataSharingTabManager.showRecentActivity(activity, collaborationId);
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.RECENT_ACTIVITY, tabStripLayout);
            } else if (menuId == R.id.delete_shared_group) {
                dataSharingTabManager.leaveOrDeleteFlow(
                        eitherId,
                        CollaborationServiceLeaveOrDeleteEntryPoint
                                .ANDROID_TAB_GROUP_CONTEXT_MENU_DELETE);
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.DELETE_SHARED_GROUP, tabStripLayout);
            } else if (menuId == R.id.leave_group) {
                dataSharingTabManager.leaveOrDeleteFlow(
                        eitherId,
                        CollaborationServiceLeaveOrDeleteEntryPoint
                                .ANDROID_TAB_GROUP_CONTEXT_MENU_LEAVE);
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.LEAVE_SHARED_GROUP, tabStripLayout);
            }
        };
    }

    /**
     * Show the context menu of the tab group.
     *
     * @param anchorViewRectProvider The context menu's anchor view rect provider. These are screen
     *     coordinates.
     * @param tabGroupId The tab group ID of the interacting tab group.
     */
    @Initializer
    public void showMenu(RectProvider anchorViewRectProvider, TabGroupId tabGroupId) {
        mTabGroupId = tabGroupId;
        mHandler.removeCallbacks(mDebouncedLiveUpdateRunnable);
        mCurrentModifiedTitle = null;
        mInitialTitle = getTabGroupTitle(tabGroupId);
        createAndShowMenu(
                anchorViewRectProvider,
                tabGroupId,
                /* horizontalOverlapAnchor= */ true,
                /* verticalOverlapAnchor= */ false,
                /* animStyle= */ Resources.ID_NULL,
                HorizontalOrientation.LAYOUT_DIRECTION,
                assumeNonNull(mWindowAndroid.getActivity().get()),
                isIncognitoBranded());
        TabStripMenuMetricsUtils.recordGroupMenuUserAction(GroupMenuAction.SHOWN, mTabStripLayout);
    }

    @Override
    protected void buildCustomView(View contentView, boolean isIncognito) {
        mContentView = contentView;

        buildTitleEditor(mContentView, mContext, isIncognito);

        buildColorEditor(mContentView, mContext, isIncognito);
    }

    @Override
    protected void buildMenuActionItems(ModelList itemList, TabGroupId id) {
        boolean isIncognito = isIncognitoBranded();
        boolean isOffTheRecord = isOffTheRecord();
        @Nullable String collaborationId = getCollaborationIdOrNull(id);
        boolean hasCollaborationData =
                TabShareUtils.isCollaborationIdValid(collaborationId)
                        && mCollaborationService.getServiceStatus().isAllowedToJoin();
        itemList.add(buildMenuDivider(isIncognito));

        itemList.add(
                new ListItemBuilder()
                        .withTitleRes(R.string.open_new_tab_in_group_context_menu_item)
                        .withMenuId(R.id.open_new_tab_in_group)
                        .withIsIncognito(isIncognito)
                        .build());

        if (ChromeFeatureList.sTabCopyLinks.isEnabled()) {
            List<Tab> tabs = getTabsInGroup(id);
            itemList.add(TabCopyLinksUtils.createCopyLinksItem(mContext, tabs, isIncognito));
        }

        if (!hasCollaborationData) {
            itemList.add(
                    new ListItemBuilder()
                            .withTitleRes(R.string.ungroup_tab_group_menu_item)
                            .withMenuId(R.id.ungroup_tab)
                            .withIsIncognito(isIncognito)
                            .build());
        }

        if (!isOffTheRecord
                && mCollaborationService != null
                && mCollaborationService.getServiceStatus().isAllowedToCreate()
                && !hasCollaborationData) {
            itemList.add(
                    new ListItemBuilder()
                            .withTitleRes(R.string.share_tab_group_context_menu_item)
                            .withMenuId(R.id.share_group)
                            .build());
        }

        itemList.add(
                new ListItemBuilder()
                        .withTitleRes(R.string.tab_grid_dialog_toolbar_close_group)
                        .withMenuId(R.id.close_tab_group)
                        .withIsIncognito(isIncognito)
                        .build());

        if (MultiWindowUtils.isMultiInstanceApi31Enabled() && mMultiInstanceManager != null) {
            int totalTabCount = getTabModel().getTabCountSupplier().get();
            TabGroupMetadata tabGroupMetadata = assertNonNull(getTabGroupMetadata(id));
            int groupTabCount = tabGroupMetadata.tabIdsToUrls.size();
            int activeInstanceCount =
                    MultiWindowUtils.getInstanceCount(
                            getActiveInstanceTypeForProfileType(isOffTheRecord));
            boolean currentWindowHasOtherTabs = totalTabCount > groupTabCount;
            // Support moving the tab group to another window only if there are tabs other than the
            // group tabs, or if there are other active instances to move the tab group to.
            if (currentWindowHasOtherTabs || activeInstanceCount > 1) {
                itemList.add(
                        createMoveToWindowItem(
                                id,
                                isIncognito,
                                R.plurals.move_group_to_another_window_context_menu_item,
                                R.id.move_to_other_window_menu_id,
                                currentWindowHasOtherTabs));
            }
        }

        boolean isVerticalTabs = mTabStripLayout == TabStripLayoutType.VERTICAL;
        int moveStartStringId =
                isVerticalTabs ? R.string.move_tab_group_up : R.string.move_tab_group_left;
        int moveEndStringId =
                isVerticalTabs ? R.string.move_tab_group_down : R.string.move_tab_group_right;

        List<MVCListAdapter.ListItem> reorderItems =
                createReorderItems(
                        id,
                        assumeNonNull(mContext).getString(moveStartStringId),
                        mContext.getString(moveEndStringId),
                        isIncognito,
                        isVerticalTabs);
        // Need to check list is non-empty before calling addAll; otherwise we get assertion error.
        if (!reorderItems.isEmpty()) itemList.addAll(reorderItems);

        // Delete does not make sense for off the record since the tab group is not saved to sync.
        if ((mTabGroupSyncService != null) && !isOffTheRecord && !hasCollaborationData) {
            itemList.add(buildMenuDivider(isIncognito));

            itemList.add(
                    new ListItemBuilder()
                            .withTitleRes(R.string.tab_grid_dialog_toolbar_delete_group)
                            .withMenuId(R.id.delete_tab_group)
                            .build());
        }
    }

    @Override
    public void buildCollaborationMenuItems(ModelList itemList, @MemberRole int memberRole) {
        if (memberRole != MemberRole.UNKNOWN) {
            int insertionIndex = getMenuItemIndex(itemList, R.id.close_tab_group);

            itemList.add(
                    insertionIndex++,
                    new ListItemBuilder()
                            .withTitleRes(R.string.tab_grid_dialog_toolbar_manage_sharing)
                            .withMenuId(R.id.manage_sharing)
                            .build());

            itemList.add(
                    insertionIndex++,
                    new ListItemBuilder()
                            .withTitleRes(R.string.tab_grid_dialog_toolbar_recent_activity)
                            .withMenuId(R.id.recent_activity)
                            .build());
        }

        if (memberRole == MemberRole.OWNER) {
            itemList.add(buildMenuDivider(/* isIncognito= */ false));

            itemList.add(
                    new ListItemBuilder()
                            .withTitleRes(R.string.tab_grid_dialog_toolbar_delete_group)
                            .withMenuId(R.id.delete_shared_group)
                            .build());
        } else if (memberRole == MemberRole.MEMBER) {
            itemList.add(buildMenuDivider(/* isIncognito= */ false));

            itemList.add(
                    new ListItemBuilder()
                            .withTitleRes(R.string.tab_grid_dialog_toolbar_leave_group)
                            .withMenuId(R.id.leave_group)
                            .build());
        }
        resizeMenu();
    }

    /**
     * Calculates and sets the ListView height to prevent collapse when nested in a ScrollView. The
     * ListView behaves like a LinearLayout and relies on the ScrollView for proper scrolling to
     * ensure scrolling for the custom views.
     */
    @Override
    protected void afterCreate() {
        assert mContentView != null : "Menu view should not be null";

        if (mTabStripLayout == TabStripLayoutType.HORIZONTAL) {
            setMenuSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING);
        } else if (mTabStripLayout == TabStripLayoutType.VERTICAL) {
            // Allow the root ScrollView to take initial focus before its descendants so that
            // TabOverflowMenuHolder#show() focuses the ScrollView at the top instead of focusing
            // the bottom ListView (which would auto-scroll past the group title and color picker)
            // or the group title EditText.
            mContentView.setFocusable(/* focusable= */ true);
            mContentView.setFocusableInTouchMode(/* focusableInTouchMode= */ true);
            ((ViewGroup) mContentView)
                    .setDescendantFocusability(ViewGroup.FOCUS_BEFORE_DESCENDANTS);
        }

        ListView listView = mContentView.findViewById(R.id.tab_group_action_menu_list);

        ListAdapter listAdapter = listView.getAdapter();
        if (listAdapter == null) {
            return;
        }

        setScrollabilityAndSize(listView, listAdapter);

        listAdapter.registerDataSetObserver(
                new DataSetObserver() {
                    @Override
                    public void onChanged() {
                        setScrollabilityAndSize(listView, listAdapter);
                        boolean shouldShowTitleEditor =
                                (listAdapter.getItemViewType(0) != SUBMENU_HEADER);
                        if (mGroupTitleEditText != null) {
                            mGroupTitleEditText.setVisibility(
                                    shouldShowTitleEditor ? VISIBLE : GONE);
                        }
                        if (mTabGroupColorPickerCoordinator != null) {
                            mTabGroupColorPickerCoordinator
                                    .getContainerView()
                                    .setVisibility(shouldShowTitleEditor ? VISIBLE : GONE);
                        }
                    }
                });
    }

    @Override
    protected int[] getDesiredContentDimensions(ListAdapter adapter, ListView listView) {
        boolean isInSubmenu = (adapter.getItemViewType(0) == SUBMENU_HEADER);
        int minWidth = getDimensionPixelSize(R.dimen.menu_width_min);
        int absoluteMaxWidth =
                getDimensionPixelSize(R.dimen.tab_strip_group_context_menu_max_width);
        int margin = getDimensionPixelSize(R.dimen.menu_horizontal_margin);
        int windowWidth = mContext.getResources().getDisplayMetrics().widthPixels;

        int maxItemWidth = 0;

        // When not in a submenu, the menu also includes a title editor and a color picker.
        // We need to ensure that the menu width is large enough to accommodate these
        // components as well. The color picker is the one we care about, since the other is an
        // text editing box that will match its parent's width.
        if (!isInSubmenu && mTabGroupColorPickerCoordinator != null) {
            TabGroupColorPickerContainer colorPicker =
                    mTabGroupColorPickerCoordinator.getContainerView();
            if (colorPicker.getTabGroupColorPickerLayoutType()
                    == TabGroupColorPickerLayoutType.DYNAMIC) {
                if (colorPicker.getVisibility() == VISIBLE) {
                    int singleRowWidth = colorPicker.getSingleRowWidth();
                    if (singleRowWidth < absoluteMaxWidth) {
                        maxItemWidth = Math.max(maxItemWidth, singleRowWidth);
                    } else {
                        maxItemWidth = Math.max(maxItemWidth, colorPicker.getDoubleRowWidth());
                    }
                }
            }
        }

        int[] contentDimensions = UiUtils.computeListAdapterContentDimensions(adapter, listView);
        maxItemWidth = Math.max(maxItemWidth, contentDimensions[0]);

        int width =
                UiUtils.computeMenuWidth(
                        maxItemWidth + listView.getPaddingLeft() + listView.getPaddingRight(),
                        minWidth,
                        absoluteMaxWidth,
                        margin,
                        windowWidth);
        return new int[] {width, contentDimensions[1]};
    }

    private void setScrollabilityAndSize(ListView listView, ListAdapter listAdapter) {
        boolean isInSubmenu = (listAdapter.getItemViewType(0) == SUBMENU_HEADER);
        listView.setScrollContainer(isInSubmenu);

        int[] dimensions = getDesiredContentDimensions(listAdapter, listView);
        int width = dimensions[0];
        int totalHeight = dimensions[1];

        // Set the width on the ScrollView's child (the LinearLayout) to ensure all components
        // (title editor, color picker, and list items) share the same width and dividers
        // extend to the full width of the menu.
        View container = ((ViewGroup) assumeNonNull(mContentView)).getChildAt(0);
        ViewGroup.LayoutParams containerParams = container.getLayoutParams();
        containerParams.width = width;
        container.setLayoutParams(containerParams);

        TabOverflowMenuHolder<TabGroupId> menuHolder = getMenuHolder();
        if (menuHolder != null) {
            // This needs to be called again since the width may have changed with the data.
            menuHolder.setDesiredContentWidth(width);
        }

        ViewGroup.LayoutParams params = listView.getLayoutParams();
        params.height = totalHeight + listView.getPaddingTop() + listView.getPaddingBottom();
        params.width = ViewGroup.LayoutParams.MATCH_PARENT;
        listView.setLayoutParams(params);

        resizeMenu();
    }

    private int getMenuItemIndex(ModelList itemList, int menuItemId) {
        for (int i = 0; i < itemList.size(); i++) {
            PropertyModel model = itemList.get(i).model;
            if (model.containsKeyEqualTo(ListMenuItemProperties.MENU_ITEM_ID, menuItemId)) {
                return i;
            }
        }
        return itemList.size();
    }

    @Override
    protected void onMenuDismissed() {
        // TODO(Crbug.com/360044398) Record user action dismiss without any action taken.
        updateTabGroupTitle();
        mWindowAndroid
                .getKeyboardDelegate()
                .removeKeyboardVisibilityListener(mKeyboardVisibilityListener);
        if (mOnMenuDismissedCallback != null) {
            mOnMenuDismissedCallback.run();
        }
    }

    @Override
    protected int getMenuWidth(int anchorViewWidthPx) {
        return getDimensionPixelSize(R.dimen.tab_strip_group_context_menu_max_width);
    }

    @Override
    protected @Nullable String getCollaborationIdOrNull(TabGroupId id) {
        return TabShareUtils.getCollaborationIdOrNull(id, mTabGroupSyncService);
    }

    @Override
    @RequiresNonNull("mMultiInstanceManager")
    protected void moveToNewWindow(TabGroupId groupId) {
        @Nullable TabGroupMetadata tabGroupMetadata = getTabGroupMetadata(groupId);
        if (tabGroupMetadata == null) return;
        TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                GroupMenuAction.MOVE_GROUP_TO_NEW_WINDOW, mTabStripLayout);
        moveAndCleanupSource(
                mMultiInstanceManager,
                () ->
                        mMultiInstanceOrchestrator.moveTabGroupToNewWindow(
                                tabGroupMetadata, NewWindowAppSource.MENU));
    }

    @Override
    @RequiresNonNull("mMultiInstanceManager")
    protected void moveToWindow(InstanceInfo instanceInfo, TabGroupId groupId) {
        @Nullable TabGroupMetadata tabGroupMetadata = getTabGroupMetadata(groupId);
        if (tabGroupMetadata == null) return;
        TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                GroupMenuAction.MOVE_GROUP_TO_ANOTHER_WINDOW, mTabStripLayout);
        moveAndCleanupSource(
                mMultiInstanceManager,
                () ->
                        mMultiInstanceOrchestrator.moveTabGroupToWindowByIdChecked(
                                instanceInfo.instanceId,
                                tabGroupMetadata,
                                TabList.INVALID_TAB_INDEX,
                                /* bringToFront= */ true));
    }

    @Override
    protected boolean canItemMoveTowardStart(TabGroupId groupId) {
        TabModel tabModel = getTabModel();
        Tab firstTab = tabModel.getTabsInGroup(groupId).get(0);
        int idx = tabModel.indexOf(firstTab);
        return idx > tabModel.findFirstNonPinnedTabIndex();
    }

    @Override
    protected boolean canItemMoveTowardEnd(TabGroupId groupId) {
        TabModel tabModel = getTabModel();
        List<Tab> tabs = tabModel.getTabsInGroup(groupId);
        for (Tab tab : tabs) {
            if (tab.getIsPinned()) return false;
        }
        Tab lastTab = tabs.get(tabs.size() - 1);
        int idx = tabModel.indexOf(lastTab);
        return idx < tabModel.getCount() - 1;
    }

    private @Nullable TabGroupMetadata getTabGroupMetadata(TabGroupId groupId) {
        TabModel tabModel = getTabModel();
        return TabGroupMetadataExtractor.extractTabGroupMetadata(
                tabModel,
                tabModel.getTabsInGroup(groupId),
                TabWindowManagerSingleton.getInstance()
                        .getIdForWindow(assumeNonNull(mWindowAndroid.getActivity().get())),
                assumeNonNull(tabModel.getTabAt(tabModel.index())).getId());
    }

    private void updateTabGroupColor() {
        if (mTabGroupColorPickerCoordinator == null) return;
        @TabGroupColorId
        int newColor =
                assertNonNull(mTabGroupColorPickerCoordinator.getSelectedColorSupplier().get());
        if (TabUiUtils.updateTabGroupColor(getTabModel(), mTabGroupId, newColor)) {
            TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                    GroupMenuAction.COLOR_CHANGED, mTabStripLayout);
        }
    }

    private void setSelectedColorItem(@TabGroupColorId int newColor) {
        if (mTabGroupColorPickerCoordinator == null) return;
        mTabGroupColorPickerCoordinator.setSelectedColorItem(newColor);
    }

    private void applyLiveTitleUpdate() {
        if (mCurrentModifiedTitle == null) return;
        try (TraceEvent e =
                TraceEvent.scoped("TabGroupContextMenuCoordinator.applyLiveTitleUpdate")) {
            String newTitle = mCurrentModifiedTitle;

            if (isTitleUnset(newTitle) || newTitle.equals(getDefaultTitle())) {
                // Delete the title in TabModel so the tab strip visually updates to the default
                // ("N tabs"), without clobbering the text in the active EditText.
                getTabModel().deleteTabGroupTitle(mTabGroupId);
            } else {
                TabUiUtils.updateTabGroupTitle(getTabModel(), mTabGroupId, newTitle);
            }
        }
    }

    @VisibleForTesting
    void updateTabGroupTitle() {
        mHandler.removeCallbacks(mDebouncedLiveUpdateRunnable);
        applyLiveTitleUpdate();

        if (mCurrentModifiedTitle != null
                && (isTitleUnset(mCurrentModifiedTitle)
                        || mCurrentModifiedTitle.equals(getDefaultTitle()))) {
            setExistingOrDefaultTitle(getDefaultTitle());
        }

        recordTitleChangeMetrics();
        mCurrentModifiedTitle = null;
    }

    private void recordTitleChangeMetrics() {
        String finalTitle = getTabModel().getTabGroupTitle(mTabGroupId);
        if (finalTitle == null) finalTitle = "";
        if (!Objects.equals(mInitialTitle, finalTitle)) {
            if (isTitleUnset(finalTitle)) {
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.TITLE_RESET, mTabStripLayout);
            } else {
                TabStripMenuMetricsUtils.recordGroupMenuUserAction(
                        GroupMenuAction.TITLE_CHANGED, mTabStripLayout);
            }
            mInitialTitle = finalTitle;
        }
    }

    private void setExistingOrDefaultTitle(String s) {
        // Flip `IsPresetTitleUsed`to prevent `TextWatcher` from treating `#setText` as a title
        // update.
        mIsPresetTitleUsed = true;
        mCurrentModifiedTitle = null;
        if (mGroupTitleEditText != null) mGroupTitleEditText.setText(s);
    }

    private String getDefaultTitle() {
        return TabGroupTitleUtils.getDefaultTitle(
                assumeNonNull(mContext), getTabModel().getTabCountForGroup(mTabGroupId));
    }

    @SuppressLint("ClickableViewAccessibility")
    private void buildTitleEditor(View contentView, Context context, boolean isIncognito) {
        mGroupTitleEditText = contentView.findViewById(R.id.tab_group_title);

        // Set incognito style.
        if (isIncognito) {
            mGroupTitleEditText.setBackgroundTintList(
                    context.getColorStateList(R.color.menu_edit_text_bg_tint_list_baseline));
            mGroupTitleEditText.setTextAppearance(
                    R.style.TextAppearance_TextLarge_Primary_Baseline_Light);
        }

        // Listen to title update as user types.
        mGroupTitleEditText.addTextChangedListener(
                new EmptyTextWatcher() {
                    @Override
                    public void afterTextChanged(Editable s) {
                        if (!mIsPresetTitleUsed) {
                            mCurrentModifiedTitle = s.toString();
                            if (ChromeFeatureList.isEnabled(
                                    ChromeFeatureList.TAB_GROUP_CONTEXT_MENU_LIVE_TITLE_UPDATE)) {
                                mHandler.removeCallbacks(mDebouncedLiveUpdateRunnable);
                                mHandler.postDelayed(
                                        mDebouncedLiveUpdateRunnable,
                                        LIVE_TITLE_UPDATE_DEBOUNCE_MS);
                            }
                        }
                        mIsPresetTitleUsed = false;
                    }
                });

        // Listen for enter pressed to update the group title.
        mGroupTitleEditText.setOnEditorActionListener(
                (v, actionId, event) -> {
                    if (actionId == EditorInfo.IME_ACTION_DONE
                            || (event != null
                                    && event.getAction() == KeyEvent.ACTION_DOWN
                                    && event.getKeyCode() == KeyEvent.KEYCODE_ENTER)) {
                        updateTabGroupTitle();
                        mWindowAndroid.getKeyboardDelegate().hideKeyboard(mGroupTitleEditText);
                        dismiss();
                        return true; // Consumed.
                    }
                    return false;
                });

        setExistingOrDefaultTitle(getDisplayableTitle(context, mTabGroupId));

        final EditText titleEditText = mGroupTitleEditText;

        // Re-select all title text on double-click or double-tap.
        GestureDetector gestureDetector =
                new GestureDetector(
                        context,
                        new GestureDetector.SimpleOnGestureListener() {
                            @Override
                            public boolean onDoubleTap(MotionEvent e) {
                                titleEditText.selectAll();
                                return true;
                            }

                            @Override
                            public boolean onDoubleTapEvent(MotionEvent e) {
                                return true;
                            }
                        },
                        ThreadUtils.getUiThreadHandler());
        titleEditText.setOnTouchListener(
                (v, event) -> {
                    // Bypass double-tap handling for non-primary button clicks (e.g. context menu).
                    if (!MotionEventUtils.isTouchOrPrimaryButton(event.getButtonState())) {
                        return false;
                    }
                    return gestureDetector.onTouchEvent(event);
                });

        // Add listener to group title EditText to update group title when keyboard starts hiding.
        mWindowAndroid
                .getKeyboardDelegate()
                .addKeyboardVisibilityListener(mKeyboardVisibilityListener);
    }

    private void buildColorEditor(View contentView, Context context, boolean isIncognito) {
        // Set horizontal padding to custom view to match list items.
        int horizontalPadding =
                context.getResources()
                        .getDimensionPixelSize(R.dimen.color_picker_horizontal_padding);

        // TODO(crbug.com/357104424): Consider create TabGroupColorPickerCoordinator once during the
        // first
        // call, and reuse it for subsequent calls.
        View inflatedRoot = ((ViewStub) contentView.findViewById(R.id.color_picker_stub)).inflate();
        TabGroupColorPickerContainer container =
                inflatedRoot.findViewById(R.id.color_picker_container);
        mTabGroupColorPickerCoordinator =
                new TabGroupColorPickerCoordinator(
                        TabGroupColorPickerUtils.getTabGroupColorIdList(),
                        container,
                        TabGroupColorPickerType.TAB_GROUP,
                        isIncognito,
                        TabGroupColorPickerLayoutType.DYNAMIC,
                        this::updateTabGroupColor);
        mTabGroupColorPickerCoordinator
                .getContainerView()
                .setPadding(horizontalPadding, 0, horizontalPadding, 0);

        // The color picker should select the current color of the tab group when it is displayed.
        @TabGroupColorId int curGroupColor = getTabGroupColor(mTabGroupId);
        mTabGroupColorPickerCoordinator.setSelectedColorItem(curGroupColor);
    }

    private boolean isIncognitoBranded() {
        if (mDataProvider == null) return getTabModel().isIncognitoBranded();
        return mDataProvider.isIncognitoBranded();
    }

    private boolean isOffTheRecord() {
        if (mDataProvider == null) return getTabModel().isOffTheRecord();
        return mDataProvider.isOffTheRecord();
    }

    private List<Tab> getTabsInGroup(TabGroupId tabGroupId) {
        if (mDataProvider == null) return getTabModel().getTabsInGroup(tabGroupId);
        return mDataProvider.getTabsInGroup(tabGroupId);
    }

    private String getTabGroupTitle(TabGroupId tabGroupId) {
        if (mDataProvider == null) return getTabModel().getTabGroupTitle(tabGroupId);
        return mDataProvider.getTabGroupTitle(tabGroupId);
    }

    private @TabGroupColorId int getTabGroupColor(TabGroupId tabGroupId) {
        if (mDataProvider == null) return getTabModel().getTabGroupColorWithFallback(tabGroupId);
        return mDataProvider.getTabGroupColor(tabGroupId);
    }

    private String getDisplayableTitle(Context context, TabGroupId tabGroupId) {
        if (mDataProvider == null) {
            return TabGroupTitleUtils.getDisplayableTitle(context, getTabModel(), tabGroupId);
        }
        String explicitTitle = mDataProvider.getTabGroupTitle(tabGroupId);
        if (!isTitleUnset(explicitTitle)) {
            return explicitTitle;
        }
        int tabCount = 0;
        for (Tab tab : mDataProvider.getTabsInGroup(tabGroupId)) {
            if (!tab.isClosing()) {
                tabCount++;
            }
        }
        return TabGroupTitleUtils.getDefaultTitle(context, tabCount);
    }

    public void destroy() {
        mHandler.removeCallbacks(mDebouncedLiveUpdateRunnable);
        mOnMenuDismissedCallback = null;
        getTabModel().removeTabGroupObserver(mTabGroupObserver);
    }

    @Nullable EditText getGroupTitleEditTextForTesting() {
        return mGroupTitleEditText;
    }

    @Nullable TabGroupColorPickerCoordinator getTabGroupColorPickerCoordinatorForTesting() {
        return mTabGroupColorPickerCoordinator;
    }

    KeyboardVisibilityListener getKeyboardVisibilityListenerForTesting() {
        return mKeyboardVisibilityListener;
    }

    TabGroupObserver getTabGroupObserverForTesting() {
        return mTabGroupObserver;
    }

    void setGroupDataForTesting(TabGroupId tabGroupId) {
        mTabGroupId = tabGroupId;
        mInitialTitle = getTabGroupTitle(tabGroupId);
    }

    void setTabGroupSyncServiceForTesting(TabGroupSyncService tabGroupSyncService) {
        mTabGroupSyncService = tabGroupSyncService;
    }
}
