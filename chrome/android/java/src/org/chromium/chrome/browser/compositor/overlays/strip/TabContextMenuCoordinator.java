// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.share.ShareDelegate.ShareOrigin.TAB_STRIP_CONTEXT_MENU;
import static org.chromium.chrome.browser.tabmodel.TabGroupUtils.createNewGroupForTabs;
import static org.chromium.ui.listmenu.BasicListMenu.buildMenuDivider;

import android.app.Activity;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.view.View;
import android.view.View.OnClickListener;

import androidx.annotation.IdRes;
import androidx.annotation.IntDef;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.KeyboardShortcuts;
import org.chromium.chrome.browser.bookmarks.TabBookmarker;
import org.chromium.chrome.browser.collaboration.CollaborationServiceFactory;
import org.chromium.chrome.browser.compositor.overlays.strip.TabContextMenuCoordinator.AnchorInfo;
import org.chromium.chrome.browser.compositor.overlays.strip.TabStripMenuMetricsUtils.TabMenuAction;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeFeatures;
import org.chromium.chrome.browser.glic.ConversationInfo;
import org.chromium.chrome.browser.glic.GlicContextMenuUtils;
import org.chromium.chrome.browser.glic.GlicKeyedService;
import org.chromium.chrome.browser.glic.GlicKeyedServiceFactory;
import org.chromium.chrome.browser.multiwindow.InstanceInfo;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.share.ShareDelegate;
import org.chromium.chrome.browser.share.ShareUtils;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfAndroidBridge;
import org.chromium.chrome.browser.share.send_tab_to_self.SendTabToSelfCoordinator;
import org.chromium.chrome.browser.share.send_tab_to_self.ShareEntryPoint;
import org.chromium.chrome.browser.signin.SigninAndHistorySyncActivityLauncherImpl;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncServiceFactory;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabClosureParamsUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils.TabGroupCreationCallback;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tasks.tab_management.GroupWindowChecker;
import org.chromium.chrome.browser.tasks.tab_management.GroupWindowInfo;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupListBottomSheetCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupUiUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabShareUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabStripReorderingHelper;
import org.chromium.chrome.browser.tasks.tab_management.data_provider.TabListDataProvider;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.signin.SigninAndHistorySyncActivityLauncher;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils.LayoutSwitchEntryPoint;
import org.chromium.chrome.browser.url_constants.UrlConstantResolver;
import org.chromium.chrome.browser.url_constants.UrlConstantResolverFactory;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncherSupplier;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.components.browser_ui.widget.list_view.ListViewTouchTracker;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_group_sync.TabGroupUiActionHandler;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.ActivityResultTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.widget.AnchoredPopupWindow.HorizontalOrientation;
import org.chromium.ui.widget.RectProvider;
import org.chromium.url.GURL;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;
import java.util.Objects;
import java.util.function.BiConsumer;
import java.util.function.BooleanSupplier;
import java.util.function.Supplier;

/**
 * A coordinator for the context menu on the tab strip by long-pressing on a single tab or a tab
 * part of a multiple tab selection. It is responsible for creating a list of menu items, setting up
 * the menu, and displaying the menu.
 */
@NullMarked
public class TabContextMenuCoordinator extends TabStripReorderingHelper<AnchorInfo> {

    /** Stores the primary anchor tab of the context menu & ids of all multiselected tabs. */
    public static class AnchorInfo {
        private final int mAnchorTabId;
        private final List<Integer> mAllTabIds;

        public AnchorInfo(int anchorTabId, List<Integer> allTabIds) {
            mAnchorTabId = anchorTabId;
            mAllTabIds = allTabIds;
        }

        public int getAnchorTabId() {
            return mAnchorTabId;
        }

        public List<Integer> getAllTabIds() {
            return mAllTabIds;
        }
    }

    /** Layout types for the tab strip. */
    @IntDef({TabStripLayoutType.HORIZONTAL, TabStripLayoutType.VERTICAL})
    @Retention(RetentionPolicy.SOURCE)
    public @interface TabStripLayoutType {
        int HORIZONTAL = 0;
        int VERTICAL = 1;
    }

    @VisibleForTesting
    interface SendTabToSelfCoordinatorCreator {
        SendTabToSelfCoordinator create(
                Context context,
                @Nullable WindowAndroid windowAndroid,
                String url,
                String title,
                BottomSheetController bottomSheetController,
                Profile profile,
                DeviceLockActivityLauncher deviceLockActivityLauncher,
                Supplier<@Nullable Tab> tabProvider,
                Activity activity,
                SigninAndHistorySyncActivityLauncher signinAndHistorySyncActivityLauncher,
                ActivityResultTracker activityResultTracker,
                MonotonicObservableSupplier<ModalDialogManager> modalDialogManagerSupplier,
                SnackbarManager snackbarManager,
                @ShareEntryPoint int entryPoint);
    }

    private static SendTabToSelfCoordinatorCreator sSendTabToSelfCreator =
            SendTabToSelfCoordinator::new;

    static void setSendTabToSelfCreatorForTesting(SendTabToSelfCoordinatorCreator creator) {
        sSendTabToSelfCreator = creator;
    }

    // Maximum number of recent Glic conversations shown in the share submenu.
    private static final int MAX_GLIC_RECENT_CONVERSATIONS = 10;

    private final TabGroupCreationCallback mTabGroupCreationCallback;
    private final WindowAndroid mWindowAndroid;
    private final Activity mActivity;
    private final int mCircleSize;
    private final @TabStripLayoutType int mTabStripLayout;
    private final @Nullable TabGroupUiActionHandler mTabGroupUiActionHandler;
    private final @Nullable BooleanSupplier mCanActivateTabLayoutToggleMenuSupplier;
    private final @Nullable Runnable mOnMenuDismissedCallback;
    private final @Nullable TabListDataProvider mDataProvider;
    private @Nullable ExtensionTabContextMenuBridge mExtensionTabContextMenuBridge;

    private TabContextMenuCoordinator(
            Supplier<TabModel> tabModelSupplier,
            @Nullable TabGroupListBottomSheetCoordinator tabGroupListBottomSheetCoordinator,
            TabGroupCreationCallback tabGroupCreationCallback,
            MultiInstanceManager multiInstanceManager,
            MonotonicObservableSupplier<ShareDelegate> shareDelegateSupplier,
            WindowAndroid windowAndroid,
            Activity activity,
            @Nullable TabGroupSyncService tabGroupSyncService,
            CollaborationService collaborationService,
            @Nullable Supplier<TabBookmarker> tabBookmarkerSupplier,
            BiConsumer<AnchorInfo, Boolean> reorderFunction,
            SnackbarManager snackbarManager,
            @Nullable ActivityResultTracker activityResultTracker,
            @Nullable ModalDialogManager modalDialogManager,
            @TabClosingSource int tabClosingSource,
            @Nullable BooleanSupplier canActivateTabLayoutToggleMenuSupplier,
            @TabStripLayoutType int tabStripLayout,
            @Nullable TabGroupUiActionHandler tabGroupUiActionHandler,
            @Nullable Runnable onMenuDismissedCallback,
            @Nullable TabListDataProvider dataProvider) {
        super(
                R.layout.tab_switcher_action_menu_layout,
                R.layout.tab_switcher_action_menu_layout,
                getMenuItemClickedCallback(
                        tabModelSupplier,
                        tabGroupListBottomSheetCoordinator,
                        tabGroupCreationCallback,
                        multiInstanceManager,
                        shareDelegateSupplier,
                        tabBookmarkerSupplier,
                        windowAndroid,
                        activity,
                        snackbarManager,
                        activityResultTracker,
                        modalDialogManager,
                        tabClosingSource,
                        tabStripLayout,
                        dataProvider),
                tabModelSupplier,
                multiInstanceManager,
                tabGroupSyncService,
                collaborationService,
                activity,
                reorderFunction);
        mTabGroupCreationCallback = tabGroupCreationCallback;
        mWindowAndroid = windowAndroid;
        mActivity = activity;
        mCanActivateTabLayoutToggleMenuSupplier = canActivateTabLayoutToggleMenuSupplier;
        mTabStripLayout = tabStripLayout;
        mTabGroupUiActionHandler = tabGroupUiActionHandler;
        mOnMenuDismissedCallback = onMenuDismissedCallback;
        mDataProvider = dataProvider;

        mCircleSize = getDimensionPixelSize(R.dimen.tab_group_nested_menu_color_icon_size);
    }

    /**
     * Creates the TabContextMenuCoordinator object.
     *
     * @param tabModelSupplier Supplies the {@link TabModel}.
     * @param tabGroupListBottomSheetCoordinator The {@link TabGroupListBottomSheetCoordinator} that
     *     will be used to show a bottom sheet when the user selects the "Add to group" option.
     * @param tabGroupCreationCallback The {@link TabGroupCreationCallback} to run after creating a
     *     new tab group for the interacting tab(s) through the submenu.
     * @param multiInstanceManager The {@link MultiInstanceManager} that will be used to move tabs
     *     from one window to another.
     * @param shareDelegateSupplier Supplies the {@link ShareDelegate} that will be used to share
     *     the tab's URL when the user selects the "Share" option.
     * @param windowAndroid The {@link WindowAndroid} where this context menu will be shown.
     * @param activity The {@link Activity}.
     * @param tabBookmarkerSupplier Supplies the {@link TabBookmarker} to add/edit bookmarks.
     * @param reorderFunction Callback to run when reordering tabs.
     * @param snackbarManager The {@link SnackbarManager} used to show snackbar UI.
     * @param activityResultTracker The {@link ActivityResultTracker} to track activity results.
     * @param modalDialogManager The {@link ModalDialogManager} to show modal dialogs.
     * @param tabClosingSource The {@link TabClosingSource} indicating where the tab is closed from.
     * @param canActivateTabLayoutToggleMenuSupplier Supplies whether tab layout toggle menu can be
     *     activated.
     * @param tabStripLayout The active {@link TabStripLayoutType}.
     * @param tabGroupUiActionHandler Used to open hidden tab groups.
     * @param onMenuDismissedCallback Callback invoked when the context menu is dismissed.
     * @param dataProvider The {@link TabListDataProvider} for reading cross-model tab metadata, or
     *     null to read from the current {@link TabModel}.
     */
    public static TabContextMenuCoordinator createContextMenuCoordinator(
            Supplier<TabModel> tabModelSupplier,
            @Nullable TabGroupListBottomSheetCoordinator tabGroupListBottomSheetCoordinator,
            TabGroupCreationCallback tabGroupCreationCallback,
            MultiInstanceManager multiInstanceManager,
            MonotonicObservableSupplier<ShareDelegate> shareDelegateSupplier,
            WindowAndroid windowAndroid,
            Activity activity,
            @Nullable Supplier<TabBookmarker> tabBookmarkerSupplier,
            BiConsumer<AnchorInfo, Boolean> reorderFunction,
            SnackbarManager snackbarManager,
            @Nullable ActivityResultTracker activityResultTracker,
            @Nullable ModalDialogManager modalDialogManager,
            @TabClosingSource int tabClosingSource,
            @Nullable BooleanSupplier canActivateTabLayoutToggleMenuSupplier,
            @TabStripLayoutType int tabStripLayout,
            @Nullable TabGroupUiActionHandler tabGroupUiActionHandler,
            @Nullable Runnable onMenuDismissedCallback,
            @Nullable TabListDataProvider dataProvider) {
        Profile profile = assumeNonNull(tabModelSupplier.get().getProfile());

        @Nullable TabGroupSyncService tabGroupSyncService =
                profile.isOffTheRecord() ? null : TabGroupSyncServiceFactory.getForProfile(profile);

        CollaborationService collaborationService =
                CollaborationServiceFactory.getForProfile(profile);

        return new TabContextMenuCoordinator(
                tabModelSupplier,
                tabGroupListBottomSheetCoordinator,
                tabGroupCreationCallback,
                multiInstanceManager,
                shareDelegateSupplier,
                windowAndroid,
                activity,
                tabGroupSyncService,
                collaborationService,
                tabBookmarkerSupplier,
                reorderFunction,
                snackbarManager,
                activityResultTracker,
                modalDialogManager,
                tabClosingSource,
                canActivateTabLayoutToggleMenuSupplier,
                tabStripLayout,
                tabGroupUiActionHandler,
                onMenuDismissedCallback,
                dataProvider);
    }

    @VisibleForTesting
    static OnItemClickedCallback<AnchorInfo> getMenuItemClickedCallback(
            Supplier<TabModel> tabModelSupplier,
            @Nullable TabGroupListBottomSheetCoordinator tabGroupListBottomSheetCoordinator,
            TabGroupCreationCallback tabGroupCreationCallback,
            MultiInstanceManager multiInstanceManager,
            MonotonicObservableSupplier<ShareDelegate> shareDelegateSupplier,
            @Nullable Supplier<TabBookmarker> tabBookmarkerSupplier,
            WindowAndroid windowAndroid,
            Activity activity,
            SnackbarManager snackbarManager,
            @Nullable ActivityResultTracker activityResultTracker,
            @Nullable ModalDialogManager modalDialogManager,
            @TabClosingSource int tabClosingSource,
            @TabStripLayoutType int tabStripLayout,
            @Nullable TabListDataProvider dataProvider) {
        return (menuId, anchorInfo, collaborationId, listViewTouchTracker) -> {
            List<Integer> tabIds = anchorInfo.getAllTabIds();
            assert !tabIds.isEmpty() : "Empty tab id list provided";
            TabModel tabModel = tabModelSupplier.get();
            List<Tab> tabs = getLiveTabsById(tabIds, tabModel, dataProvider);
            // Anchored tab(s) may have been moved to another window or closed between menu open
            // and item click. Drop the action if any tabs are no longer in this TabModel.
            if (tabs.size() < tabIds.size()) return;
            boolean isOffTheRecord =
                    dataProvider != null
                            ? dataProvider.isOffTheRecord()
                            : tabModel.isOffTheRecord();
            recordMenuAction(menuId, tabs.size() > 1, isOffTheRecord, tabStripLayout);

            if (menuId == R.id.add_to_tab_group) {
                if (tabGroupListBottomSheetCoordinator != null) {
                    addToTabGroupItemCallback(tabGroupListBottomSheetCoordinator, tabs);
                }
            } else if (menuId == R.id.add_to_new_tab_group) {
                addToNewTabGroupItemCallback(tabModel, tabs, tabGroupCreationCallback);
            } else if (menuId == R.id.remove_from_tab_group) {
                removeFromTabGroupItemCallback(tabModel, tabs);
            } else if (menuId == R.id.move_to_other_window_menu_id) {
                moveToOtherWindowItemCallback(multiInstanceManager, tabs);
            } else if (menuId == R.id.share_tab) {
                shareTabItemCallback(shareDelegateSupplier.get(), tabs);
            } else if (menuId == R.id.duplicate_tab_menu_id) {
                duplicateTabItemCallback(tabModel, tabs);
            } else if (menuId == R.id.copy_links_menu_id) {
                copyLinksItemCallback(activity, tabModel, tabs, isOffTheRecord);
            } else if (menuId == R.id.pin_tab_menu_id) {
                pinTabItemCallback(tabModel, tabs);
            } else if (menuId == R.id.unpin_tab_menu_id) {
                unpinTabItemCallback(tabModel, tabs);
            } else if (menuId == R.id.glic_unshare_menu_id) {
                glicUnshareTabsCallback(tabModel, tabs);
            } else if (menuId == R.id.mute_site_menu_id) {
                muteSiteItemCallback(tabModel, tabs);
            } else if (menuId == R.id.unmute_site_menu_id) {
                unmuteSiteItemCallback(tabModel, tabs);
            } else if (menuId == R.id.close_tab) {
                closeTabItemCallback(tabModel, tabs, listViewTouchTracker, tabClosingSource);
            } else if (menuId == R.id.close_other_tabs_menu_id) {
                closeOtherTabsItemCallback(
                        tabModel, tabIds, listViewTouchTracker, tabClosingSource);
            } else if (menuId == R.id.close_tabs_to_the_right_menu_id) {
                closeTabsToTheRightItemCallback(
                        tabModel, tabIds, listViewTouchTracker, tabClosingSource);
            } else if (menuId == R.id.new_tab_to_the_right_menu_id) {
                newTabToTheRightItemCallback(tabModel, anchorInfo);
            } else if (menuId == R.id.add_tab_to_reading_list_menu_id) {
                if (tabBookmarkerSupplier != null) {
                    addTabToReadingListItemCallback(tabBookmarkerSupplier, tabs);
                }
            } else if (menuId == R.id.send_to_your_device_menu_id) {
                sendTabToYourDeviceItemCallback(
                        tabModel,
                        tabs,
                        windowAndroid,
                        activity,
                        snackbarManager,
                        activityResultTracker,
                        modalDialogManager);
            } else if (menuId == R.id.toggle_tab_layout_menu_id) {
                boolean isEnablingVerticalTabs = tabStripLayout == TabStripLayoutType.HORIZONTAL;
                VerticalTabUtils.recordLayoutToggle(
                        activity, LayoutSwitchEntryPoint.TAB_CONTEXT_MENU, isEnablingVerticalTabs);
                if (activity instanceof MenuOrKeyboardActionController controller) {
                    controller.onMenuOrKeyboardAction(
                            R.id.toggle_tab_layout_menu_id, /* fromMenu= */ false);
                }
            }
        };
    }

    private static void glicUnshareTabsCallback(TabModel tabModel, List<Tab> tabs) {
        // The unshare item is only shown when Glic is ready and the service is
        // available (see appendGlicItems), so both are expected to be non-null.
        Profile profile = assumeNonNull(tabModel.getProfile());
        GlicKeyedService service = assumeNonNull(GlicKeyedServiceFactory.getForProfile(profile));
        service.unshareTabs(tabs);
    }

    private static void addToTabGroupItemCallback(
            TabGroupListBottomSheetCoordinator tabGroupListBottomSheetCoordinator, List<Tab> tabs) {
        tabGroupListBottomSheetCoordinator.showBottomSheet(tabs);
    }

    private static void addToNewTabGroupItemCallback(
            TabModel tabModel, List<Tab> tabs, TabGroupCreationCallback tabGroupCreationCallback) {
        createNewGroupForTabs(
                tabs, tabModel, /* tabMovedCallback= */ null, tabGroupCreationCallback);
    }

    private static void removeFromTabGroupItemCallback(TabModel tabModel, List<Tab> tabs) {
        // Ungrouping in reverse to maintain the order of the tabs.
        Collections.reverse(tabs);
        tabModel.getTabUngrouper().ungroupTabs(tabs, /* trailing= */ true, /* allowDialog= */ true);
    }

    private static void moveToOtherWindowItemCallback(
            MultiInstanceManager multiInstanceManager, List<Tab> tabs) {
        moveAndCleanupSource(
                multiInstanceManager,
                () ->
                        MultiInstanceOrchestratorFactory.getInstance()
                                .moveTabsToOtherWindow(tabs, NewWindowAppSource.MENU));
    }

    private static void shareTabItemCallback(
            @Nullable ShareDelegate shareDelegate, List<Tab> tabs) {
        assert tabs.size() == 1 : "Share is only available for single tab selection.";
        assumeNonNull(shareDelegate);
        shareDelegate.share(tabs.get(0), /* shareDirectly= */ false, TAB_STRIP_CONTEXT_MENU);
    }

    private static void duplicateTabItemCallback(TabModel tabModel, List<Tab> tabs) {
        for (Tab tab : tabs) {
            tabModel.duplicateTab(tab);
        }
        tabModel.clearMultiSelection(/* notifyObservers= */ true);
    }

    private static void copyLinksItemCallback(
            Activity activity, TabModel tabModel, List<Tab> tabs, boolean isOffTheRecord) {
        List<Tab> orderedTabs = new ArrayList<>(tabs);
        orderedTabs.sort(Comparator.comparingInt(tabModel::indexOf));
        TabCopyLinksUtils.copyLinks(activity, orderedTabs, isOffTheRecord);
    }

    private static void pinTabItemCallback(TabModel tabModel, List<Tab> tabs) {
        for (Tab tab : tabs) {
            tabModel.pinTab(tab.getId(), /* showUngroupDialog= */ tabs.size() == 1);
        }
    }

    private static void unpinTabItemCallback(TabModel tabModel, List<Tab> tabs) {
        // Unpinning in reverse to maintain the order of the tabs.
        for (int i = tabs.size() - 1; i >= 0; i--) {
            tabModel.unpinTab(tabs.get(i).getId());
        }
    }

    private static void muteSiteItemCallback(TabModel tabModel, List<Tab> tabs) {
        tabModel.setMuteSetting(tabs, /* mute= */ true);
    }

    private static void unmuteSiteItemCallback(TabModel tabModel, List<Tab> tabs) {
        tabModel.setMuteSetting(tabs, /* mute= */ false);
    }

    private static void closeTabItemCallback(
            TabModel tabModel,
            List<Tab> tabs,
            @Nullable ListViewTouchTracker listViewTouchTracker,
            @TabClosingSource int tabClosingSource) {
        boolean allowUndo = TabClosureParamsUtils.shouldAllowUndo(listViewTouchTracker);
        tabModel.getTabRemover()
                .closeTabs(
                        TabClosureParams.closeTabs(tabs)
                                .allowUndo(allowUndo)
                                .tabClosingSource(tabClosingSource)
                                .build(),
                        /* allowDialog= */ true);
    }

    private static void closeOtherTabsItemCallback(
            TabModel tabModel,
            List<Integer> tabIds,
            @Nullable ListViewTouchTracker listViewTouchTracker,
            @TabClosingSource int tabClosingSource) {
        List<Tab> otherTabs = new ArrayList<>();
        for (Tab tab : tabModel) {
            if (!tabIds.contains(tab.getId()) && !tab.getIsPinned()) {
                otherTabs.add(tab);
            }
        }
        boolean allowUndo = TabClosureParamsUtils.shouldAllowUndo(listViewTouchTracker);
        tabModel.getTabRemover()
                .closeTabs(
                        TabClosureParams.closeTabs(otherTabs)
                                .allowUndo(allowUndo)
                                .hideTabGroups(true)
                                .tabClosingSource(tabClosingSource)
                                .build(),
                        /* allowDialog= */ true);
    }

    private static void closeTabsToTheRightItemCallback(
            TabModel tabModel,
            List<Integer> tabIds,
            @Nullable ListViewTouchTracker listViewTouchTracker,
            @TabClosingSource int tabClosingSource) {
        List<Tab> otherTabs = new ArrayList<>();
        boolean foundPivot = false;
        for (Tab tab : tabModel) {
            if (tabIds.contains(tab.getId())) {
                foundPivot = true;
                // New pivot is to the right of the old pivot. Clear previously accumulated
                // tabs.
                otherTabs.clear();
            } else if (foundPivot) {
                otherTabs.add(tab);
            }
        }
        boolean allowUndo = TabClosureParamsUtils.shouldAllowUndo(listViewTouchTracker);
        tabModel.getTabRemover()
                .closeTabs(
                        TabClosureParams.closeTabs(otherTabs)
                                .allowUndo(allowUndo)
                                .hideTabGroups(true)
                                .tabClosingSource(tabClosingSource)
                                .build(),
                        /* allowDialog= */ true);
    }

    private static void newTabToTheRightItemCallback(TabModel tabModel, AnchorInfo anchorInfo) {
        List<Tab> anchorTabs =
                TabModelUtils.getTabsById(
                        Collections.singletonList(anchorInfo.getAnchorTabId()),
                        tabModel,
                        /* allowClosing= */ false);
        if (anchorTabs.isEmpty()) return;
        Tab anchorTab = anchorTabs.get(0);
        if (anchorTab != null) {
            int position = tabModel.indexOf(anchorTab) + 1;
            UrlConstantResolver urlConstantResolver =
                    UrlConstantResolverFactory.getForProfile(assumeNonNull(tabModel.getProfile()));
            @TabLaunchType
            int launchType =
                    anchorTab.getTabGroupId() != null
                            ? TabLaunchType.FROM_TAB_GROUP_UI
                            : TabLaunchType.FROM_CHROME_UI;
            tabModel.getTabCreator()
                    .createNewTab(
                            new LoadUrlParams(urlConstantResolver.getNtpUrl()),
                            launchType,
                            anchorTab,
                            position);
        }
    }

    private static void addTabToReadingListItemCallback(
            Supplier<TabBookmarker> tabBookmarkerSupplier, List<Tab> tabs) {
        TabBookmarker tabBookmarker = tabBookmarkerSupplier.get();
        if (tabBookmarker != null) {
            tabBookmarker.addToReadingList(tabs);
        }
    }

    private static void sendTabToYourDeviceItemCallback(
            TabModel tabModel,
            List<Tab> tabs,
            WindowAndroid windowAndroid,
            Activity activity,
            SnackbarManager snackbarManager,
            @Nullable ActivityResultTracker activityResultTracker,
            @Nullable ModalDialogManager modalDialogManager) {
        assert tabs.size() == 1
                : "Send tab to your device is only available for single tab selection.";
        Tab tab = tabs.get(0);

        GURL url = tab.getUrl();
        if (url == null || url.isEmpty()) return;

        Profile profile = tabModel.getProfile();
        if (profile == null) return;

        String title = tab.getTitle();

        BottomSheetController bottomSheetController =
                BottomSheetControllerProvider.from(windowAndroid);
        if (bottomSheetController == null) return;

        DeviceLockActivityLauncher deviceLockActivityLauncher =
                DeviceLockActivityLauncherSupplier.get(windowAndroid);
        if (activityResultTracker == null
                || deviceLockActivityLauncher == null
                || modalDialogManager == null) {
            return;
        }

        SendTabToSelfCoordinator sttsCoordinator =
                sSendTabToSelfCreator.create(
                        activity,
                        windowAndroid,
                        url.getSpec(),
                        title,
                        bottomSheetController,
                        profile,
                        deviceLockActivityLauncher,
                        () -> tab,
                        activity,
                        SigninAndHistorySyncActivityLauncherImpl.get(),
                        activityResultTracker,
                        ObservableSuppliers.createMonotonic(modalDialogManager),
                        snackbarManager,
                        ShareEntryPoint.TAB_MENU);
        sttsCoordinator.show();
    }

    /**
     * Show the context menu for the given tabs.
     *
     * @param anchorViewRectProvider The context menu's anchor view rect provider. These are screen
     *     coordinates.
     * @param anchorInfo The {@link AnchorInfo} for the context menu to be shown.
     */
    public void showMenu(RectProvider anchorViewRectProvider, AnchorInfo anchorInfo) {
        showMenu(
                anchorViewRectProvider, anchorInfo, /* shouldHighlightShowTabsVertically= */ false);
    }

    /**
     * Show the context menu for the given tabs.
     *
     * @param anchorViewRectProvider The context menu's anchor view rect provider. These are screen
     *     coordinates.
     * @param anchorInfo The {@link AnchorInfo} for the context menu to be shown.
     * @param shouldHighlightShowTabsVertically Whether the "Show tabs vertically" menu item should
     *     be highlighted.
     */
    public void showMenu(
            RectProvider anchorViewRectProvider,
            AnchorInfo anchorInfo,
            boolean shouldHighlightShowTabsVertically) {
        createAndShowMenu(
                anchorViewRectProvider,
                anchorInfo,
                /* horizontalOverlapAnchor= */ true,
                /* verticalOverlapAnchor= */ false,
                /* animStyle= */ Resources.ID_NULL,
                HorizontalOrientation.LAYOUT_DIRECTION,
                assumeNonNull(mWindowAndroid.getActivity().get()),
                isIncognitoBranded());
        if (shouldHighlightShowTabsVertically) {
            highlightMenuItem(R.id.toggle_tab_layout_menu_id);
        }
        TabStripMenuMetricsUtils.recordTabMenuUserAction(
                TabMenuAction.SHOWN, anchorInfo.getAllTabIds().size() > 1, mTabStripLayout);
    }

    @Override
    protected void buildMenuActionItems(ModelList itemList, AnchorInfo anchorInfo) {
        List<Integer> ids = anchorInfo.getAllTabIds();
        assert !ids.isEmpty() : "Empty tab id list provided";
        List<Tab> tabs = getTabsById(ids);
        assert !tabs.isEmpty() : "Empty tab list provided";
        boolean isIncognito = isIncognitoBranded();
        boolean isOffTheRecord = isOffTheRecord();
        if (tabs.size() == 1) {
            buildMenuActionItemsForSingleTab(
                    itemList, anchorInfo, tabs, isIncognito, isOffTheRecord);
        } else {
            buildMenuActionItemsForMultipleTabs(
                    itemList, anchorInfo, tabs, isIncognito, isOffTheRecord);
        }
    }

    @Override
    protected boolean canItemMoveTowardStart(AnchorInfo anchorInfo) {
        TabModel tabModel = getTabModel();
        @Nullable Tab tab = tabModel.getTabById(anchorInfo.getAllTabIds().get(0));
        if (tab == null) return false;
        int idx = tabModel.indexOf(tab);
        return tab.getIsPinned() ? idx > 0 : idx > tabModel.findFirstNonPinnedTabIndex();
    }

    @Override
    protected boolean canItemMoveTowardEnd(AnchorInfo anchorInfo) {
        List<Integer> tabs = anchorInfo.getAllTabIds();
        TabModel tabModel = getTabModel();
        @Nullable Tab tab = tabModel.getTabById(tabs.get(tabs.size() - 1));
        if (tab == null) return false;
        int idx = tabModel.indexOf(tab);
        return tab.getIsPinned()
                ? idx < tabModel.findFirstNonPinnedTabIndex() - 1
                : idx < tabModel.getCount() - 1;
    }

    private boolean shouldShowCloseOtherTabsItem(AnchorInfo anchorInfo) {
        List<Integer> tabIds = anchorInfo.getAllTabIds();
        TabModel tabModel = getTabModel();
        for (Tab tab : tabModel) {
            if (tab.getIsPinned()) continue;
            if (tabIds.contains(tab.getId())) continue;
            return true;
        }
        return false;
    }

    private boolean canCloseTabsToTheRight(AnchorInfo anchorInfo) {
        List<Integer> tabIds = anchorInfo.getAllTabIds();
        TabModel tabModel = getTabModel();
        Tab lastTab = tabModel.getTabAt(tabModel.getCount() - 1);
        return lastTab != null && !tabIds.contains(lastTab.getId());
    }

    private void buildMenuActionItemsForSingleTab(
            ModelList itemList,
            AnchorInfo anchorInfo,
            List<Tab> tabs,
            boolean isIncognito,
            boolean isOffTheRecord) {
        itemList.add(createNewTabDirectionalItem(isIncognito));
        itemList.add(createMoveToTabGroupItem(anchorInfo, tabs, isIncognito));
        if (TabGroupUtils.isAnyTabInGroup(tabs)) {
            itemList.add(createRemoveFromTabGroupItem(tabs, isIncognito));
        }
        if (shouldShowMoveToWindowItem(tabs, anchorInfo)) {
            itemList.add(createMoveToWindowItem(anchorInfo, isIncognito));
        }
        List<ListItem> reorderItems = createReorderItems(anchorInfo, isIncognito);
        // Need to check list is non-empty before calling addAll; otherwise we get assertion error.
        if (!reorderItems.isEmpty()) itemList.addAll(reorderItems);
        itemList.add(buildMenuDivider(isIncognito));
        if (ChromeFeatures.AndroidContextMenuDisabledMenuItems.isEnabled()
                && ShareUtils.shouldEnableShare(tabs.get(0))) {
            // Share is only available for single tab selection.
            itemList.add(createShareItem(isIncognito));
        }
        if (ChromeFeatureList.sTabCopyLinks.isEnabled()) {
            itemList.add(TabCopyLinksUtils.createCopyLinksItem(mActivity, tabs, isIncognito));
        }
        itemList.add(createDuplicateTabsItem(isIncognito, /* showShortcutText= */ true));
        itemList.add(createPinUnpinTabItem(tabs, isIncognito));
        itemList.add(createMuteUnmuteSiteItem(tabs, isIncognito));
        itemList.add(buildMenuDivider(isIncognito));
        if (ChromeFeatures.AndroidContextMenuDisabledMenuItems.isEnabled() && !isOffTheRecord) {
            itemList.add(createAddTabToReadingListItem(anchorInfo));
        }
        if (!isOffTheRecord && shouldShowSendTabToSelfMenuItem(tabs.get(0))) {
            itemList.add(createSendTabToSelfMenuItem());
            itemList.add(buildMenuDivider(isIncognito));
        }
        appendGlicItems(itemList, tabs, isOffTheRecord);
        addVerticalTabsItems(itemList, isIncognito);
        addExtensionItems(itemList, anchorInfo, isIncognito);
        itemList.add(createCloseItem(isIncognito));
        if (shouldShowCloseOtherTabsItem(anchorInfo)) {
            itemList.add(createCloseOtherTabsItem(isIncognito));
        }
        if (canCloseTabsToTheRight(anchorInfo)) {
            itemList.add(createCloseTabsDirectionalItem(isIncognito));
        }
    }

    private void buildMenuActionItemsForMultipleTabs(
            ModelList itemList,
            AnchorInfo anchorInfo,
            List<Tab> tabs,
            boolean isIncognito,
            boolean isOffTheRecord) {
        itemList.add(createNewTabDirectionalItem(isIncognito));
        itemList.add(createMoveToTabGroupItem(anchorInfo, tabs, isIncognito));
        if (TabGroupUtils.isAnyTabInGroup(tabs)) {
            itemList.add(createRemoveFromTabGroupItem(tabs, isIncognito));
        }
        if (shouldShowMoveToWindowItem(tabs, anchorInfo)) {
            itemList.add(createMoveToWindowItem(anchorInfo, isIncognito));
        }
        List<ListItem> reorderItems = createReorderItems(anchorInfo, isIncognito);
        if (!reorderItems.isEmpty()) itemList.addAll(reorderItems);
        itemList.add(buildMenuDivider(isIncognito));
        if (ChromeFeatureList.sTabCopyLinks.isEnabled()) {
            itemList.add(TabCopyLinksUtils.createCopyLinksItem(mActivity, tabs, isIncognito));
        }
        // Alt+Shift+D only duplicates the active tab, so omit the hint for multi-select.
        itemList.add(createDuplicateTabsItem(isIncognito, /* showShortcutText= */ false));
        itemList.add(createPinUnpinTabItem(tabs, isIncognito));
        itemList.add(createMuteUnmuteSiteItem(tabs, isIncognito));
        itemList.add(buildMenuDivider(isIncognito));
        if (ChromeFeatures.AndroidContextMenuDisabledMenuItems.isEnabled() && !isOffTheRecord) {
            itemList.add(createAddTabToReadingListItem(anchorInfo));
        }
        appendGlicItems(itemList, tabs, isOffTheRecord);
        addVerticalTabsItems(itemList, isIncognito);
        addExtensionItems(itemList, anchorInfo, isIncognito);
        itemList.add(createCloseItem(isIncognito));
        if (shouldShowCloseOtherTabsItem(anchorInfo)) {
            itemList.add(createCloseOtherTabsItem(isIncognito));
        }
        if (canCloseTabsToTheRight(anchorInfo)) {
            itemList.add(createCloseTabsDirectionalItem(isIncognito));
        }
    }

    private boolean shouldShowMoveToWindowItem(List<Tab> tabs, AnchorInfo anchorInfo) {
        if (TabGroupUtils.isAnyTabInGroup(tabs)) return false;
        if (MultiWindowUtils.getInstanceCount(
                                getActiveInstanceTypeForProfileType(tabs.get(0).isOffTheRecord()))
                        == 1
                && (getTabModel().getTabCountSupplier().get()
                        == anchorInfo.getAllTabIds().size())) {
            return false;
        }
        return MultiWindowUtils.isMultiInstanceApi31Enabled() && mMultiInstanceManager != null;
    }

    private ListItem buildListItem(
            @StringRes int titleRes, @IdRes int menuId, boolean isIncognito) {
        return new ListItemBuilder()
                .withTitleRes(titleRes)
                .withMenuId(menuId)
                .withIsIncognito(isIncognito)
                .withShortcutText(KeyboardShortcuts.getShortcutText(mActivity, menuId))
                .build();
    }

    private ListItem createNewTabDirectionalItem(boolean isIncognito) {
        boolean isVerticalTabs = mTabStripLayout == TabStripLayoutType.VERTICAL;
        int stringId =
                isVerticalTabs
                        ? R.string.new_tab_below_menu_item
                        : R.string.new_tab_to_the_right_menu_item;
        String title = mActivity.getResources().getString(stringId);

        return new ListItemBuilder()
                .withTitle(title)
                .withMenuId(R.id.new_tab_to_the_right_menu_id)
                .withIsIncognito(isIncognito)
                .build();
    }

    /**
     * Appends the "Share tab with Gemini" submenu (and an "Unshare with Gemini" item when any of
     * the selected tabs are shared) when the feature is enabled and Glic is ready for the profile.
     * No-op otherwise, leaving the menu unchanged.
     *
     * @param itemList The menu model the Glic items are appended to.
     * @param tabs The tab(s) the context menu is acting on.
     * @param isOffTheRecord Whether the menu is being built for an off-the-record tab model.
     */
    private void appendGlicItems(ModelList itemList, List<Tab> tabs, boolean isOffTheRecord) {
        if (isOffTheRecord) return;
        Profile profile = getTabModel().getProfile();
        if (profile == null || !GlicContextMenuUtils.shouldShowGeminiOnTabStrip(profile)) {
            return;
        }
        GlicKeyedService glicService = GlicKeyedServiceFactory.getForProfile(profile);
        if (glicService == null) return;

        boolean isMultipleTabs = tabs.size() > 1;
        // Only add a leading separator when the previous item isn't already a
        // divider, and never add a trailing one; the following group owns its
        // own separator, so this stays correct even if Glic ends the menu.
        if (!itemList.isEmpty() && itemList.get(itemList.size() - 1).type != ListItemType.DIVIDER) {
            itemList.add(buildMenuDivider(/* isIncognito= */ false));
        }

        List<ListItem> submenuItems = new ArrayList<>();
        // "Start new chat with Gemini" shares the tab(s) into a fresh conversation.
        submenuItems.add(
                buildGlicShareItem(
                        new ListItemBuilder()
                                .withTitleRes(R.string.tab_cxmenu_glic_create_new_chat),
                        R.id.glic_share_new_chat_sub_menu_id,
                        isMultipleTabs,
                        () ->
                                glicService.shareTabs(
                                        new ArrayList<>(tabs),
                                        /* instanceId= */ null,
                                        /* newConversation= */ true,
                                        GlicKeyedService.GlicInvocationSource.TAB_CONTEXT_MENU)));

        List<ConversationInfo> recentInstances =
                glicService.getRecentlyActiveInstances(MAX_GLIC_RECENT_CONVERSATIONS);
        if (!recentInstances.isEmpty()) {
            submenuItems.add(buildMenuDivider(/* isIncognito= */ false));
            for (ConversationInfo info : recentInstances) {
                submenuItems.add(
                        buildGlicShareItem(
                                new ListItemBuilder().withTitle(info.title),
                                R.id.glic_share_recent_sub_menu_id,
                                isMultipleTabs,
                                () ->
                                        glicService.shareTabs(
                                                new ArrayList<>(tabs),
                                                info.instanceId,
                                                /* newConversation= */ false,
                                                GlicKeyedService.GlicInvocationSource
                                                        .TAB_CONTEXT_MENU)));
            }
        }

        String shareTitle =
                mActivity
                        .getResources()
                        .getQuantityString(
                                R.plurals.tab_cxmenu_glic_start_share, tabs.size(), tabs.size());
        itemList.add(
                new ListItemBuilder()
                        .withTitle(shareTitle)
                        .withIsIncognito(false)
                        .withSubmenuItems(submenuItems)
                        .build());

        if (glicService.isTabPinnedToAnyInstance(tabs)) {
            itemList.add(
                    new ListItemBuilder()
                            .withTitleRes(R.string.tab_cxmenu_glic_unshare)
                            .withMenuId(R.id.glic_unshare_menu_id)
                            .withIsIncognito(false)
                            .build());
        }
    }

    /**
     * Builds a "Share tab with Gemini" submenu entry that records a metric and runs {@code action}
     * when clicked. The Glic submenu is never shown in incognito, so items are always regular.
     */
    private ListItem buildGlicShareItem(
            ListItemBuilder builder, int menuId, boolean isMultipleTabs, Runnable action) {
        return builder.withIsIncognito(false)
                .withClickListener(
                        (v) -> {
                            recordMenuAction(
                                    menuId,
                                    isMultipleTabs,
                                    /* isOffTheRecord= */ false,
                                    mTabStripLayout);
                            action.run();
                        })
                .build();
    }

    private ListItem createMoveToTabGroupItem(
            AnchorInfo anchorInfo, List<Tab> tabs, boolean isIncognito) {
        // Available tab groups.
        @Nullable TabGroupId groupToNotBeIncluded = TabGroupUtils.findSingleTabGroupIfPresent(tabs);
        TabModel tabModel = getTabModel();
        GroupWindowChecker windowChecker =
                new GroupWindowChecker(mActivity, mTabGroupSyncService, tabModel);
        boolean hasOtherGroups = windowChecker.hasOtherGroups(groupToNotBeIncluded);
        String title =
                TabGroupUiUtils.getAddToGroupMenuItemTitle(
                        mActivity, groupToNotBeIncluded, hasOtherGroups, tabs.size());
        if (!hasOtherGroups) {
            return new ListItemBuilder()
                    .withTitle(title)
                    .withMenuId(R.id.add_to_new_tab_group)
                    .withIsIncognito(isIncognito)
                    .build();
        }

        Supplier<List<ListItem>> submenuProvider =
                () -> buildMoveToTabGroupSubmenu(anchorInfo, isIncognito);
        return new ListItemBuilder()
                .withTitle(title)
                .withIsIncognito(isIncognito)
                .withSubmenuProvider(submenuProvider)
                .build();
    }

    private List<ListItem> buildMoveToTabGroupSubmenu(AnchorInfo anchorInfo, boolean isIncognito) {
        List<ListItem> submenuItems = new ArrayList<>();
        List<Integer> tabIds = anchorInfo.getAllTabIds();
        List<Tab> liveTabs = getTabsById(tabIds);
        @Nullable TabGroupId groupToNotBeIncluded =
                TabGroupUtils.findSingleTabGroupIfPresent(liveTabs);

        // "Add to new group" item
        OnClickListener newGroupClickListener = (v) -> onAddToNewGroupClicked(tabIds);
        ListItem newGroupItem =
                new ListItemBuilder()
                        .withTitleRes(R.string.create_new_group_row_title)
                        .withIsIncognito(isIncognito)
                        .withClickListener(newGroupClickListener)
                        .build();
        submenuItems.add(newGroupItem);

        List<ListItem> existingGroupItems = getTabGroups(tabIds, groupToNotBeIncluded, isIncognito);
        submenuItems.addAll(existingGroupItems);
        return submenuItems;
    }

    private ListItem createRemoveFromTabGroupItem(List<Tab> tabs, boolean isIncognito) {
        String title =
                mActivity
                        .getResources()
                        .getQuantityString(R.plurals.remove_tabs_from_group_menu_item, tabs.size());
        return new ListItemBuilder()
                .withTitle(title)
                .withMenuId(R.id.remove_from_tab_group)
                .withIsIncognito(isIncognito)
                .build();
    }

    private ListItem createMoveToWindowItem(AnchorInfo anchorInfo, boolean isIncognito) {
        assumeNonNull(mMultiInstanceManager);
        int totalTabCount = getTabModel().getTabCountSupplier().get();
        int moveTabCount = anchorInfo.getAllTabIds().size();
        boolean allowMoveToNewWindow = totalTabCount > moveTabCount;
        return createMoveToWindowItem(
                anchorInfo,
                isIncognito,
                moveTabCount > 1
                        ? R.plurals.move_tabs_to_another_window
                        : R.plurals.move_tab_to_another_window,
                R.id.move_to_other_window_menu_id,
                allowMoveToNewWindow);
    }

    private ListItem createShareItem(boolean isIncognito) {
        return buildListItem(R.string.share, R.id.share_tab, isIncognito);
    }

    private ListItem createDuplicateTabsItem(boolean isIncognito, boolean showShortcutText) {
        String title = mActivity.getResources().getString(R.string.duplicate_tab_menu_item);

        return new ListItemBuilder()
                .withTitle(title)
                .withMenuId(R.id.duplicate_tab_menu_id)
                .withIsIncognito(isIncognito)
                .withShortcutText(
                        showShortcutText
                                ? KeyboardShortcuts.getShortcutText(
                                        mActivity, R.id.duplicate_tab_menu_id)
                                : null)
                .build();
    }

    private ListItem createCloseTabsDirectionalItem(boolean isIncognito) {
        boolean isVerticalTabs = mTabStripLayout == TabStripLayoutType.VERTICAL;
        int stringId =
                isVerticalTabs
                        ? R.string.close_tabs_below_menu_item
                        : R.string.close_tabs_to_the_right_menu_item;
        String title = mActivity.getResources().getString(stringId);
        return new ListItemBuilder()
                .withTitle(title)
                .withMenuId(R.id.close_tabs_to_the_right_menu_id)
                .withIsIncognito(isIncognito)
                .build();
    }

    private ListItem createCloseOtherTabsItem(boolean isIncognito) {
        String title = mActivity.getResources().getString(R.string.close_other_tabs_menu_item);
        return new ListItemBuilder()
                .withTitle(title)
                .withMenuId(R.id.close_other_tabs_menu_id)
                .withIsIncognito(isIncognito)
                .build();
    }

    private ListItem createPinUnpinTabItem(List<Tab> tabs, boolean isIncognito) {
        boolean showUnpin = true;
        for (Tab tab : tabs) {
            if (!tab.getIsPinned()) {
                showUnpin = false;
                break;
            }
        }
        String title =
                showUnpin
                        ? mActivity
                                .getResources()
                                .getQuantityString(R.plurals.unpin_tabs_menu_item, tabs.size())
                        : mActivity
                                .getResources()
                                .getQuantityString(R.plurals.pin_tabs_menu_item, tabs.size());
        return new ListItemBuilder()
                .withTitle(title)
                .withMenuId(showUnpin ? R.id.unpin_tab_menu_id : R.id.pin_tab_menu_id)
                .withIsIncognito(isIncognito)
                .build();
    }

    private ListItem createMuteUnmuteSiteItem(List<Tab> tabs, boolean isIncognito) {
        boolean showUnmute = areAllTabsMuted(tabs);
        String title =
                showUnmute
                        ? mActivity
                                .getResources()
                                .getQuantityString(R.plurals.unmute_sites_menu_item, tabs.size())
                        : mActivity
                                .getResources()
                                .getQuantityString(R.plurals.mute_sites_menu_item, tabs.size());
        return new ListItemBuilder()
                .withTitle(title)
                .withMenuId(showUnmute ? R.id.unmute_site_menu_id : R.id.mute_site_menu_id)
                .withIsIncognito(isIncognito)
                .build();
    }

    @VisibleForTesting
    boolean areAllTabsMuted(List<Tab> tabs) {
        TabModel tabModel = getTabModel();
        for (Tab tab : tabs) {
            GURL url = tab.getUrl();
            if (url.isEmpty()) continue;

            boolean isChromeScheme = UrlUtilities.isChromeScheme(url);

            if (isChromeScheme && tab.getWebContents() == null) continue;

            if (!tabModel.isMuted(tab)) {
                return false;
            }
        }
        return true;
    }

    private ListItem createAddTabToReadingListItem(AnchorInfo anchorInfo) {
        String title =
                mActivity
                        .getResources()
                        .getQuantityString(
                                R.plurals.add_tab_to_reading_list_menu_item,
                                anchorInfo.getAllTabIds().size());

        return new ListItemBuilder()
                .withTitle(title)
                .withMenuId(R.id.add_tab_to_reading_list_menu_id)
                .build();
    }

    private boolean shouldShowSendTabToSelfMenuItem(Tab tab) {
        GURL url = tab.getUrl();
        if (url == null || url.isEmpty()) return false;

        Profile profile = getTabModel().getProfile();
        if (profile == null) return false;

        Integer displayReason =
                SendTabToSelfAndroidBridge.getEntryPointDisplayReason(profile, url.getSpec());
        return displayReason != null;
    }

    private ListItem createSendTabToSelfMenuItem() {
        String title =
                mActivity.getResources().getString(R.string.send_tab_to_self_context_menu_title);

        return new ListItemBuilder()
                .withTitle(title)
                .withMenuId(R.id.send_to_your_device_menu_id)
                .build();
    }

    private void addVerticalTabsItems(ModelList itemList, boolean isIncognito) {
        if (!VerticalTabUtils.isVerticalTabsEligible(mActivity)) return;
        if (itemList.isEmpty() || itemList.get(itemList.size() - 1).type != ListItemType.DIVIDER) {
            itemList.add(buildMenuDivider(isIncognito));
        }

        boolean isEnablingVerticalTabs = mTabStripLayout == TabStripLayoutType.HORIZONTAL;
        int layoutTitleRes =
                isEnablingVerticalTabs
                        ? R.string.show_tabs_vertically
                        : R.string.show_tabs_horizontally;

        boolean enabled =
                mCanActivateTabLayoutToggleMenuSupplier == null
                        || mCanActivateTabLayoutToggleMenuSupplier.getAsBoolean();

        boolean showNewBadge =
                isEnablingVerticalTabs
                        && VerticalTabUtils.shouldShowNewBadgeForVerticalTabs(
                                mActivity, getTabModel().getProfile());

        CharSequence title;
        if (showNewBadge) {
            title = VerticalTabUtils.getTitleWithNewBadge(mActivity, layoutTitleRes);
        } else {
            title = mActivity.getString(layoutTitleRes);
        }

        itemList.add(
                new ListItemBuilder()
                        .withTitle(title)
                        .withMenuId(R.id.toggle_tab_layout_menu_id)
                        .withIsIncognito(isIncognito)
                        .withEnabled(enabled)
                        .build());
        itemList.add(buildMenuDivider(isIncognito));
    }

    private ListItem createCloseItem(boolean isIncognito) {
        return buildListItem(R.string.close, R.id.close_tab, isIncognito);
    }

    private static void recordMenuAction(
            int menuId,
            boolean isMultipleTabs,
            boolean isOffTheRecord,
            @TabStripLayoutType int tabStripLayout) {
        if (menuId == R.id.add_to_tab_group) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.ADD_TO_TAB_GROUP, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.add_to_new_tab_group) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.ADD_TO_NEW_TAB_GROUP, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.remove_from_tab_group) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.REMOVE_TAB_FROM_TAB_GROUP, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.move_to_other_window_menu_id) {
            if (MultiWindowUtils.getInstanceCount(
                            getActiveInstanceTypeForProfileType(isOffTheRecord))
                    == 1) {
                TabStripMenuMetricsUtils.recordTabMenuUserAction(
                        TabMenuAction.MOVE_TAB_TO_NEW_WINDOW, isMultipleTabs, tabStripLayout);
            } else {
                TabStripMenuMetricsUtils.recordTabMenuUserAction(
                        TabMenuAction.MOVE_TABS_TO_OTHER_WINDOW, isMultipleTabs, tabStripLayout);
            }
        } else if (menuId == R.id.share_tab) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.SHARE_TAB, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.pin_tab_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.PIN_TAB, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.unpin_tab_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.UNPIN_TAB, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.glic_share_new_chat_sub_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.SHARE_TAB_WITH_GLIC_NEW_CHAT, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.glic_share_recent_sub_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.SHARE_TAB_WITH_GLIC_RECENT, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.glic_unshare_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.UNSHARE_TAB_WITH_GLIC, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.close_tab) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.CLOSE_TAB, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.add_to_new_group_sub_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.NEW_GROUP, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.add_to_group_sub_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.MOVE_TAB_TO_GROUP, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.add_to_group_incognito_sub_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.MOVE_TAB_TO_INCOGNITO_GROUP, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.move_to_new_window_sub_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.MOVE_TAB_TO_NEW_WINDOW, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.move_to_other_window_sub_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.MOVE_TAB_TO_OTHER_WINDOW, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.mute_site_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.MUTE_SITE, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.unmute_site_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.UNMUTE_SITE, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.duplicate_tab_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.DUPLICATE_TAB, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.copy_links_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.COPY_LINKS, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.close_other_tabs_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.CLOSE_OTHER_TABS, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.close_tabs_to_the_right_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    tabStripLayout == TabStripLayoutType.VERTICAL
                            ? TabMenuAction.CLOSE_TABS_BELOW
                            : TabMenuAction.CLOSE_TABS_TO_THE_RIGHT,
                    isMultipleTabs,
                    tabStripLayout);
        } else if (menuId == R.id.new_tab_to_the_right_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    tabStripLayout == TabStripLayoutType.VERTICAL
                            ? TabMenuAction.NEW_TAB_BELOW
                            : TabMenuAction.NEW_TAB_TO_THE_RIGHT,
                    /* isMultipleTabs= */ false,
                    tabStripLayout);
        } else if (menuId == R.id.add_tab_to_reading_list_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.ADD_TAB_TO_READING_LIST, isMultipleTabs, tabStripLayout);
        } else if (menuId == R.id.send_to_your_device_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.SEND_TO_YOUR_DEVICES,
                    /* isMultipleTabs= */ false,
                    tabStripLayout);
        } else if (menuId == R.id.toggle_tab_layout_menu_id) {
            TabStripMenuMetricsUtils.recordTabMenuUserAction(
                    TabMenuAction.TOGGLE_TAB_LAYOUT, /* isMultipleTabs= */ false, tabStripLayout);
        } else {
            assert false : "Unknown menu id: " + menuId;
        }
    }

    private List<ListItem> getTabGroups(
            List<Integer> tabIds, @Nullable TabGroupId groupToNotBeIncluded, boolean isIncognito) {
        TabModel tabModel = getTabModel();
        Profile profile = tabModel.getProfile();
        if (profile == null) {
            return Collections.emptyList();
        }
        GroupWindowChecker windowChecker =
                new GroupWindowChecker(mActivity, mTabGroupSyncService, tabModel);
        List<GroupWindowInfo> sortedTabGroups = windowChecker.getDefaultSortedGroupList();

        List<ListItem> result = new ArrayList<>();

        for (GroupWindowInfo tabGroup : sortedTabGroups) {
            boolean isExcludedGroup =
                    groupToNotBeIncluded != null
                            && Objects.equals(groupToNotBeIncluded, tabGroup.localId);
            if (isExcludedGroup) {
                continue;
            }
            boolean isValidDestination =
                    TabGroupUiUtils.isValidDestination(
                            profile, tabGroup, mTabGroupSyncService, mTabGroupUiActionHandler);
            if (!isValidDestination) {
                continue;
            }
            @IdRes
            int menuId =
                    isIncognito
                            ? R.id.add_to_group_incognito_sub_menu_id
                            : R.id.add_to_group_sub_menu_id;
            OnClickListener clickListener =
                    (v) -> onMoveTabsToGroupClicked(tabIds, tabGroup, menuId);
            Drawable startIconDrawable =
                    TabGroupUtils.createColorDrawableForMenu(
                            mActivity, tabGroup.color, isIncognito, mCircleSize);
            ListItem item =
                    new ListItemBuilder()
                            .withTitle(tabGroup.title)
                            .withClickListener(clickListener)
                            .withIsIncognito(isIncognito)
                            .withStartIconDrawable(startIconDrawable)
                            .withStartIconWidth(mCircleSize)
                            .withShouldTintIcon(false)
                            .build();
            result.add(item);
        }
        return result;
    }

    private @Nullable List<Tab> getLiveTabsIfAllOpen(List<Integer> tabIds) {
        List<Tab> liveTabs = getTabsById(tabIds);
        boolean areAllTabsOpen = liveTabs.size() == tabIds.size();
        return areAllTabsOpen ? liveTabs : null;
    }

    private void onAddToNewGroupClicked(List<Integer> tabIds) {
        List<Tab> liveTabs = getLiveTabsIfAllOpen(tabIds);
        if (liveTabs == null) {
            return;
        }
        TabModel tabModel = getTabModel();
        boolean isMultipleTabs = tabIds.size() > 1;
        recordMenuAction(
                R.id.add_to_new_group_sub_menu_id,
                isMultipleTabs,
                isOffTheRecord(),
                mTabStripLayout);
        createNewGroupForTabs(
                liveTabs, tabModel, /* tabMovedCallback= */ null, mTabGroupCreationCallback);
    }

    private void onMoveTabsToGroupClicked(
            List<Integer> tabIds, GroupWindowInfo tabGroup, @IdRes int menuId) {
        List<Tab> liveTabs = getLiveTabsIfAllOpen(tabIds);
        if (liveTabs == null) {
            return;
        }
        TabModel tabModel = getTabModel();
        @Nullable GroupWindowInfo liveTabGroup =
                TabGroupUiUtils.getGroupWindowInfo(
                        mActivity,
                        tabModel,
                        mTabGroupSyncService,
                        tabGroup.localId,
                        tabGroup.syncId);
        if (liveTabGroup == null) {
            return;
        }
        Profile profile = assertNonNull(tabModel.getProfile());
        boolean isValidDestination =
                TabGroupUiUtils.isValidDestination(
                        profile, liveTabGroup, mTabGroupSyncService, mTabGroupUiActionHandler);
        if (!isValidDestination) {
            return;
        }
        assumeNonNull(mMultiInstanceManager);
        boolean isMultipleTabs = tabIds.size() > 1;
        recordMenuAction(menuId, isMultipleTabs, isOffTheRecord(), mTabStripLayout);
        Runnable moveAction =
                () ->
                        TabGroupUiUtils.addTabsToGroup(
                                tabModel,
                                liveTabs,
                                liveTabGroup,
                                mTabGroupSyncService,
                                mTabGroupUiActionHandler,
                                /* tabMovedCallback= */ null,
                                /* bringToFront= */ true);
        moveAndCleanupSource(mMultiInstanceManager, moveAction);
    }

    @Override
    protected int getMenuWidth(int anchorViewWidthPx) {
        return getDimensionPixelSize(R.dimen.tab_strip_context_menu_max_width);
    }

    @Override
    protected @Nullable String getCollaborationIdOrNull(AnchorInfo anchorInfo) {
        List<Integer> tabIds = anchorInfo.getAllTabIds();
        if (tabIds.size() != 1) return null;
        var tab = getTabById(tabIds.get(0));
        if (tab == null) return null;
        return TabShareUtils.getCollaborationIdOrNull(tab.getTabGroupId(), mTabGroupSyncService);
    }

    @Override
    @RequiresNonNull("mMultiInstanceManager")
    protected void moveToNewWindow(AnchorInfo anchorInfo) {
        List<Integer> tabIds = anchorInfo.getAllTabIds();
        if (tabIds.isEmpty()) return;
        List<Tab> tabs = getTabsById(tabIds);
        if (tabs.isEmpty()) return;
        ungroupTabs(tabs);
        recordMenuAction(
                R.id.move_to_new_window_sub_menu_id,
                tabs.size() > 1,
                isOffTheRecord(),
                mTabStripLayout);
        moveAndCleanupSource(
                mMultiInstanceManager,
                () ->
                        mMultiInstanceOrchestrator.moveTabsToNewWindow(
                                mActivity,
                                tabs,
                                /* finalizeCallback= */ null,
                                NewWindowAppSource.MENU));
    }

    @Override
    @RequiresNonNull("mMultiInstanceManager")
    protected void moveToWindow(InstanceInfo instanceInfo, AnchorInfo anchorInfo) {
        List<Integer> tabIds = anchorInfo.getAllTabIds();
        if (tabIds.isEmpty()) return;
        List<Tab> tabs = getTabsById(tabIds);
        if (tabs.isEmpty()) return;
        ungroupTabs(tabs);
        recordMenuAction(
                R.id.move_to_other_window_sub_menu_id,
                tabs.size() > 1,
                isOffTheRecord(),
                mTabStripLayout);
        moveAndCleanupSource(
                mMultiInstanceManager,
                () ->
                        mMultiInstanceOrchestrator.moveTabsToWindowByIdChecked(
                                instanceInfo.instanceId,
                                tabs,
                                /* destTabIndex= */ TabList.INVALID_TAB_INDEX,
                                /* destGroupTabId= */ TabList.INVALID_TAB_INDEX,
                                /* bringToFront= */ true));
    }

    private List<ListItem> createReorderItems(AnchorInfo anchorInfo, boolean isIncognito) {
        boolean isVerticalTabs = mTabStripLayout == TabStripLayoutType.VERTICAL;
        int moveStartPlural = isVerticalTabs ? R.plurals.move_tabs_up : R.plurals.move_tabs_left;
        int moveEndPlural = isVerticalTabs ? R.plurals.move_tabs_down : R.plurals.move_tabs_right;
        int count = anchorInfo.getAllTabIds().size();
        return createReorderItems(
                anchorInfo,
                mActivity.getResources().getQuantityString(moveStartPlural, count),
                mActivity.getResources().getQuantityString(moveEndPlural, count),
                isIncognito,
                isVerticalTabs);
    }

    /** Ungroups any tabs in {@code tabs} which are currently in a group. */
    private void ungroupTabs(List<Tab> tabs) {
        List<Tab> groupedTabs = TabGroupUtils.getGroupedTabs(tabs);
        if (!groupedTabs.isEmpty()) {
            // Ungroup all tabs before performing the move operation.
            getTabModel()
                    .getTabUngrouper()
                    .ungroupTabs(groupedTabs, /* trailing= */ true, /* allowDialog= */ false);
        }
    }

    @VisibleForTesting
    public View buildMenuView(AnchorInfo anchorInfo, boolean isIncognito) {
        return buildMenuView(
                new RectProvider(new Rect()),
                anchorInfo,
                /* horizontalOverlapAnchor= */ true,
                /* verticalOverlapAnchor= */ false,
                /* animStyle= */ Resources.ID_NULL,
                HorizontalOrientation.LAYOUT_DIRECTION,
                mActivity,
                isIncognito);
    }

    /**
     * Appends extension context menu items and separating dividers to the menu for the anchor tab.
     */
    private void addExtensionItems(ModelList itemList, AnchorInfo anchorInfo, boolean isIncognito) {
        // Clean up any previously created bridge from an earlier menu invocation before
        // creating a new one for this menu. This isn't usually necessary, but can be in the cases
        // of unit tests or async menu flows (since onMenuDismissed is invoked asynchronously).
        if (mExtensionTabContextMenuBridge != null) {
            mExtensionTabContextMenuBridge.destroy();
            mExtensionTabContextMenuBridge = null;
        }
        Tab tab = getTabById(anchorInfo.getAnchorTabId());
        if (tab == null) {
            return;
        }
        WebContents webContents = tab.getWebContents();
        if (webContents == null) {
            return;
        }
        // Attempt to create the bridge to query extension items from C++. This returns
        // null if extensions are not enabled in this build or if the tab has no
        // matching items.
        mExtensionTabContextMenuBridge = ExtensionTabContextMenuBridge.create(webContents);
        if (mExtensionTabContextMenuBridge == null) {
            return;
        }
        ModelList extensionItems = mExtensionTabContextMenuBridge.getModelList();
        if (extensionItems.isEmpty()) {
            mExtensionTabContextMenuBridge.destroy();
            mExtensionTabContextMenuBridge = null;
            return;
        }
        // Separate extension items from native actions with dividers, avoiding
        // duplicate adjacent dividers.
        // First: Add a divider between this and the previous (non-extension)
        // items if the previous item was not already a divider.
        if (!itemList.isEmpty() && itemList.get(itemList.size() - 1).type != ListItemType.DIVIDER) {
            itemList.add(buildMenuDivider(isIncognito));
        }
        // Next: Go through the list, adding each item, unless it's a divider
        // and the previous item was also a divider.
        for (ListItem item : extensionItems) {
            if (item.type == ListItemType.DIVIDER
                    && (!itemList.isEmpty()
                            && itemList.get(itemList.size() - 1).type == ListItemType.DIVIDER)) {
                continue;
            }
            itemList.add(item);
        }
        // Finally: Add a trailing divider if necessary (if the final item
        // wasn't a divider).
        if (itemList.get(itemList.size() - 1).type != ListItemType.DIVIDER) {
            itemList.add(buildMenuDivider(isIncognito));
        }
    }

    @Override
    protected void onMenuDismissed() {
        super.onMenuDismissed();
        if (mExtensionTabContextMenuBridge != null) {
            mExtensionTabContextMenuBridge.destroy();
            mExtensionTabContextMenuBridge = null;
        }
        if (mOnMenuDismissedCallback != null) {
            mOnMenuDismissedCallback.run();
        }
    }

    private boolean isIncognitoBranded() {
        if (mDataProvider != null) return mDataProvider.isIncognitoBranded();
        return getTabModel().isIncognitoBranded();
    }

    private boolean isOffTheRecord() {
        if (mDataProvider != null) return mDataProvider.isOffTheRecord();
        return getTabModel().isOffTheRecord();
    }

    private @Nullable Tab getTabById(@TabId int tabId) {
        if (mDataProvider != null) return mDataProvider.getTabById(tabId);
        return getTabModel().getTabById(tabId);
    }

    private List<Tab> getTabsById(List<Integer> tabIds) {
        return getLiveTabsById(tabIds, getTabModel(), mDataProvider);
    }

    private static List<Tab> getLiveTabsById(
            List<Integer> tabIds, TabModel tabModel, @Nullable TabListDataProvider dataProvider) {
        if (dataProvider == null) {
            return TabModelUtils.getTabsById(tabIds, tabModel, /* allowClosing= */ false);
        }
        List<Tab> tabs = new ArrayList<>();
        for (int tabId : tabIds) {
            Tab tab = dataProvider.getTabById(tabId);
            if (tab != null && !tab.isClosing()) {
                tabs.add(tab);
            }
        }
        return tabs;
    }
}
