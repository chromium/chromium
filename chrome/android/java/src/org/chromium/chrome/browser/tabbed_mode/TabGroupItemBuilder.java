// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabbed_mode;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.InsetDrawable;

import androidx.annotation.IdRes;
import androidx.annotation.StringRes;

import org.chromium.base.Token;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.appmenu.AppMenuItemTheme;
import org.chromium.chrome.browser.app.appmenu.AppMenuItemUtils;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabFavicon;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncFeatures;
import org.chromium.chrome.browser.tabmodel.TabGroupUtils;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tasks.tab_management.GroupWindowChecker;
import org.chromium.chrome.browser.tasks.tab_management.GroupWindowInfo;
import org.chromium.chrome.browser.tasks.tab_management.GroupWindowState;
import org.chromium.chrome.browser.tasks.tab_management.TabGroupUiUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabShareUtils;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler;
import org.chromium.chrome.browser.ui.appmenu.AppMenuItemProperties;
import org.chromium.chrome.browser.ui.appmenu.AppMenuTabGroupItemProperties;
import org.chromium.chrome.browser.ui.appmenu.AppMenuTabItemProperties;
import org.chromium.chrome.browser.ui.favicon.FaviconHelper;
import org.chromium.components.browser_ui.widget.RoundedIconGenerator;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Objects;
import java.util.function.Supplier;

/** Builds AppMenu ListItems for TabGroup-related menus. */
@NullMarked
/* package */ class TabGroupItemBuilder {

    private final Context mContext;
    private final AppMenuItemTheme mAppMenuItemTheme;
    private final TabModelSelector mTabModelSelector;
    private final boolean mIsMenuIconAtStart;
    private final boolean mShouldShowIconBeforeItem;
    private final RoundedIconGenerator mRoundedIconGenerator;
    private final FaviconHelper.DefaultFaviconHelper mDefaultFaviconHelper;
    private final Supplier<FaviconHelper> mFaviconHelperSupplier;

    private final Supplier<@Nullable TabGroupSyncService> mTabGroupSyncServiceSupplier;

    /**
     * Constructs a new {@link TabGroupItemBuilder}.
     *
     * @param context The current {@link Context}.
     * @param appMenuItemTheme The {@link AppMenuItemTheme} to use for styling.
     * @param tabModelSelector The {@link TabModelSelector} to get the TabModel.
     * @param isMenuIconAtStart Whether the menu icon should be shown at the start.
     * @param shouldShowIconBeforeItem Whether an icon should be shown before the item.
     * @param roundedIconGenerator Generates rounded icons for favicons.
     * @param defaultFaviconHelper Helper for default favicons.
     * @param faviconHelperSupplier Supplier for fetching favicons.
     */
    /* package */ TabGroupItemBuilder(
            Context context,
            AppMenuItemTheme appMenuItemTheme,
            TabModelSelector tabModelSelector,
            boolean isMenuIconAtStart,
            boolean shouldShowIconBeforeItem,
            RoundedIconGenerator roundedIconGenerator,
            FaviconHelper.DefaultFaviconHelper defaultFaviconHelper,
            Supplier<FaviconHelper> faviconHelperSupplier,
            Supplier<@Nullable TabGroupSyncService> tabGroupSyncServiceSupplier) {
        mContext = context;
        mAppMenuItemTheme = appMenuItemTheme;
        mTabModelSelector = tabModelSelector;
        mIsMenuIconAtStart = isMenuIconAtStart;
        mShouldShowIconBeforeItem = shouldShowIconBeforeItem;
        mRoundedIconGenerator = roundedIconGenerator;
        mDefaultFaviconHelper = defaultFaviconHelper;
        mFaviconHelperSupplier = faviconHelperSupplier;
        mTabGroupSyncServiceSupplier = tabGroupSyncServiceSupplier;
    }

    /**
     * Determines whether the "Tab groups" parent menu item should be shown.
     *
     * @param currentTab The currently active {@link Tab}, or null if none is active.
     * @return true if the item should be shown, false otherwise.
     */
    /* package */ boolean shouldShowTabGroupsParentItem(@Nullable Tab currentTab) {
        if (!TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mContext)) {
            return false;
        }
        return currentTab != null || shouldShowAddToGroup(currentTab);
    }

    /**
     * Builds a {@link ListItem} for the "Tab groups" parent menu item, containing submenus.
     *
     * @param currentTab The currently active {@link Tab}, or null if none is active.
     * @return The built {@link ListItem}.
     */
    /* package */ ListItem buildTabGroupsParentItem(@Nullable Tab currentTab) {
        assert shouldShowTabGroupsParentItem(currentTab);
        boolean showIcon = mShouldShowIconBeforeItem;
        return new ListItem(
                AppMenuHandler.AppMenuItemType.MENU_ITEM_WITH_SUBMENU,
                AppMenuItemUtils.buildModelForMenuItemWithSubmenu(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.tab_groups_parent_menu_id,
                        R.string.menu_tab_groups,
                        showIcon ? R.drawable.ic_widgets : Resources.ID_NULL,
                        () -> buildSubmenuForTabGroupsParent(currentTab, showIcon),
                        mIsMenuIconAtStart));
    }

    /**
     * Determines whether the "Add to group" menu item should be shown.
     *
     * @param currentTab The currently active {@link Tab}, or null if none is active.
     * @return true if the item should be shown, false otherwise.
     */
    /* package */ boolean shouldShowAddToGroup(@Nullable Tab currentTab) {
        if (!mTabModelSelector.isTabStateInitialized()) {
            return false;
        }
        if (TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mContext)) {
            return hasOtherGroups(currentTab);
        }
        return true;
    }

    private boolean hasOtherGroups(@Nullable Tab currentTab) {
        TabModel tabModel = mTabModelSelector.getCurrentModel();
        @Nullable Token currentGroupId = getCurrentGroupId(tabModel, currentTab);

        @Nullable TabGroupSyncService syncService = mTabGroupSyncServiceSupplier.get();
        GroupWindowChecker windowChecker = new GroupWindowChecker(mContext, syncService, tabModel);
        return windowChecker.hasOtherGroups(currentGroupId);
    }

    /**
     * Builds a {@link ListItem} for the "Add to group" menu item.
     *
     * @param currentTab The currently active {@link Tab}, or null if none is active.
     * @param showIcon Whether to show an icon for the menu item.
     * @return The built {@link ListItem}.
     */
    /* package */ ListItem buildAddToGroupItem(@Nullable Tab currentTab, boolean showIcon) {
        assert shouldShowAddToGroup(currentTab);
        TabModel tabModel = mTabModelSelector.getCurrentModel();
        List<Tab> targetTabs = getTargetTabs(tabModel, currentTab);
        @Nullable Token currentGroupId =
                TabGroupId.toOptionalToken(TabGroupUtils.findSingleTabGroupIfPresent(targetTabs));
        @Nullable TabGroupSyncService syncService = mTabGroupSyncServiceSupplier.get();
        GroupWindowChecker windowChecker = new GroupWindowChecker(mContext, syncService, tabModel);
        String title =
                TabGroupUiUtils.getAddToGroupMenuItemTitle(
                        mContext,
                        currentGroupId,
                        windowChecker.hasOtherGroups(currentGroupId),
                        Math.max(1, targetTabs.size()));
        if (TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mContext)) {
            return buildAddToGroupSubmenuItem(currentTab, showIcon, title);
        }
        PropertyModel model =
                AppMenuItemUtils.buildModelForStandardMenuItem(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.add_to_group_menu_id,
                        title,
                        showIcon ? R.drawable.ic_widgets : Resources.ID_NULL,
                        mIsMenuIconAtStart);
        return AppMenuItemUtils.createStandardListItem(model, showIcon);
    }

    private ListItem buildAddToGroupSubmenuItem(
            @Nullable Tab currentTab, boolean showIcon, String title) {
        int iconRes = showIcon ? R.drawable.ic_widgets : Resources.ID_NULL;
        Supplier<List<ListItem>> submenuProvider = () -> buildSubmenuForAddToGroup(currentTab);
        PropertyModel model =
                AppMenuItemUtils.buildModelForMenuItemWithSubmenu(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.add_to_group_menu_id,
                        title,
                        iconRes,
                        submenuProvider,
                        mIsMenuIconAtStart);
        return AppMenuItemUtils.createMenuItemWithSubmenuListItem(model, showIcon);
    }

    private List<ListItem> buildSubmenuForAddToGroup(@Nullable Tab currentTab) {
        List<ListItem> submenuItems = new ArrayList<>();

        TabModel tabModel = mTabModelSelector.getCurrentModel();
        @Nullable Token currentGroupId = getCurrentGroupId(tabModel, currentTab);

        @Nullable TabGroupSyncService syncService = mTabGroupSyncServiceSupplier.get();
        GroupWindowChecker windowChecker = new GroupWindowChecker(mContext, syncService, tabModel);
        List<GroupWindowInfo> sortedGroups = windowChecker.getDefaultSortedGroupList();

        for (GroupWindowInfo tabGroup : sortedGroups) {
            if ((tabGroup.localId == null || tabGroup.groupWindowState == GroupWindowState.HIDDEN)
                    && !TabGroupUiUtils.isRemoteGroupOperationsEnabled()) {
                continue;
            }
            if (currentGroupId != null && Objects.equals(currentGroupId, tabGroup.localId)) {
                continue;
            }

            submenuItems.add(buildTabGroupListItem(tabGroup, tabModel.isIncognito()));
        }
        if (submenuItems.isEmpty()) {
            submenuItems.add(AppMenuItemUtils.buildEmptySubmenuItem());
        }
        return submenuItems;
    }

    private ListItem buildTabGroupListItem(GroupWindowInfo tabGroup, boolean isIncognito) {
        PropertyModel.Builder builder =
                AppMenuItemUtils.populateBaseModelForTextItem(
                                new PropertyModel.Builder(AppMenuTabGroupItemProperties.ALL_KEYS),
                                mAppMenuItemTheme,
                                R.id.add_to_existing_group_menu_item_id,
                                mIsMenuIconAtStart)
                        .with(AppMenuItemProperties.TITLE, tabGroup.title)
                        .with(
                                AppMenuItemProperties.ICON,
                                getTabGroupDrawable(mContext, isIncognito, tabGroup.color))
                        .with(AppMenuItemProperties.ICON_NO_TINT, true)
                        .with(
                                AppMenuTabGroupItemProperties.TAB_GROUP_ID,
                                TabGroupId.fromOptionalToken(tabGroup.localId));
        if (TabGroupUiUtils.isRemoteGroupOperationsEnabled() && tabGroup.syncId != null) {
            builder.with(AppMenuTabGroupItemProperties.SYNC_GROUP_ID, tabGroup.syncId);
        }
        return AppMenuItemUtils.createTabGroupListItem(builder.build(), /* showIcon= */ true);
    }

    /**
     * Builds a {@link ListItem} for the "New tab group" menu item. This is used in the tab switcher
     * to create an empty tab group.
     *
     * @return The built {@link ListItem}.
     */
    /* package */ ListItem buildNewTabGroupItemWithoutTab() {
        return new ListItem(
                AppMenuHandler.AppMenuItemType.STANDARD,
                AppMenuItemUtils.buildModelForStandardMenuItem(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.new_tab_group_menu_id,
                        R.string.menu_new_tab_group,
                        mShouldShowIconBeforeItem ? R.drawable.ic_widgets : Resources.ID_NULL,
                        mIsMenuIconAtStart));
    }

    /**
     * Builds a {@link ListItem} for the "Create new tab group" menu item. This is used in the
     * tab-level menu to create a new group containing the current tab.
     *
     * @param showIcon Whether to show an icon for the menu item.
     * @return The built {@link ListItem}.
     */
    private ListItem buildNewTabGroupItemWithTab(boolean showIcon) {
        return AppMenuItemUtils.createStandardListItem(
                AppMenuItemUtils.buildModelForStandardMenuItem(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.create_new_tab_group_menu_id,
                        R.string.menu_create_new_tab_group,
                        showIcon ? R.drawable.ic_library_add_24dp : Resources.ID_NULL,
                        mIsMenuIconAtStart),
                showIcon);
    }

    /**
     * Builds the submenu items for the top-level "Tab groups" item. This includes actions like
     * "Create new tab group" and a list of all existing tab groups.
     *
     * @param currentTab The currently active {@link Tab}, or null if none is active.
     * @param showIcons Whether to show icons for the menu items.
     * @return A list of {@link ListItem}s for the submenu.
     */
    private List<ListItem> buildSubmenuForTabGroupsParent(
            @Nullable Tab currentTab, boolean showIcons) {
        List<ListItem> submenuItems = new ArrayList<>();
        if (currentTab != null) {
            submenuItems.add(buildNewTabGroupItemWithTab(/* showIcon= */ false));
        }

        TabModel tabModel = mTabModelSelector.getCurrentModel();
        maybeNotifyTabGroupSyncAppMenuOpened(tabModel);
        @Nullable TabGroupSyncService syncService = mTabGroupSyncServiceSupplier.get();
        GroupWindowChecker windowChecker = new GroupWindowChecker(mContext, syncService, tabModel);
        List<GroupWindowInfo> sortedGroups = windowChecker.getDefaultSortedGroupList();

        boolean isTabStateInitialized = mTabModelSelector.isTabStateInitialized();
        List<Tab> targetTabs = getTargetTabs(tabModel, currentTab);
        @Nullable Token currentGroupId =
                TabGroupId.toOptionalToken(TabGroupUtils.findSingleTabGroupIfPresent(targetTabs));
        boolean hasOtherGroups = windowChecker.hasOtherGroups(currentGroupId);
        if (isTabStateInitialized && hasOtherGroups) {
            String title =
                    TabGroupUiUtils.getAddToGroupMenuItemTitle(
                            mContext,
                            currentGroupId,
                            /* hasOtherGroups= */ true,
                            Math.max(1, targetTabs.size()));
            ListItem addToGroupItem =
                    buildAddToGroupSubmenuItem(currentTab, /* showIcon= */ false, title);
            submenuItems.add(addToGroupItem);
        }
        if (sortedGroups.isEmpty()) {
            if (submenuItems.isEmpty()) {
                submenuItems.add(AppMenuItemUtils.buildEmptySubmenuItem());
            }
            return submenuItems;
        }

        List<ListItem> groupItems = new ArrayList<>();
        for (GroupWindowInfo tabGroup : sortedGroups) {
            if ((tabGroup.localId == null || tabGroup.groupWindowState == GroupWindowState.HIDDEN)
                    && !TabGroupUiUtils.isRemoteGroupOperationsEnabled()) {
                continue;
            }
            groupItems.add(buildTabGroupParentSubmenuItem(tabGroup, showIcons, tabModel));
        }
        if (groupItems.isEmpty()) {
            if (submenuItems.isEmpty()) {
                submenuItems.add(AppMenuItemUtils.buildEmptySubmenuItem());
            }
            return submenuItems;
        }

        submenuItems.add(
                new ListItem(
                        AppMenuHandler.AppMenuItemType.DIVIDER,
                        AppMenuItemUtils.buildModelForDivider(R.id.divider_line_id)));
        submenuItems.add(
                AppMenuItemUtils.buildHeaderItem(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.tab_groups_header_menu_id,
                        R.string.menu_tab_groups,
                        mIsMenuIconAtStart));
        submenuItems.addAll(groupItems);
        return submenuItems;
    }

    private void maybeNotifyTabGroupSyncAppMenuOpened(TabModel tabModel) {
        if (!TabGroupUiUtils.isRemoteGroupOperationsEnabled() || tabModel.isIncognitoBranded()) {
            return;
        }
        Profile profile = tabModel.getProfile();
        if (profile == null
                || profile.isOffTheRecord()
                || !profile.isNativeInitialized()
                || !TabGroupSyncFeatures.isTabGroupSyncEnabled(profile)) {
            return;
        }
        TrackerFactory.getTrackerForProfile(profile)
                .notifyEvent(EventConstants.TAB_GROUP_SYNC_APP_MENU_OPENED);
    }

    private ListItem buildTabGroupParentSubmenuItem(
            GroupWindowInfo tabGroup, boolean showIcons, TabModel tabModel) {
        PropertyModel model =
                AppMenuItemUtils.buildModelForMenuItemWithSubmenu(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.tab_group_menu_item_id,
                        tabGroup.title,
                        showIcons
                                ? getTabGroupDrawable(
                                        mContext, tabModel.isIncognito(), tabGroup.color)
                                : null,
                        () -> buildSubmenuForSpecificGroup(tabGroup, tabModel),
                        mIsMenuIconAtStart);
        model.set(AppMenuItemProperties.ICON_NO_TINT, true);

        return AppMenuItemUtils.createMenuItemWithSubmenuListItem(model, showIcons);
    }

    /**
     * Builds the submenu items for a specific tab group, including action items and individual
     * tabs.
     *
     * @param tabGroup The {@link GroupWindowInfo} representing the tab group.
     * @param tabModel The current {@link TabModel}.
     * @return A list of {@link ListItem}s representing the submenu items.
     */
    private List<ListItem> buildSubmenuForSpecificGroup(
            GroupWindowInfo tabGroup, TabModel tabModel) {
        List<ListItem> tabItems = buildTabItemsForGroup(tabGroup, tabModel);
        if (!ChromeFeatureList.sTabGroupActionsSubmenus.isEnabled()) {
            return tabItems;
        }

        if (tabItems.isEmpty()) {
            return Collections.emptyList();
        }

        List<ListItem> submenuItems = new ArrayList<>();
        submenuItems.add(
                buildTabGroupActionItem(
                        R.id.tab_group_open_group_menu_id,
                        R.string.open_group_menu_item,
                        tabGroup,
                        /* isEnabled= */ tabGroup.syncId != null
                                && tabGroup.groupWindowState != GroupWindowState.IN_CURRENT));
        if (MultiWindowUtils.isLinkNavigationToNewWindowSupported()) {
            boolean isHeadlessOtherWindow =
                    tabGroup.groupWindowState == GroupWindowState.IN_ANOTHER
                            && TabGroupUiUtils.getTabModelForGroup(tabModel, tabGroup.localId)
                                            .getTabModelType()
                                    == TabModelType.HEADLESS;
            submenuItems.add(
                    buildTabGroupActionItem(
                            R.id.tab_group_open_in_new_window_menu_id,
                            R.string.open_group_in_new_window_menu_item,
                            tabGroup,
                            /* isEnabled= */ !isHeadlessOtherWindow
                                    && (tabGroup.groupWindowState != GroupWindowState.IN_CURRENT
                                            || tabModel.getCount() > tabItems.size())));
        }
        if (!tabModel.isIncognito()
                && mTabGroupSyncServiceSupplier.get() != null
                && !TabShareUtils.isCollaborationIdValid(tabGroup.collaborationId)) {
            submenuItems.add(
                    buildTabGroupActionItem(
                            R.id.tab_group_delete_group_menu_id,
                            R.string.delete_group_menu_item,
                            tabGroup,
                            /* isEnabled= */ true));
        }
        submenuItems.add(
                new ListItem(
                        AppMenuHandler.AppMenuItemType.DIVIDER,
                        AppMenuItemUtils.buildModelForDivider(R.id.divider_line_id)));
        submenuItems.add(
                AppMenuItemUtils.buildHeaderItem(
                        mContext,
                        mAppMenuItemTheme,
                        R.id.tabs_in_group_header_menu_id,
                        R.string.tabs_in_group_section_header,
                        mIsMenuIconAtStart));
        submenuItems.addAll(tabItems);
        return submenuItems;
    }

    private ListItem buildTabGroupActionItem(
            @IdRes int itemId,
            @StringRes int titleRes,
            GroupWindowInfo tabGroup,
            boolean isEnabled) {
        PropertyModel.Builder builder =
                AppMenuItemUtils.populateBaseModelForTextItem(
                                new PropertyModel.Builder(AppMenuTabGroupItemProperties.ALL_KEYS),
                                mAppMenuItemTheme,
                                itemId,
                                mIsMenuIconAtStart)
                        .with(AppMenuItemProperties.TITLE, mContext.getString(titleRes))
                        .with(AppMenuItemProperties.ENABLED, isEnabled);
        if (tabGroup.localId != null) {
            builder.with(
                    AppMenuTabGroupItemProperties.TAB_GROUP_ID,
                    TabGroupId.fromRawToken(tabGroup.localId));
        }
        if (tabGroup.syncId != null) {
            builder.with(AppMenuTabGroupItemProperties.SYNC_GROUP_ID, tabGroup.syncId);
        }
        return AppMenuItemUtils.createTabGroupListItem(builder.build(), /* showIcon= */ false);
    }

    /**
     * Builds the list of tab items inside the given tab group.
     *
     * @param tabGroup The {@link GroupWindowInfo} representing the tab group.
     * @param tabModel The current {@link TabModel}.
     * @return A list of {@link ListItem}s representing the tabs in the group.
     */
    private List<ListItem> buildTabItemsForGroup(GroupWindowInfo tabGroup, TabModel tabModel) {
        if (tabGroup.localId == null) {
            if (!TabGroupUiUtils.isRemoteGroupOperationsEnabled()) {
                return Collections.emptyList();
            }
            return buildSubmenuForRemoteGroup(tabGroup, tabModel);
        }

        Token groupId = tabGroup.localId;
        List<Tab> tabs = TabGroupUiUtils.getLocalOrCrossWindowTabsInGroup(tabModel, groupId);
        if (tabs.isEmpty()) {
            if (TabGroupUiUtils.isRemoteGroupOperationsEnabled() && tabGroup.syncId != null) {
                return buildSubmenuForRemoteGroup(tabGroup, tabModel);
            }
            return Collections.emptyList();
        }
        Profile profile = tabModel.getProfile();
        assert profile != null;
        List<ListItem> submenuItems = new ArrayList<>();
        for (Tab tab : tabs) {
            PropertyModel model =
                    AppMenuItemUtils.populateBaseModelForTextItem(
                                    new PropertyModel.Builder(AppMenuTabItemProperties.ALL_KEYS),
                                    mAppMenuItemTheme,
                                    R.id.tab_group_tab_menu_item,
                                    mIsMenuIconAtStart)
                            .with(AppMenuItemProperties.TITLE, tab.getTitle())
                            .with(AppMenuTabItemProperties.TAB_ID, tab.getId())
                            .with(AppMenuTabItemProperties.TAB_URL, tab.getUrl())
                            .with(
                                    AppMenuItemProperties.ICON_SUPPLIER,
                                    AppMenuItemUtils.createIconSupplierForTab(
                                            mContext,
                                            tab.getUrl(),
                                            tab.getTabGroupId(),
                                            tab.isOffTheRecord(),
                                            TabFavicon.getBitmap(tab),
                                            /* fallbackToHost= */ false,
                                            mRoundedIconGenerator,
                                            mDefaultFaviconHelper,
                                            mFaviconHelperSupplier.get(),
                                            profile))
                            .build();
            submenuItems.add(new ListItem(AppMenuHandler.AppMenuItemType.TAB, model));
        }
        return submenuItems;
    }

    private List<ListItem> buildSubmenuForRemoteGroup(GroupWindowInfo tabGroup, TabModel tabModel) {
        if (tabGroup.syncId == null) {
            return Collections.emptyList();
        }
        TabGroupSyncService syncService = mTabGroupSyncServiceSupplier.get();
        if (syncService == null) {
            return Collections.emptyList();
        }
        SavedTabGroup savedGroup = syncService.getGroup(tabGroup.syncId);
        if (savedGroup == null) {
            return Collections.emptyList();
        }
        Profile profile = tabModel.getProfile();
        assert profile != null;

        List<ListItem> submenuItems = new ArrayList<>();
        for (SavedTabGroupTab tab : savedGroup.savedTabs) {
            submenuItems.add(buildSubmenuItemForSavedTab(tab, tabModel, profile));
        }
        return submenuItems;
    }

    private ListItem buildSubmenuItemForSavedTab(
            SavedTabGroupTab tab, TabModel tabModel, Profile profile) {
        GURL tabUrl = tab.url != null ? tab.url : GURL.emptyGURL();
        PropertyModel model =
                AppMenuItemUtils.populateBaseModelForTextItem(
                                new PropertyModel.Builder(AppMenuTabItemProperties.ALL_KEYS),
                                mAppMenuItemTheme,
                                R.id.tab_group_tab_menu_item,
                                mIsMenuIconAtStart)
                        .with(AppMenuItemProperties.TITLE, tab.title != null ? tab.title : "")
                        .with(
                                AppMenuTabItemProperties.TAB_ID,
                                tab.localId != null ? tab.localId : Tab.INVALID_TAB_ID)
                        .with(AppMenuTabItemProperties.TAB_URL, tabUrl)
                        .with(
                                AppMenuItemProperties.ICON_SUPPLIER,
                                AppMenuItemUtils.createIconSupplierForTab(
                                        mContext,
                                        tabUrl,
                                        /* tabGroupId= */ null,
                                        tabModel.isIncognito(),
                                        /* cachedFavicon= */ null,
                                        /* fallbackToHost= */ false,
                                        mRoundedIconGenerator,
                                        mDefaultFaviconHelper,
                                        mFaviconHelperSupplier.get(),
                                        profile))
                        .build();
        return new ListItem(AppMenuHandler.AppMenuItemType.TAB, model);
    }

    private @Nullable Token getCurrentGroupId(TabModel tabModel, @Nullable Tab currentTab) {
        return TabGroupId.toOptionalToken(
                TabGroupUtils.findSingleTabGroupIfPresent(getTargetTabs(tabModel, currentTab)));
    }

    private List<Tab> getTargetTabs(TabModel tabModel, @Nullable Tab currentTab) {
        if (currentTab == null) {
            return Collections.emptyList();
        }
        List<Tab> selectedTabs = tabModel.getOrderedMultiSelectedTabs();
        return selectedTabs.isEmpty() ? List.of(currentTab) : selectedTabs;
    }

    /**
     * Helper to get a drawable for a tab group.
     *
     * @param context The current {@link Context}.
     * @param isIncognito Whether the tab group is incognito.
     * @param color The color of the tab group.
     * @return The {@link Drawable} representing the tab group color.
     */
    /* package */ static Drawable getTabGroupDrawable(
            Context context, boolean isIncognito, @TabGroupColorId int color) {
        int circleSize =
                context.getResources()
                        .getDimensionPixelSize(R.dimen.tab_group_nested_menu_color_icon_size);
        int iconSize =
                context.getResources()
                        .getDimensionPixelSize(org.chromium.ui.R.dimen.list_menu_item_icon_size);
        Drawable colorDrawable =
                TabGroupUtils.createColorDrawableForMenu(context, color, isIncognito, circleSize);
        int inset = (iconSize - circleSize) / 2;
        return new InsetDrawable(
                colorDrawable, /* leftInset= */ 0, inset, /* rightInset= */ 0, inset);
    }
}
