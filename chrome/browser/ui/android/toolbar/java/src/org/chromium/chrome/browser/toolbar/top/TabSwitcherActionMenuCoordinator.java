// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.top;

import android.content.Context;
import android.view.View;
import android.view.View.OnLongClickListener;
import android.widget.ListView;
import android.widget.PopupWindow;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.Callback;
import org.chromium.base.metrics.RecordUserAction;
import org.chromium.base.supplier.MonotonicObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.toolbar.MenuBuilderHelper;
import org.chromium.chrome.browser.toolbar.R;
import org.chromium.components.browser_ui.widget.BrowserUiListMenuUtils;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.components.feature_engagement.EventConstants;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListItemType;
import org.chromium.ui.listmenu.ListMenu;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.listmenu.ListMenuDelegate;
import org.chromium.ui.listmenu.ListMenuItemProperties;
import org.chromium.ui.listmenu.ListSectionDividerProperties;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.RectProvider;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/**
 * The main coordinator for the Tab Switcher Action Menu, responsible for creating the popup menu
 * (popup window) in general and building a list of menu items.
 */
@NullMarked
public class TabSwitcherActionMenuCoordinator {
    @Retention(RetentionPolicy.SOURCE)
    @IntDef({
        MenuItemType.DIVIDER,
        MenuItemType.CLOSE_TAB,
        MenuItemType.NEW_TAB,
        MenuItemType.NEW_INCOGNITO_TAB,
        MenuItemType.CLOSE_ALL_INCOGNITO_TABS,
        MenuItemType.ADD_TAB_TO_GROUP,
        MenuItemType.ADD_TAB_TO_NEW_GROUP,
        MenuItemType.NEW_WINDOW,
        MenuItemType.NEW_INCOGNITO_WINDOW,
    })
    public @interface MenuItemType {
        int DIVIDER = 0;
        int CLOSE_TAB = 1;
        int NEW_TAB = 2;
        int NEW_INCOGNITO_TAB = 3;
        int CLOSE_ALL_INCOGNITO_TABS = 4;
        int ADD_TAB_TO_GROUP = 5;
        int ADD_TAB_TO_NEW_GROUP = 6;
        int NEW_WINDOW = 7;
        int NEW_INCOGNITO_WINDOW = 8;
    }

    /** Functional interface to check whether other tab groups exist. */
    @FunctionalInterface
    public interface TabGroupExistenceChecker {
        /**
         * @param tabModel The {@link TabModel} to check.
         * @param currentTabGroupId The current tab group ID, or null.
         * @return Whether another tab group exists.
         */
        boolean hasOtherTabGroups(TabModel tabModel, @Nullable TabGroupId currentTabGroupId);
    }

    /**
     * @param onItemClicked The clicked listener handling clicks on TabSwitcherActionMenu.
     * @param profile The {@link Profile} associated with the tabs.
     * @param tabModelSelectorSupplier Supplier of the {@link TabModelSelector}.
     * @param tabGroupExistenceChecker The {@link TabGroupExistenceChecker} to check for tab groups.
     * @return a long click listener of the long press action of tab switcher button.
     */
    public static OnLongClickListener createOnLongClickListener(
            Callback<Integer> onItemClicked,
            Profile profile,
            MonotonicObservableSupplier<TabModelSelector> tabModelSelectorSupplier,
            TabGroupExistenceChecker tabGroupExistenceChecker) {
        return createOnLongClickListener(
                new TabSwitcherActionMenuCoordinator(
                        profile, tabModelSelectorSupplier, tabGroupExistenceChecker),
                profile,
                onItemClicked);
    }

    // internal helper function to create a long click listener.
    protected static OnLongClickListener createOnLongClickListener(
            TabSwitcherActionMenuCoordinator menu,
            Profile profile,
            Callback<Integer> onItemClicked) {
        return (view) -> {
            Context context = view.getContext();
            menu.displayMenu(
                    context,
                    (ListMenuButton) view,
                    menu.buildMenuItems(),
                    (id) -> {
                        recordUserActions(id);
                        onItemClicked.onResult(id);
                    });
            RecordUserAction.record("MobileToolbarTabSwitcherLongPress");
            TrackerFactory.getTrackerForProfile(profile)
                    .notifyEvent(EventConstants.TAB_SWITCHER_BUTTON_LONG_CLICKED);
            return true;
        };
    }

    private static void recordUserActions(int id) {
        if (id == R.id.close_tab) {
            RecordUserAction.record("MobileMenuCloseTab.LongTapMenu");
        } else if (id == R.id.new_tab_menu_id) {
            RecordUserAction.record("MobileMenuNewTab.LongTapMenu");
        } else if (id == R.id.new_incognito_tab_menu_id) {
            RecordUserAction.record("MobileMenuNewIncognitoTab.LongTapMenu");
        } else if (id == R.id.close_all_incognito_tabs_menu_id) {
            RecordUserAction.record("MobileMenuCloseAllIncognitoTabs.LongTapMenu");
        } else if (id == R.id.add_tab_to_group_menu_id) {
            RecordUserAction.record("MobileMenuAddToGroup.LongTapMenu");
        } else if (id == R.id.add_tab_to_new_group_menu_id) {
            RecordUserAction.record("MobileMenuAddToNewGroup.LongTapMenu");
        } else if (id == R.id.new_window_menu_id) {
            RecordUserAction.record("MobileMenuNewWindow.LongTapMenu");
        } else if (id == R.id.new_incognito_window_menu_id) {
            RecordUserAction.record("MobileMenuNewIncognitoWindow.LongTapMenu");
        }
    }

    private final MonotonicObservableSupplier<TabModelSelector> mTabModelSelectorSupplier;
    private final Profile mProfile;
    private final TabGroupExistenceChecker mTabGroupExistenceChecker;

    // For test.
    private @Nullable View mContentView;

    /** Construct a coordinator with an injected {@link TabGroupExistenceChecker}. */
    TabSwitcherActionMenuCoordinator(
            Profile profile,
            MonotonicObservableSupplier<TabModelSelector> tabModelSelectorSupplier,
            TabGroupExistenceChecker tabGroupExistenceChecker) {
        mProfile = profile;
        mTabModelSelectorSupplier = tabModelSelectorSupplier;
        mTabGroupExistenceChecker = tabGroupExistenceChecker;
    }

    /**
     * Created and display the tab switcher action menu anchored to the specified view.
     *
     * @param context The context of the TabSwitcherActionMenu.
     * @param anchorView The anchor {@link View} of the {@link PopupWindow}.
     * @param listItems The menu item models.
     * @param onItemClicked The clicked listener handling clicks on TabSwitcherActionMenu.
     */
    @VisibleForTesting
    void displayMenu(
            final Context context,
            ListMenuButton anchorView,
            ModelList listItems,
            Callback<Integer> onItemClicked) {
        RectProvider rectProvider = MenuBuilderHelper.getRectProvider(anchorView);
        BasicListMenu listMenu =
                BrowserUiListMenuUtils.getBasicListMenu(
                        context,
                        listItems,
                        (model, view) -> {
                            onItemClicked.onResult(model.get(ListMenuItemProperties.MENU_ITEM_ID));
                        });

        mContentView = listMenu.getContentView();
        int verticalPadding =
                context.getResources()
                        .getDimensionPixelOffset(R.dimen.tab_switcher_menu_vertical_padding);
        ListView listView = listMenu.getListView();
        listView.setPaddingRelative(
                listView.getPaddingStart(),
                verticalPadding,
                listView.getPaddingEnd(),
                verticalPadding);
        ListMenuDelegate delegate =
                new ListMenuDelegate() {
                    @Override
                    public ListMenu getListMenu() {
                        return listMenu;
                    }

                    @Override
                    public RectProvider getRectProvider(View listMenuButton) {
                        return rectProvider;
                    }
                };

        anchorView.setDelegate(delegate, false);
        anchorView.showMenu();
    }

    @VisibleForTesting
    @Nullable View getContentView() {
        return mContentView;
    }

    ModelList buildMenuItems() {
        TabModelSelector selector = mTabModelSelectorSupplier.get();
        boolean isCurrentModelIncognito =
                selector != null && selector.isIncognitoBrandedModelSelected();
        boolean hasIncognitoTabs = selector != null && selector.getModel(true).getCount() > 0;
        boolean supportedMixedWindows = !IncognitoUtils.shouldOpenIncognitoAsWindow();
        ModelList itemList = new ModelList();
        itemList.add(buildListItemByMenuItemType(MenuItemType.CLOSE_TAB));
        if (!supportedMixedWindows && isCurrentModelIncognito && hasIncognitoTabs) {
            itemList.add(buildListItemByMenuItemType(MenuItemType.CLOSE_ALL_INCOGNITO_TABS));
        }
        itemList.add(buildListItemByMenuItemType(MenuItemType.DIVIDER));
        if (supportedMixedWindows || !isCurrentModelIncognito) {
            itemList.add(buildListItemByMenuItemType(MenuItemType.NEW_TAB));
        }
        if (supportedMixedWindows || isCurrentModelIncognito) {
            itemList.add(buildListItemByMenuItemType(MenuItemType.NEW_INCOGNITO_TAB));
        }
        if (!supportedMixedWindows) {
            itemList.add(buildListItemByMenuItemType(MenuItemType.NEW_WINDOW));
            itemList.add(buildListItemByMenuItemType(MenuItemType.NEW_INCOGNITO_WINDOW));
        }
        maybeBuildAddToGroup(itemList);
        return itemList;
    }

    private void maybeBuildAddToGroup(ModelList itemList) {
        TabModelSelector selector = mTabModelSelectorSupplier.get();
        if (selector == null || !selector.isTabStateInitialized()) return;
        TabModel tabModel = selector.getCurrentModel();
        if (!tabModel.isTabStateInitialized()) return;

        Tab currentTab = selector.getCurrentTabSupplier().get();
        TabGroupId currentTabGroupId = currentTab != null ? currentTab.getTabGroupId() : null;
        if (mTabGroupExistenceChecker.hasOtherTabGroups(tabModel, currentTabGroupId)) {
            itemList.add(buildListItemByMenuItemType(MenuItemType.ADD_TAB_TO_GROUP));
        } else {
            itemList.add(buildListItemByMenuItemType(MenuItemType.ADD_TAB_TO_NEW_GROUP));
        }
    }

    protected ListItem buildListItemByMenuItemType(@MenuItemType int type) {
        boolean enabled = IncognitoUtils.isIncognitoModeEnabled(mProfile);
        boolean forced = IncognitoUtils.isIncognitoModeForced(mProfile);
        switch (type) {
            case MenuItemType.CLOSE_TAB:
                return new ListItemBuilder()
                        .withTitleRes(R.string.close_tab)
                        .withMenuId(R.id.close_tab)
                        .withStartIconRes(R.drawable.btn_close)
                        .build();
            case MenuItemType.NEW_TAB:
                ListItemBuilder newTabBuilder =
                        new ListItemBuilder()
                                .withTitleRes(R.string.menu_new_tab)
                                .withMenuId(R.id.new_tab_menu_id);
                if (forced) {
                    newTabBuilder.withEnabled(false);
                    newTabBuilder.withStartIconRes(R.drawable.ic_domain);
                } else {
                    newTabBuilder.withStartIconRes(
                            IncognitoUtils.shouldOpenIncognitoAsWindow()
                                    ? R.drawable.ic_add_box_rounded_corner
                                    : R.drawable.new_tab_icon);
                }
                return newTabBuilder.build();
            case MenuItemType.NEW_INCOGNITO_TAB:
                return new ListItemBuilder()
                        .withTitleRes(R.string.menu_new_incognito_tab)
                        .withMenuId(R.id.new_incognito_tab_menu_id)
                        .withStartIconRes(
                                IncognitoUtils.shouldOpenIncognitoAsWindow()
                                        ? R.drawable.ic_add_box_rounded_corner
                                        : R.drawable.ic_incognito)
                        .withEnabled(enabled)
                        .build();
            case MenuItemType.CLOSE_ALL_INCOGNITO_TABS:
                return new ListItemBuilder()
                        .withTitleRes(R.string.menu_close_all_incognito_tabs)
                        .withMenuId(R.id.close_all_incognito_tabs_menu_id)
                        .withStartIconRes(R.drawable.ic_close_all_tabs)
                        .build();
            case MenuItemType.ADD_TAB_TO_GROUP:
                return new ListItemBuilder()
                        .withTitleRes(
                                isCurrentTabInGroup()
                                        ? R.string.menu_move_tab_to_group
                                        : R.string.menu_add_tab_to_group)
                        .withMenuId(R.id.add_tab_to_group_menu_id)
                        .withStartIconRes(R.drawable.ic_widgets)
                        .build();
            case MenuItemType.ADD_TAB_TO_NEW_GROUP:
                return new ListItemBuilder()
                        .withTitleRes(R.string.menu_add_tab_to_new_group)
                        .withMenuId(R.id.add_tab_to_new_group_menu_id)
                        .withStartIconRes(R.drawable.ic_widgets)
                        .build();
            case MenuItemType.NEW_WINDOW:
                ListItemBuilder newWindowBuilder =
                        new ListItemBuilder()
                                .withTitleRes(R.string.menu_new_window)
                                .withMenuId(R.id.new_window_menu_id);
                if (forced) {
                    newWindowBuilder.withEnabled(false);
                    newWindowBuilder.withStartIconRes(R.drawable.ic_domain);
                } else {
                    newWindowBuilder.withStartIconRes(R.drawable.ic_new_window);
                }
                return newWindowBuilder.build();
            case MenuItemType.NEW_INCOGNITO_WINDOW:
                return new ListItemBuilder()
                        .withTitleRes(R.string.menu_new_incognito_window)
                        .withMenuId(R.id.new_incognito_window_menu_id)
                        .withStartIconRes(R.drawable.ic_incognito)
                        .withEnabled(enabled)
                        .build();
            case MenuItemType.DIVIDER:
            default:
                return buildMenuDivider();
        }
    }

    private ListItem buildMenuDivider() {
        PropertyModel.Builder builder =
                new PropertyModel.Builder(ListSectionDividerProperties.ALL_KEYS);
        if (mProfile.isIncognitoBranded()) {
            builder.with(ListSectionDividerProperties.COLOR_ID, R.color.divider_color_light);
        }
        builder.with(
                ListSectionDividerProperties.LEFT_PADDING_DIMEN_ID,
                R.dimen.list_menu_item_horizontal_padding);
        builder.with(
                ListSectionDividerProperties.RIGHT_PADDING_DIMEN_ID,
                R.dimen.list_menu_item_horizontal_padding);
        return new ListItem(ListItemType.DIVIDER, builder.build());
    }

    private boolean isCurrentTabInGroup() {
        TabModelSelector tabModelSelector = mTabModelSelectorSupplier.get();
        if (tabModelSelector != null) {
            Tab tab = tabModelSelector.getCurrentTabSupplier().get();
            return tab != null && tab.getTabGroupId() != null;
        }
        return false;
    }
}
