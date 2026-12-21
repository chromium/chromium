// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.multiwindow.UiUtils.getItemTitle;
import static org.chromium.ui.listmenu.ListMenuItemProperties.IS_IPH_HIGHLIGHTED;
import static org.chromium.ui.listmenu.ListMenuItemProperties.MENU_ITEM_ID;

import android.app.Activity;
import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Rect;
import android.graphics.drawable.Drawable;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ListAdapter;
import android.widget.ListView;

import androidx.annotation.DimenRes;
import androidx.annotation.DrawableRes;
import androidx.annotation.IdRes;
import androidx.annotation.LayoutRes;
import androidx.annotation.PluralsRes;
import androidx.annotation.StyleRes;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.content.res.AppCompatResources;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.RequiresNonNull;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.InstanceInfo;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.PersistedInstanceType;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestrator;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.ListItemBuilder;
import org.chromium.components.browser_ui.widget.highlight.ViewHighlighter;
import org.chromium.components.browser_ui.widget.list_view.ListViewTouchTracker;
import org.chromium.components.collaboration.CollaborationService;
import org.chromium.components.data_sharing.member_role.MemberRole;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.ui.UiUtils;
import org.chromium.ui.hierarchicalmenu.FlyoutController;
import org.chromium.ui.hierarchicalmenu.FlyoutController.FlyoutHandler;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController;
import org.chromium.ui.listmenu.ListMenuUtils;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.widget.AnchoredPopupWindow;
import org.chromium.ui.widget.AnchoredPopupWindow.HorizontalOrientation;
import org.chromium.ui.widget.RectProvider;
import org.chromium.ui.widget.ViewRectProvider;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;
import java.util.function.Supplier;

/**
 * A coordinator for the overflow menu for tabs and tab groups. This applies to both the
 * TabGridDialog toolbar and tab group cards on GTS. It is responsible for creating a list of menu
 * items, setting up the menu, and displaying the menu.
 *
 * @param <T> The type of the ID of the overflow menu's origin. For individual tabs, this is a tab
 *     ID. For tab groups, it's the tab group ID.
 */
@NullMarked
public abstract class TabOverflowMenuCoordinator<T>
        implements FlyoutHandler<TabOverflowMenuHolder<T>> {

    /**
     * Helper interface for handling menu item clicks.
     *
     * @param <T> The type of the ID of the overflow menu's origin. For individual tabs, this is a
     *     tab ID. For tab groups, it's the tab group ID.
     */
    @FunctionalInterface
    public interface OnItemClickedCallback<T> {
        void onClick(
                @IdRes int menuId,
                T id,
                @Nullable String collaborationId,
                @Nullable ListViewTouchTracker listViewTouchTracker);
    }

    protected final CollaborationService mCollaborationService;
    protected final @Nullable MultiInstanceManager mMultiInstanceManager;
    protected final MultiInstanceOrchestrator mMultiInstanceOrchestrator;
    protected @Nullable TabGroupSyncService mTabGroupSyncService;

    private final Activity mActivity;
    private final @LayoutRes int mMenuLayout;
    private final @LayoutRes int mFlyoutMenuLayout;
    private final OnItemClickedCallback<T> mOnItemClickedCallback;
    private final @Nullable Supplier<TabModel> mTabModelSupplier;
    private final HierarchicalMenuController<TabOverflowMenuHolder<T>> mHierarchicalMenuController;

    private boolean mIsIncognito;
    private @Nullable String mCollaborationId;
    private @Nullable T mId;
    private @Nullable TabOverflowMenuHolder<T> mMenuHolder;
    private int mMenuMaxWidth;

    /**
     * @param menuLayout The menu layout to use.
     * @param flyoutMenuLayout The menu layout for flyout popups to use.
     * @param onItemClickedCallback A callback for listening to clicks.
     * @param tabModelSupplier The supplier of the tab model, or null if the menu never reads it.
     * @param multiInstanceManager The {@link MultiInstanceManager}.
     * @param tabGroupSyncService Used to checking if a group is shared or synced.
     * @param collaborationService Used for checking the user is the owner of a group.
     * @param activity The {@link Activity} that the coordinator resides in.
     */
    protected TabOverflowMenuCoordinator(
            @LayoutRes int menuLayout,
            @LayoutRes int flyoutMenuLayout,
            OnItemClickedCallback<T> onItemClickedCallback,
            @Nullable Supplier<TabModel> tabModelSupplier,
            @Nullable MultiInstanceManager multiInstanceManager,
            @Nullable TabGroupSyncService tabGroupSyncService,
            CollaborationService collaborationService,
            Activity activity) {
        mMenuLayout = menuLayout;
        mFlyoutMenuLayout = flyoutMenuLayout;
        mOnItemClickedCallback = onItemClickedCallback;
        mTabModelSupplier = tabModelSupplier;
        mMultiInstanceManager = multiInstanceManager;
        mMultiInstanceOrchestrator = MultiInstanceOrchestratorFactory.getInstance();
        mTabGroupSyncService = tabGroupSyncService;
        assert collaborationService != null;
        mCollaborationService = collaborationService;
        mActivity = activity;
        mHierarchicalMenuController = ListMenuUtils.createHierarchicalMenuController(activity);
    }

    /**
     * Implemented in {@code TabGroupContextMenuCoordinator} to initialize the custom view for the
     * tab group context menu. This method inflates necessary components, including the color picker
     * and group title text.
     *
     * @param contentView The root view of the content where the custom view will be initialized.
     * @param isIncognito Whether the current tab model is incognito or not.
     */
    protected void buildCustomView(View contentView, boolean isIncognito) {}

    /**
     * Concrete class required to define what the ModelList for the menu contains.
     *
     * @param itemList The {@link ModelList} to populate.
     * @param id The ID of the tab or tab group originator.
     */
    protected abstract void buildMenuActionItems(ModelList itemList, T id);

    /**
     * Concrete class required to define what to add for collaborations.
     *
     * @param itemList The {@link ModelList} to populate.
     * @param memberRole The role of the current user in the group.
     */
    protected void buildCollaborationMenuItems(ModelList itemList, @MemberRole int memberRole) {}

    /**
     * Calculates the desired content dimensions (width at index 0, height at index 1) for the menu.
     * Can be overridden by subclasses with custom views to include non-list components in the width
     * calculation.
     *
     * @param adapter The adapter for the list view.
     * @param listView The list view containing menu items.
     * @return An int array containing width at index 0 and height at index 1 in pixels.
     */
    protected int[] getDesiredContentDimensions(ListAdapter adapter, ListView listView) {
        return computeMenuDimensions(adapter, listView, mMenuMaxWidth, /* minItemWidthPx= */ 0);
    }

    /**
     * Computes menu content dimensions constrained by {@code maxWidthPx} and window width, ensuring
     * width is at least {@code minItemWidthPx}. If list items overflow the available width, clears
     * shortcut hints on {@code adapter} and re-measures.
     */
    protected int[] computeMenuDimensions(
            ListAdapter adapter, ListView listView, int maxWidthPx, int minItemWidthPx) {
        int minWidthPx = mActivity.getResources().getDimensionPixelSize(R.dimen.menu_width_min);
        int marginPx =
                mActivity.getResources().getDimensionPixelSize(R.dimen.menu_horizontal_margin);
        int windowWidthPx = mActivity.getResources().getDisplayMetrics().widthPixels;
        int lateralPaddingPx = listView.getPaddingLeft() + listView.getPaddingRight();
        int[] contentDimensions =
                ListMenuUtils.computeMenuContentDimensions(adapter, listView, Set.of());
        int widthPx =
                UiUtils.computeMenuWidth(
                        Math.max(minItemWidthPx, contentDimensions[0]) + lateralPaddingPx,
                        minWidthPx,
                        maxWidthPx,
                        marginPx,
                        windowWidthPx);
        if (contentDimensions[0] + lateralPaddingPx > widthPx
                && ListMenuUtils.clearShortcutHints(adapter)) {
            contentDimensions =
                    ListMenuUtils.computeMenuContentDimensions(adapter, listView, Set.of());
            widthPx =
                    UiUtils.computeMenuWidth(
                            Math.max(minItemWidthPx, contentDimensions[0]) + lateralPaddingPx,
                            minWidthPx,
                            maxWidthPx,
                            marginPx,
                            windowWidthPx);
        }
        return new int[] {widthPx, contentDimensions[1]};
    }

    /**
     * A function to run after the menu is created but before it is shown, to make any adjustments.
     */
    protected void afterCreate() {
        if (mMenuHolder != null) {
            ListView listView = mMenuHolder.getListView();
            ListAdapter adapter = listView.getAdapter();
            if (adapter != null) {
                int[] dimensions = getDesiredContentDimensions(adapter, listView);
                mMenuHolder.setDesiredContentWidth(dimensions[0]);
            }
        }
    }

    /**
     * Concrete class required to get a specific menu width for the menu pop up window.
     *
     * @param anchorViewWidthPx The width of the anchor view, in px.
     * @return The desired width of the popup, in px.
     */
    protected abstract int getMenuWidth(int anchorViewWidthPx);

    /** Returns the collaborationId relevant for the object with ID {@code id} */
    protected abstract @Nullable String getCollaborationIdOrNull(T id);

    /** Returns menu background drawable. */
    public static Drawable getMenuBackground(Context context, boolean isIncognito) {
        // LINT.IfChange
        final @DrawableRes int bgDrawableId =
                isIncognito ? R.drawable.menu_bg_tinted_on_dark_bg : R.drawable.menu_bg_tinted;

        if (!isIncognito) {
            ColorStateList menuBgColor =
                    ColorStateList.valueOf(SemanticColorUtils.getMenuBgColor(context));
            return UiUtils.getTintedDrawable(context, bgDrawableId, menuBgColor);
        }
        return AppCompatResources.getDrawable(context, bgDrawableId);
        // Lint.ThenChange cannot handle multiline comments.
        // LINT.ThenChange(//components/browser_ui/widget/android/java/res/values/dimens.xml|//components/browser_ui/widget/android/java/res/values-night/dimens.xml)
    }

    /**
     * Offsets the popup anchor {@link Rect} to account for the menu background shadow padding.
     *
     * @param context The {@link Context} used to load resources and background drawable.
     * @param isIncognito Whether the menu is shown in incognito mode.
     * @param rect The anchor {@link Rect} to offset in-place.
     */
    public static void offsetPopupRect(Context context, boolean isIncognito, Rect rect) {
        if (isIncognito) return;
        Resources resources = context.getResources();
        rect.offset(0, -resources.getDimensionPixelSize(R.dimen.popup_menu_shadow_length));
        Drawable menuBackground = getMenuBackground(context, isIncognito);
        Rect padding = new Rect();
        menuBackground.getPadding(padding);
        // Subtract off the horizontal padding (for dark mode).
        rect.right -= (padding.left + padding.right);
        // Make up for padding lost above and then additionally add in the shadow padding so the
        // content will be the correct width.
        rect.right += resources.getDimensionPixelSize(R.dimen.popup_menu_shadow_length) * 4;
    }

    /**
     * See {@link #createAndShowMenu(RectProvider, Object, boolean, boolean, int, int, Activity)}}
     */
    protected void createAndShowMenu(View anchorView, T id, Activity activity) {
        createAndShowMenu(
                new ViewRectProvider(anchorView),
                id,
                /* horizontalOverlapAnchor= */ true,
                /* verticalOverlapAnchor= */ true,
                R.style.EndIconMenuAnim,
                HorizontalOrientation.MAX_AVAILABLE_SPACE,
                activity);
    }

    /**
     * See {@link #createAndShowMenu(RectProvider, Object, boolean, boolean, int, int, Activity,
     * boolean)}.
     *
     * <p>This overload acquires the incognito status from the tab model supplier provided to this
     * class.
     */
    protected void createAndShowMenu(
            RectProvider anchorViewRectProvider,
            T id,
            boolean horizontalOverlapAnchor,
            boolean verticalOverlapAnchor,
            @StyleRes int animStyle,
            @HorizontalOrientation int horizontalOrientation,
            Activity activity) {
        createAndShowMenu(
                anchorViewRectProvider,
                id,
                horizontalOverlapAnchor,
                verticalOverlapAnchor,
                animStyle,
                horizontalOrientation,
                activity,
                /* isIncognito= */ getTabModel().isIncognitoBranded());
    }

    /**
     * Creates a menu view and renders it within an {@link AnchoredPopupWindow}
     *
     * @param anchorViewRectProvider Rect provider for view to anchor the menu.
     * @param id ID of the object the menu needs to be shown for.
     * @param horizontalOverlapAnchor If true, horizontally overlaps menu with the anchor view.
     * @param verticalOverlapAnchor If true, vertically overlaps menu with the anchor view.
     * @param animStyle Animation style to apply for menu show/hide.
     * @param horizontalOrientation {@link HorizontalOrientation} to use for the menu position.
     * @param activity Activity to get resources and decorView for menu.
     * @param isIncognito Whether to theme the overflow menu with incognito colors.
     */
    protected void createAndShowMenu(
            RectProvider anchorViewRectProvider,
            T id,
            boolean horizontalOverlapAnchor,
            boolean verticalOverlapAnchor,
            @StyleRes int animStyle,
            @HorizontalOrientation int horizontalOrientation,
            Activity activity,
            boolean isIncognito) {

        View contentView =
                buildMenuView(
                        anchorViewRectProvider,
                        id,
                        horizontalOverlapAnchor,
                        verticalOverlapAnchor,
                        animStyle,
                        horizontalOrientation,
                        activity,
                        isIncognito);

        ModelList modelList = assumeNonNull(mMenuHolder).getModelList();

        modelList.addObserver(
                mHierarchicalMenuController
                .new AccessibilityListObserver(
                        contentView,
                        /* headerView= */ null,
                        contentView.findViewById(R.id.tab_group_action_menu_list),
                        /* headerModelList= */ null,
                        modelList));

        mMenuHolder.show();

        mHierarchicalMenuController.setupFlyoutController(
                /* flyoutHandler= */ this,
                mMenuHolder,
                mMenuHolder::setOnScrollChangeListener,
                /* drillDownOverrideValue= */ null);
        mHierarchicalMenuController.setupBackPressBehaviorForPopupWindow(
                contentView, this::dismiss);
    }

    /** Builds and initializes the menu view and its holder without showing the popup window. */
    @VisibleForTesting
    protected View buildMenuView(
            RectProvider anchorViewRectProvider,
            T id,
            boolean horizontalOverlapAnchor,
            boolean verticalOverlapAnchor,
            @StyleRes int animStyle,
            @HorizontalOrientation int horizontalOrientation,
            Activity activity,
            boolean isIncognito) {
        mCollaborationId = getCollaborationIdOrNull(id);
        mIsIncognito = isIncognito;
        mId = id;

        // Initialize the model before creating the adapter so that
        // ListMenuItemAdapter#areAllItemsEnabled returns the correct result instead of receiving an
        // empty model list.
        // If the model list is empty, then areAllItemsEnabled will return true and will not be
        // updated after items are added. Then, keyboard focus will visit all items, including
        // dividers.
        ModelList modelList = new ModelList();
        configureMenuItems(modelList, id);
        // Apply offset from the background.
        if (activity != null) {
            offsetPopupRect(activity, isIncognito, anchorViewRectProvider.getRect());
        }
        mMenuMaxWidth = getMenuWidth(anchorViewRectProvider.getRect().width());
        mMenuHolder =
                new TabOverflowMenuHolder<>(
                        anchorViewRectProvider,
                        horizontalOverlapAnchor,
                        verticalOverlapAnchor,
                        animStyle,
                        horizontalOrientation,
                        mMenuLayout,
                        getMenuBackground(activity, mIsIncognito),
                        modelList,
                        mOnItemClickedCallback,
                        id,
                        mCollaborationId,
                        mMenuMaxWidth,
                        this::onDismiss,
                        activity,
                        /* isFlyout= */ false);
        buildCustomView(mMenuHolder.getContentView(), isIncognito);
        afterCreate();
        return mMenuHolder.getContentView();
    }

    /**
     * Resizes the menu if the menu holder is available. This is used to adjust the menu size when
     * adding collaboration items for {@code TabGroupContextMenuCoordinator}.
     */
    protected void resizeMenu() {
        FlyoutController<TabOverflowMenuHolder<T>> controller =
                mHierarchicalMenuController.getFlyoutController();
        if (controller != null) {
            controller.getMainPopup().resize();
        }
    }

    /**
     * Dismisses the menu. No-op if the menu holder is {@code null}, and therefore the menu is not
     * already showing.
     */
    public void dismiss() {
        if (mHierarchicalMenuController.getFlyoutController() != null) {
            mHierarchicalMenuController.destroyFlyoutController();
        }
    }

    /** Returns true if the menu is currently showing. */
    public boolean isMenuShowing() {
        FlyoutController<TabOverflowMenuHolder<T>> controller =
                mHierarchicalMenuController.getFlyoutController();
        if (controller == null) {
            return false;
        }

        return controller.getMainPopup().getMenuWindow().isShowing();
    }

    protected void onMenuDismissed() {}

    protected TabModel getTabModel() {
        return assertNonNull(mTabModelSupplier).get();
    }

    /** Returns the DP measure {@code dimenRes}, converted to px. */
    protected int getDimensionPixelSize(@DimenRes int dimenRes) {
        assert mActivity != null : "Activity needs to be non-null to get pixel size";
        return mActivity.getResources().getDimensionPixelSize(dimenRes);
    }

    protected @Nullable TabOverflowMenuHolder<T> getMenuHolder() {
        return mMenuHolder;
    }

    /**
     * Highlights the menu item with the given ID using {@link ViewHighlighter}.
     *
     * @param menuItemId The ID of the menu item to highlight.
     */
    protected void highlightMenuItem(@IdRes int menuItemId) {
        if (mMenuHolder == null) return;
        ModelList modelList = mMenuHolder.getModelList();
        for (ListItem item : modelList) {
            if (item.model.containsKey(MENU_ITEM_ID)
                    && item.model.get(MENU_ITEM_ID) == menuItemId) {
                item.model.set(IS_IPH_HIGHLIGHTED, true);
                return;
            }
        }
    }

    private void onDismiss(TabOverflowMenuHolder<T> menuHolder) {
        if (mMenuHolder == menuHolder) {
            mMenuHolder = null;
        }
        if (mHierarchicalMenuController.getFlyoutController() != null) {
            mHierarchicalMenuController.destroyFlyoutController();
        }

        onMenuDismissed();
    }

    private void configureMenuItems(ModelList modelList, T id) {
        @Nullable String collaborationId = getCollaborationIdOrNull(id);
        boolean hasCollaborationData =
                TabShareUtils.isCollaborationIdValid(collaborationId)
                        && mCollaborationService.getServiceStatus().isAllowedToJoin();
        buildMenuActionItems(modelList, id);
        if (hasCollaborationData) {
            buildCollaborationMenuItems(
                    modelList, mCollaborationService.getCurrentUserRoleForGroup(collaborationId));
        }
        // Set up callbacks for submenu navigation.
        mHierarchicalMenuController.setupCallbacks(
                /* headerModelList= */ null, modelList, this::dismiss);
    }

    public void configureMenuItemsForTesting(ModelList modelList, T id) {
        configureMenuItems(modelList, id);
    }

    public void destroyMenuForTesting() {
        // This is needed because mMenuHolder#destroy is usually called as an onDismissListener.
        // However, in Robolectric tests, the onDismissListener may not be called, so the menu won't
        // be destroyed, and the test will report a lifecycle error.
        FlyoutController<TabOverflowMenuHolder<T>> controller =
                mHierarchicalMenuController.getFlyoutController();
        if (controller == null) {
            // If no FlyoutController was set up (e.g. buildMenuView was called directly in
            // render tests without showing the popup window), destroy the holder directly.
            if (mMenuHolder != null) {
                mMenuHolder.destroy();
                mMenuHolder = null;
            }
        } else {
            controller.destroy();
            controller = null;
        }
    }

    /**
     * Changes the focusability of the menu.
     *
     * @param focusable True if the menu is focusable, false otherwise.
     */
    public void setMenuFocusable(boolean focusable) {
        FlyoutController<TabOverflowMenuHolder<T>> controller =
                mHierarchicalMenuController.getFlyoutController();
        if (controller != null) {
            controller.getMainPopup().getMenuWindow().setFocusable(focusable);
        }
    }

    /**
     * Sets the soft input mode for the popup window.
     *
     * @param mode See {@link android.widget.PopupWindow#setSoftInputMode(int)}.
     */
    protected void setMenuSoftInputMode(int mode) {
        if (mMenuHolder != null) {
            mMenuHolder.setSoftInputMode(mode);
        }
    }

    /** Forces the underlying main menu popup window to update its layout position. */
    protected void updateMenuLayout() {
        FlyoutController<TabOverflowMenuHolder<T>> controller =
                mHierarchicalMenuController.getFlyoutController();
        if (controller != null && controller.getMainPopup() != null) {
            AnchoredPopupWindow menuWindow = controller.getMainPopup().getMenuWindow();
            if (menuWindow != null) {
                menuWindow.onRectChanged();
            }
        }
    }

    public @Nullable AnchoredPopupWindow getMenuWindowForTesting() {
        return mMenuHolder != null ? mMenuHolder.getMenuWindow() : null;
    }

    public @Nullable ModelList getModelListForTesting() {
        FlyoutController<TabOverflowMenuHolder<T>> controller =
                mHierarchicalMenuController.getFlyoutController();
        if (controller == null) {
            return null;
        }

        return controller.getMainPopup().getModelList();
    }

    public @Nullable View getContentViewForTesting() {
        FlyoutController<TabOverflowMenuHolder<T>> controller =
                mHierarchicalMenuController.getFlyoutController();
        if (controller == null) {
            return null;
        }

        return controller.getMainPopup().getContentView();
    }

    /**
     * Create a {@link ListItem} that opens a submenu to choose a window to move to.
     *
     * @param id The identifier of the tab or group to move, of type {@code T}.
     * @param isIncognito Whether we are in incognito mode.
     * @param pluralsRes The pluralizable string resource to move item(s) to another window.
     * @param menuId The menu ID to use when clicking.
     * @param allowMoveToNewWindow Whether the set of tabs can be moved to a new window.
     * @return The {@link ListItem} letting a user choose a window to move to.
     */
    @RequiresNonNull("mMultiInstanceManager")
    protected ListItem createMoveToWindowItem(
            T id,
            boolean isIncognito,
            @PluralsRes int pluralsRes,
            @IdRes int menuId,
            boolean allowMoveToNewWindow) {
        @PersistedInstanceType
        int instanceType = getActiveInstanceTypeForProfileType(getTabModel().isOffTheRecord());
        List<InstanceInfo> activeInstances = mMultiInstanceManager.getInstanceInfo(instanceType);
        if (activeInstances.size() <= 1) {
            return new ListItemBuilder()
                    .withTitle(
                            mActivity
                                    .getResources()
                                    .getQuantityString(pluralsRes, activeInstances.size()))
                    .withMenuId(menuId)
                    .withIsIncognito(isIncognito)
                    .build();
        }
        List<ListItem> submenuItems = new ArrayList<>();
        if (allowMoveToNewWindow) {
            Profile profile = getTabModel().getProfile();
            boolean isIncognitoForced =
                    profile != null && IncognitoUtils.isIncognitoModeForced(profile);
            submenuItems.add(
                    new ListItemBuilder()
                            .withTitleRes(
                                    isIncognitoForced
                                            ? R.string.menu_new_incognito_window
                                            : R.string.menu_new_window)
                            .withStartIconRes(isIncognitoForced ? R.drawable.ic_domain : 0)
                            .withIsIncognito(isIncognito)
                            .withClickListener(_ -> moveToNewWindow(id))
                            .build());
        }
        for (InstanceInfo instanceInfo : activeInstances) {
            if (mMultiInstanceManager.getCurrentInstanceId() == instanceInfo.instanceId) {
                continue;
            }
            String windowDisplayName = getItemTitle(mActivity, instanceInfo);
            submenuItems.add(
                    new ListItemBuilder()
                            .withTitle(windowDisplayName)
                            .withIsIncognito(isIncognito)
                            .withClickListener((_) -> moveToWindow(instanceInfo, id))
                            .build());
        }
        return new ListItemBuilder()
                .withTitle(
                        mActivity.getResources().getQuantityString(pluralsRes, 2) // Any # > 1
                        )
                .withIsIncognito(isIncognito)
                .withSubmenuItems(submenuItems)
                .build();
    }

    /**
     * Runs a move action and cleans up the source window if it becomes empty.
     *
     * @param multiInstanceManager The {@link MultiInstanceManager}.
     * @param moveAction The action to perform the move.
     */
    protected static void moveAndCleanupSource(
            MultiInstanceManager multiInstanceManager, Runnable moveAction) {
        moveAction.run();
        multiInstanceManager.closeChromeWindowIfEmpty(multiInstanceManager.getCurrentInstanceId());
    }

    /** Creates a new window and moves item with ID {@code id} to it. */
    @RequiresNonNull("mMultiInstanceManager")
    protected void moveToNewWindow(T id) {}

    /** Moves item with ID {@code id} to window with instance info {@code instanceInfo}. */
    @RequiresNonNull("mMultiInstanceManager")
    protected void moveToWindow(InstanceInfo instanceInfo, T id) {}

    protected static @PersistedInstanceType int getActiveInstanceTypeForProfileType(
            boolean isOffTheRecord) {
        @PersistedInstanceType int instanceType = PersistedInstanceType.ACTIVE;
        if (IncognitoUtils.shouldOpenIncognitoAsWindow()) {
            instanceType |=
                    isOffTheRecord
                            ? PersistedInstanceType.OFF_THE_RECORD
                            : PersistedInstanceType.REGULAR;
        }
        return instanceType;
    }

    @Override
    public Rect getPopupRect(TabOverflowMenuHolder<T> popupWindow) {
        View contentView = popupWindow.getContentView();

        if (contentView == null) {
            return new Rect();
        }

        return ListMenuUtils.getViewRectRelativeToItsRootView(contentView);
    }

    @Override
    public void dismissPopup(TabOverflowMenuHolder<T> popupWindow) {
        popupWindow.dismiss();
    }

    @Override
    public void setWindowFocus(TabOverflowMenuHolder<T> popupWindow, boolean hasFocus) {
        popupWindow.getMenuWindow().setFocusable(hasFocus);
        ViewGroup contentView = (ViewGroup) popupWindow.getMenuWindow().getContentView();
        if (contentView == null) {
            return;
        }
        contentView.setFocusable(true);

        HierarchicalMenuController.setWindowFocusForFlyoutMenus(contentView, hasFocus);
    }

    @Override
    public TabOverflowMenuHolder<T> createAndShowFlyoutPopup(
            List<ListItem> items,
            View view,
            Runnable dismissRunnable,
            View.OnScrollChangeListener scrollListener) {
        ModelList modelList = new ModelList();
        modelList.addAll(items);

        Rect anchorRect =
                FlyoutController.calculateFlyoutAnchorRect(
                        view, mActivity.getWindow().getDecorView());

        if (!mIsIncognito) {
            anchorRect.offset(
                    0,
                    -mActivity
                            .getResources()
                            .getDimensionPixelSize(R.dimen.popup_menu_shadow_length));
        }

        RectProvider rectProvider = new RectProvider(anchorRect);

        assert mId != null;
        TabOverflowMenuHolder<T> menuHolder =
                new TabOverflowMenuHolder<>(
                        rectProvider,
                        /* horizontalOverlapAnchor= */ false,
                        /* verticalOverlapAnchor= */ true,
                        Resources.ID_NULL,
                        HorizontalOrientation.MAX_AVAILABLE_SPACE,
                        mFlyoutMenuLayout,
                        getMenuBackground(mActivity, mIsIncognito),
                        modelList,
                        mOnItemClickedCallback,
                        mId,
                        mCollaborationId,
                        mActivity
                                .getResources()
                                .getDimensionPixelSize(R.dimen.flyout_menu_max_width),
                        (_) -> dismissRunnable.run(),
                        mActivity,
                        /* isFlyout= */ true);

        menuHolder.setOnScrollChangeListener(scrollListener);
        menuHolder.show();
        return menuHolder;
    }
}
