// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.ui.listmenu.ListMenuItemProperties.CLICK_LISTENER;
import static org.chromium.ui.listmenu.ListMenuItemProperties.MENU_ITEM_ID;
import static org.chromium.ui.listmenu.ListMenuUtils.createAdapter;

import android.app.Activity;
import android.content.Context;
import android.graphics.drawable.Drawable;
import android.view.LayoutInflater;
import android.view.View;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ContextUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.KeyboardShortcuts;
import org.chromium.chrome.browser.bookmarks.BookmarkAllTabsHandler;
import org.chromium.chrome.browser.compositor.overlays.strip.TabContextMenuCoordinator.TabStripLayoutType;
import org.chromium.chrome.browser.compositor.overlays.strip.TabStripMenuMetricsUtils.StripMenuAction;
import org.chromium.chrome.browser.glic.GlicHelper;
import org.chromium.chrome.browser.glic.GlicUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.multiwindow.UiUtils.NameWindowDialogSource;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModel.RecentlyClosedEntryType;
import org.chromium.chrome.browser.task_manager.TaskManager;
import org.chromium.chrome.browser.task_manager.TaskManagerFactory;
import org.chromium.chrome.browser.tasks.tab_management.TabOverflowMenuCoordinator;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabCollapseButtonContextMenuCoordinator;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils.ExpandOnHoverToggleEntryPoint;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils.LayoutSwitchEntryPoint;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.components.browser_ui.widget.list_view.TouchTrackingListView;
import org.chromium.ui.UiUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.listmenu.BasicListMenu;
import org.chromium.ui.listmenu.ListMenu.Delegate;
import org.chromium.ui.listmenu.ListMenuItemAdapter;
import org.chromium.ui.listmenu.ListMenuUtils;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.AnchoredPopupWindow.HorizontalOrientation;
import org.chromium.ui.widget.RectProvider;

import java.util.Set;
import java.util.function.BooleanSupplier;
import java.util.function.Function;

/**
 * Coordinator for the context menu on the tab strip. It is responsible for creating a list of menu
 * items, setting up the menu, and displaying the menu.
 */
@NullMarked
public class TabStripContextMenuCoordinator {

    private final Context mContext;
    private final TabModel mTabModel;
    private final MultiInstanceManager mMultiInstanceManager;
    private final WindowAndroid mWindowAndroid;
    private final SnackbarManager mSnackbarManager;
    private final Runnable mOnNewTabClick;
    private final @Nullable BooleanSupplier mCanActivateTabLayoutToggleMenuSupplier;
    private final @TabStripLayoutType int mTabStripLayout;
    private @Nullable AnchoredPopupWindow mMenuWindow;
    private @Nullable Runnable mOnMenuDismissedCallback;

    /**
     * Creates the TabStripContextMenuCoordinator object.
     *
     * @param tabModel The {@link TabModel} to act on.
     * @param multiInstanceManager The {@link MultiInstanceManager} to manage windows.
     * @param windowAndroid The {@link WindowAndroid} current window.
     * @param snackbarManager The {@link SnackbarManager} used to show snackbar UI.
     * @param onNewTabClick Runnable executed on new tab button click.
     * @param canActivateTabLayoutToggleMenuSupplier Supplies whether tab layout toggle menu can be
     *     activated.
     * @param tabStripLayout The active {@link TabStripLayoutType}.
     * @param onMenuDismissedCallback Callback invoked when the context menu is dismissed.
     */
    public static TabStripContextMenuCoordinator createContextMenuCoordinator(
            TabModel tabModel,
            MultiInstanceManager multiInstanceManager,
            WindowAndroid windowAndroid,
            SnackbarManager snackbarManager,
            Runnable onNewTabClick,
            @Nullable BooleanSupplier canActivateTabLayoutToggleMenuSupplier,
            @TabStripLayoutType int tabStripLayout,
            @Nullable Runnable onMenuDismissedCallback) {
        return new TabStripContextMenuCoordinator(
                tabModel,
                multiInstanceManager,
                windowAndroid,
                snackbarManager,
                onNewTabClick,
                canActivateTabLayoutToggleMenuSupplier,
                tabStripLayout,
                onMenuDismissedCallback);
    }

    private TabStripContextMenuCoordinator(
            TabModel tabModel,
            MultiInstanceManager multiInstanceManager,
            WindowAndroid windowAndroid,
            SnackbarManager snackbarManager,
            Runnable onNewTabClick,
            @Nullable BooleanSupplier canActivateTabLayoutToggleMenuSupplier,
            @TabStripLayoutType int tabStripLayout,
            @Nullable Runnable onMenuDismissedCallback) {
        mTabModel = tabModel;
        mMultiInstanceManager = multiInstanceManager;
        mWindowAndroid = windowAndroid;
        mContext = assumeNonNull(windowAndroid.getActivity().get());
        mSnackbarManager = snackbarManager;
        mOnNewTabClick = onNewTabClick;
        mCanActivateTabLayoutToggleMenuSupplier = canActivateTabLayoutToggleMenuSupplier;
        mTabStripLayout = tabStripLayout;
        mOnMenuDismissedCallback = onMenuDismissedCallback;
    }

    /**
     * Shows the context menu.
     *
     * @param anchorViewRectProvider The {@link RectProvider} for the anchor view.
     * @param isIncognito Whether the menu is shown in incognito mode.
     * @param activity The {@link Activity} in which the menu is shown.
     */
    public void showMenu(
            RectProvider anchorViewRectProvider, boolean isIncognito, Activity activity) {
        View contentView = buildMenuView(isIncognito);
        if (contentView == null) return;

        View decorView = activity.getWindow().getDecorView();
        mMenuWindow =
                buildMenuWindow(
                        mContext, decorView, contentView, anchorViewRectProvider, isIncognito);
        mMenuWindow.addOnDismissListener(
                () -> {
                    if (mOnMenuDismissedCallback != null) {
                        mOnMenuDismissedCallback.run();
                    }
                });
        mMenuWindow.show();
        TabStripMenuMetricsUtils.recordStripMenuUserAction(StripMenuAction.SHOWN, mTabStripLayout);
    }

    private void configureMenuItems(ModelList itemList, boolean isIncognito) {
        // Add "New tab" option.
        itemList.add(
                new ListItemBuilder()
                        .withTitleRes(R.string.menu_new_tab)
                        .withMenuId(R.id.new_tab_menu_id)
                        .withIsIncognito(isIncognito)
                        .withShortcutText(
                                KeyboardShortcuts.getShortcutText(mContext, R.id.new_tab_menu_id))
                        .build());
        // Add "Reopen closed tab/tabs/group" option.
        @RecentlyClosedEntryType
        int recentlyClosedEntryType = mTabModel.getMostRecentlyClosedEntryType();
        int titleRes = R.string.menu_reopen_closed_tab;
        if (recentlyClosedEntryType == RecentlyClosedEntryType.TABS) {
            titleRes = R.string.menu_reopen_closed_tabs;
        } else if (recentlyClosedEntryType == RecentlyClosedEntryType.GROUP) {
            titleRes = R.string.menu_reopen_closed_group;
        }
        itemList.add(
                new ListItemBuilder()
                        .withTitleRes(titleRes)
                        .withMenuId(R.id.reopen_closed_entry)
                        .withIsIncognito(isIncognito)
                        .withEnabled(recentlyClosedEntryType != RecentlyClosedEntryType.NONE)
                        .withShortcutText(
                                KeyboardShortcuts.getShortcutText(
                                        mContext, R.id.reopen_closed_entry))
                        .build());
        // Add "Bookmark all tabs" option.
        if (!isIncognito) {
            itemList.add(
                    new ListItemBuilder()
                            .withTitleRes(R.string.menu_bookmark_all_tabs)
                            .withMenuId(R.id.bookmark_all_tabs)
                            .withIsIncognito(false)
                            .withEnabled(mTabModel.getCount() > 1)
                            .withShortcutText(
                                    KeyboardShortcuts.getShortcutText(
                                            mContext, R.id.bookmark_all_tabs))
                            .build());
        }
        // Add "Name window" option.
        if (MultiWindowUtils.isMultiInstanceApi31Enabled()) {
            itemList.add(
                    new ListItemBuilder()
                            .withTitleRes(R.string.menu_name_window)
                            .withMenuId(R.id.name_window)
                            .withIsIncognito(isIncognito)
                            .build());
        }
        // Add "Pin Gemini" option with divider
        Profile profile = mTabModel.getProfile();
        if (profile != null) {
            profile = profile.getOriginalProfile();
            if (GlicUtils.isTabStripGlicSupported(mContext, profile)) {
                itemList.add(BasicListMenu.buildMenuDivider(isIncognito));

                boolean isPinned = GlicUtils.isButtonPinnedToTabStrip(profile);
                itemList.add(
                        new ListItemBuilder()
                                .withTitleRes(isPinned ? R.string.glic_unpin : R.string.glic_pin)
                                .withMenuId(isPinned ? R.id.unpin_glic : R.id.pin_glic)
                                .withIsIncognito(isIncognito)
                                .build());
            }
        }
        // Add vertical tabs section (layout option and send feedback) with divider
        if (VerticalTabUtils.isVerticalTabsEligible(mContext)) {
            itemList.add(BasicListMenu.buildMenuDivider(isIncognito));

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
                                    mContext, profile);

            CharSequence title;
            if (showNewBadge) {
                // Prepare the title with the "New" badge.
                title = VerticalTabUtils.getTitleWithNewBadge(mContext, layoutTitleRes);
            } else {
                // Show the regular title without the "New" badge.
                title = mContext.getString(layoutTitleRes);
            }

            ListItem item =
                    new ListItemBuilder()
                            .withTitle(title)
                            .withMenuId(R.id.toggle_tab_layout_menu_id)
                            .withIsIncognito(isIncognito)
                            .withEnabled(enabled)
                            .build();
            itemList.add(item);

            // Add the checkable "Auto expand tabs on hover" option for the vertical tab strip.
            if (mTabStripLayout == TabStripLayoutType.VERTICAL
                    && profile != null
                    && VerticalTabUtils.isExpandOnHoverFeatureEnabled()) {
                itemList.add(
                        VerticalTabCollapseButtonContextMenuCoordinator.buildExpandOnHoverMenuItem(
                                mContext, profile, isIncognito));
            }
        }

        // Add "Task Manager" option with divider.
        if (TaskManager.isEnabled()) {
            itemList.add(BasicListMenu.buildMenuDivider(isIncognito));
            itemList.add(
                    new ListItemBuilder()
                            .withTitleRes(R.string.menu_task_manager)
                            .withMenuId(R.id.task_manager)
                            .withIsIncognito(isIncognito)
                            .withShortcutText(
                                    KeyboardShortcuts.getShortcutText(mContext, R.id.task_manager))
                            .build());
        }
    }

    @VisibleForTesting
    @Nullable
    public AnchoredPopupWindow getPopupWindow() {
        return mMenuWindow;
    }

    @VisibleForTesting
    public @Nullable View buildMenuView(boolean isIncognito) {
        ModelList modelList = new ModelList();
        configureMenuItems(modelList, isIncognito);
        if (modelList.isEmpty()) return null;

        return inflateMenuContentView(mContext, modelList, this::getListMenuDelegate);
    }

    @VisibleForTesting
    Delegate getListMenuDelegate(View contentView) {
        return (model, view) -> {
            // Because ListMenuItemAdapter always uses the delegate if there is
            // one, we need to manually call click listeners.
            if (model.containsKey(CLICK_LISTENER) && model.get(CLICK_LISTENER) != null) {
                model.get(CLICK_LISTENER).onClick(contentView);
                return;
            }
            Profile profile = mTabModel.getProfile();
            if (profile != null) {
                profile = profile.getOriginalProfile();
            }
            if (model.get(MENU_ITEM_ID) == R.id.new_tab_menu_id) {
                mOnNewTabClick.run();
            } else if (model.get(MENU_ITEM_ID) == R.id.reopen_closed_entry) {
                TabStripMenuMetricsUtils.recordStripMenuUserAction(
                        StripMenuAction.REOPEN_CLOSED_ENTRY, mTabStripLayout);
                mTabModel.openMostRecentlyClosedEntry();
            } else if (model.get(MENU_ITEM_ID) == R.id.bookmark_all_tabs) {
                BookmarkAllTabsHandler.bookmarkAllTabs(mTabModel, mWindowAndroid, mSnackbarManager);
            } else if (model.get(MENU_ITEM_ID) == R.id.name_window) {
                mMultiInstanceManager.showNameWindowDialog(NameWindowDialogSource.TAB_STRIP);
            } else if (model.get(MENU_ITEM_ID) == R.id.toggle_tab_layout_menu_id) {
                TabStripMenuMetricsUtils.recordStripMenuUserAction(
                        StripMenuAction.TOGGLE_TAB_LAYOUT, mTabStripLayout);
                boolean isEnablingVerticalTabs = mTabStripLayout == TabStripLayoutType.HORIZONTAL;
                VerticalTabUtils.recordLayoutToggle(
                        mContext,
                        LayoutSwitchEntryPoint.TAB_STRIP_CONTEXT_MENU,
                        isEnablingVerticalTabs);
                if (mContext instanceof MenuOrKeyboardActionController controller) {
                    controller.onMenuOrKeyboardAction(
                            R.id.toggle_tab_layout_menu_id, /* fromMenu= */ false);
                }
            } else if (model.get(MENU_ITEM_ID) == R.id.toggle_expand_tabs_on_hover_menu_id) {
                if (profile != null) {
                    VerticalTabUtils.setExpandOnHoverEnabled(
                            profile,
                            !VerticalTabUtils.isExpandOnHoverEnabled(profile),
                            ExpandOnHoverToggleEntryPoint.TAB_STRIP_CONTEXT_MENU);
                }
            } else if (model.get(MENU_ITEM_ID) == R.id.pin_glic) {
                TabStripMenuMetricsUtils.recordStripMenuUserAction(
                        StripMenuAction.PIN_GLIC, mTabStripLayout);
                if (profile != null) {
                    GlicUtils.setButtonPinnedToTabStrip(profile, true);
                }
            } else if (model.get(MENU_ITEM_ID) == R.id.unpin_glic) {
                TabStripMenuMetricsUtils.recordStripMenuUserAction(
                        StripMenuAction.UNPIN_GLIC, mTabStripLayout);
                if (profile != null) {
                    GlicUtils.setButtonPinnedToTabStrip(profile, false);
                    GlicHelper.showUnpinnedSnackbar(mSnackbarManager, mContext, profile);
                }
            } else if (model.get(MENU_ITEM_ID) == R.id.task_manager) {
                TabStripMenuMetricsUtils.recordStripMenuUserAction(
                        StripMenuAction.TASK_MANAGER, mTabStripLayout);
                TaskManager taskManager = TaskManagerFactory.createTaskManager();
                taskManager.launch(ContextUtils.getApplicationContext());
            }
            assumeNonNull(mMenuWindow).dismiss();
        };
    }

    /**
     * Dismisses the menu. No-op if the menu holder is {@code null}, and therefore the menu is not
     * already showing.
     */
    public void dismiss() {
        if (mMenuWindow != null) {
            mMenuWindow.dismiss();
        }
    }

    /** Permanently cleans up this component. */
    public void destroy() {
        mOnMenuDismissedCallback = null;
        dismiss();
        mMenuWindow = null;
    }

    /** Returns whether the context menu is currently showing. */
    public boolean isMenuShowing() {
        return mMenuWindow != null && mMenuWindow.isShowing();
    }

    /**
     * Inflates the content view of a menu styled like the tab strip context menu, and populates it
     * with the given items.
     *
     * @param context The {@link Context} used to inflate the view.
     * @param modelList The menu items to show.
     * @param delegateForContentView Returns the {@link Delegate} handling item clicks for the given
     *     content view.
     * @return The inflated content view.
     */
    public static View inflateMenuContentView(
            Context context, ModelList modelList, Function<View, Delegate> delegateForContentView) {
        // TODO (crbug.com/436283175): Update the name of this resource for generic use.
        View contentView =
                LayoutInflater.from(context)
                        .inflate(R.layout.tab_switcher_action_menu_layout, /* root= */ null);
        ListMenuUtils.clipContentViewOutline(contentView, R.attr.popupBgCornerRadius);

        // TODO (crbug.com/436283175): Update the name of this resource for generic use.
        TouchTrackingListView touchTrackingListView =
                contentView.findViewById(R.id.tab_group_action_menu_list);
        ListMenuItemAdapter adapter =
                createAdapter(modelList, Set.of(), delegateForContentView.apply(contentView));
        touchTrackingListView.setItemsCanFocus(true);
        touchTrackingListView.setAdapter(adapter);
        return contentView;
    }

    /**
     * Builds, but does not show, a popup window styled and sized like the tab strip context menu.
     *
     * @param context The {@link Context} used to build the popup.
     * @param decorView The decor view of the window in which the popup is shown.
     * @param contentView The content view, inflated by {@link #inflateMenuContentView}.
     * @param anchorViewRectProvider The {@link RectProvider} to anchor the popup to.
     * @param isIncognito Whether the popup is shown in incognito mode.
     * @return The popup window.
     */
    public static AnchoredPopupWindow buildMenuWindow(
            Context context,
            View decorView,
            View contentView,
            RectProvider anchorViewRectProvider,
            boolean isIncognito) {
        Drawable background = TabOverflowMenuCoordinator.getMenuBackground(context, isIncognito);
        TabOverflowMenuCoordinator.offsetPopupRect(
                context, isIncognito, anchorViewRectProvider.getRect());

        TouchTrackingListView touchTrackingListView =
                contentView.findViewById(R.id.tab_group_action_menu_list);
        ListMenuItemAdapter adapter = (ListMenuItemAdapter) touchTrackingListView.getAdapter();

        // Similar to Chrome Desktop (W/M/L), compute the translated strings' width
        // dynamically, clamp the value between a preselected
        // tab_strip_context_menu_(min_width/max_width), and apply the result as the
        // DesiredContentWidth. This ensures that each context menu item is always one line long,
        // and does not wrap to 2 or more lines for long strings.
        int[] contentDimensions =
                ListMenuUtils.computeMenuContentDimensions(
                        adapter, touchTrackingListView, Set.of());
        int minWidthPx =
                context.getResources()
                        .getDimensionPixelSize(R.dimen.tab_strip_context_menu_min_width);
        int maxWidthPx =
                context.getResources()
                        .getDimensionPixelSize(R.dimen.tab_strip_context_menu_max_width);
        int marginPx = context.getResources().getDimensionPixelSize(R.dimen.menu_horizontal_margin);
        int windowWidthPx = context.getResources().getDisplayMetrics().widthPixels;
        int contentWidthPx = contentDimensions[0];
        int popupWidthPx =
                UiUtils.computeMenuWidth(
                        contentWidthPx, minWidthPx, maxWidthPx, marginPx, windowWidthPx);
        // If the content is too wide, clear shortcut hints and re-measure if any were removed.
        if (contentWidthPx > popupWidthPx && ListMenuUtils.clearShortcutHints(adapter)) {
            contentWidthPx =
                    ListMenuUtils.computeMenuContentDimensions(
                            adapter, touchTrackingListView, Set.of())[0];
            popupWidthPx =
                    UiUtils.computeMenuWidth(
                            contentWidthPx, minWidthPx, maxWidthPx, marginPx, windowWidthPx);
        }

        return new AnchoredPopupWindow.Builder(
                        context, decorView, background, () -> contentView, anchorViewRectProvider)
                .setFocusable(true)
                .setOutsideTouchable(true)
                .setDismissOnScreenSizeChange(true)
                .setHorizontalOverlapAnchor(true)
                .setVerticalOverlapAnchor(true)
                .setAllowOverlapCaptionBar(true)
                .setPreferredHorizontalOrientation(HorizontalOrientation.LAYOUT_DIRECTION)
                .setMaxWidth(maxWidthPx)
                .setDesiredContentWidth(popupWidthPx)
                .setAllowNonTouchableSize(true)
                .setElevation(
                        contentView
                                .getResources()
                                .getDimension(R.dimen.tab_overflow_menu_elevation))
                .setAnimateFromAnchor(true)
                .build();
    }
}
