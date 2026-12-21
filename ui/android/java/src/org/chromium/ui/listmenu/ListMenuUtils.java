// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.listmenu;

import static org.chromium.ui.listmenu.ListMenuItemProperties.CLICK_LISTENER;
import static org.chromium.ui.listmenu.ListMenuItemProperties.ENABLED;
import static org.chromium.ui.listmenu.ListMenuItemProperties.HOVER_LISTENER;
import static org.chromium.ui.listmenu.ListMenuItemProperties.IS_HIGHLIGHTED;
import static org.chromium.ui.listmenu.ListMenuItemProperties.KEY_LISTENER;
import static org.chromium.ui.listmenu.ListMenuItemProperties.SHORTCUT_TEXT;
import static org.chromium.ui.listmenu.ListMenuItemProperties.TITLE;
import static org.chromium.ui.listmenu.ListMenuItemProperties.TITLE_ID;
import static org.chromium.ui.listmenu.ListMenuSubmenuItemProperties.IS_EXPANDED;
import static org.chromium.ui.listmenu.ListMenuSubmenuItemProperties.SUBMENU_PROVIDER;

import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Rect;
import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.view.View;
import android.view.View.MeasureSpec;
import android.view.ViewGroup;
import android.widget.AbsListView;
import android.widget.CompoundButton;
import android.widget.ImageView;
import android.widget.ListAdapter;
import android.widget.ListView;

import androidx.annotation.AttrRes;
import androidx.annotation.ColorRes;
import androidx.core.widget.CompoundButtonCompat;
import androidx.core.widget.ImageViewCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.R;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuController.SubmenuHeaderFactory;
import org.chromium.ui.hierarchicalmenu.HierarchicalMenuKeyProvider;
import org.chromium.ui.hierarchicalmenu.MenuItemWithSubmenuView;
import org.chromium.ui.modelutil.LayoutViewBuilder;
import org.chromium.ui.modelutil.MVCListAdapter.ListItem;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.ModelListAdapter;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableIntPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor.ViewBinder;
import org.chromium.ui.util.AttrUtils;

import java.util.Collection;
import java.util.List;
import java.util.Set;
import java.util.function.Supplier;

@NullMarked
public class ListMenuUtils {
    /**
     * Creates and configures a {@link ModelListAdapter} for the context menu.
     *
     * <p>This adapter handles different {@link ListItemType}s for context menu items, dividers, and
     * headers, and provides custom logic for determining item enabled status and retrieving item
     * IDs.
     *
     * @param listItems The {@link ModelList} containing the items to be displayed in the menu.
     * @return A configured {@link ModelListAdapter} ready to be set on the {@link ListView}.
     */
    public static ModelListAdapter createAdapter(ModelList listItems) {
        return createAdapter(listItems, Set.of(), /* delegate= */ null);
    }

    /**
     * Creates and configures a {@link ModelListAdapter} for the context menu.
     *
     * <p>This adapter handles different {@link ListItemType}s for context menu items, dividers, and
     * headers, and provides custom logic for determining item enabled status and retrieving item
     * IDs.
     *
     * @param listItems The {@link ModelList} containing the items to be displayed in the menu.
     * @param disabledTypes Additional integer types which should not be enabled in the adapter.
     * @param delegate The {@link ListMenu.Delegate} used to handle menu clicks. If not provided,
     *     the item's CLICK_LISTENER or listMenu's onMenuItemSelected method will be used.
     * @return A configured {@link ModelListAdapter} ready to be set on the {@link ListView}.
     */
    public static ListMenuItemAdapter createAdapter(
            ModelList listItems,
            Collection<Integer> disabledTypes,
            ListMenu.@Nullable Delegate delegate) {
        return createAdapter(listItems, disabledTypes, delegate, ListMenuItemViewBinder::binder);
    }

    /**
     * Creates and configures a {@link ModelListAdapter} for the context menu with a custom {@link
     * ViewBinder} for {@link ListItemType#MENU_ITEM}.
     *
     * @param listItems The {@link ModelList} containing the items to be displayed in the menu.
     * @param disabledTypes Additional integer types which should not be enabled in the adapter.
     * @param delegate The {@link ListMenu.Delegate} used to handle menu clicks. If not provided,
     *     the item's CLICK_LISTENER or listMenu's onMenuItemSelected method will be used.
     * @param menuItemViewBinder The {@link ViewBinder} to use for {@link ListItemType#MENU_ITEM}.
     * @return A configured {@link ModelListAdapter} ready to be set on the {@link ListView}.
     */
    public static ListMenuItemAdapter createAdapter(
            ModelList listItems,
            Collection<Integer> disabledTypes,
            ListMenu.@Nullable Delegate delegate,
            ViewBinder<PropertyModel, View, PropertyKey> menuItemViewBinder) {
        ListMenuItemAdapter adapter = new ListMenuItemAdapter(listItems, disabledTypes, delegate);

        adapter.registerType(
                ListItemType.DIVIDER,
                new LayoutViewBuilder<>(R.layout.list_section_divider),
                ListSectionDividerViewBinder::bind);
        adapter.registerType(
                ListItemType.MENU_ITEM,
                new LayoutViewBuilder<>(R.layout.list_menu_item),
                menuItemViewBinder);
        adapter.registerType(
                ListItemType.MENU_ITEM_WITH_CHECKBOX,
                new LayoutViewBuilder<>(R.layout.list_menu_checkbox),
                ListMenuItemWithCheckboxViewBinder::bind);
        adapter.registerType(
                ListItemType.MENU_ITEM_WITH_RADIO_BUTTON,
                new LayoutViewBuilder<>(R.layout.list_menu_radio_button),
                ListMenuItemWithRadioButtonViewBinder::bind);
        adapter.registerType(
                ListItemType.MENU_ITEM_WITH_SUBMENU,
                new LayoutViewBuilder<>(R.layout.list_menu_submenu_parent_row),
                ListMenuItemWithSubmenuViewBinder::bind);
        adapter.registerType(
                ListItemType.SUBMENU_HEADER,
                new LayoutViewBuilder<>(R.layout.list_menu_submenu_header),
                ListMenuSubmenuHeaderViewBinder::bind);

        return adapter;
    }

    /** Returns whether {@code item} has a click listener. */
    public static boolean hasClickListener(ListItem item) {
        return item.model != null
                && item.model.containsKey(CLICK_LISTENER)
                && item.model.get(CLICK_LISTENER) != null;
    }

    /**
     * Calculates the Rect of a given View in the coordinate space of a root View. This is useful
     * when you need to position a UI element (like a popup) relative to a specific view, but need
     * the coordinates to be based on the root view's visible area, which accounts for when the
     * window is not placed in the origin of the screen.
     *
     * @param view The View whose position and size are to be calculated.
     * @return A new {@link Rect} containing the coordinates and dimensions of the {@code view}
     *     relative to the visible frame of the {@code rootView}.
     */
    public static Rect getViewRectRelativeToItsRootView(View view) {
        Rect rootViewRect = new Rect();
        view.getRootView().getWindowVisibleDisplayFrame(rootViewRect);
        int[] viewCoordinates = new int[2];
        view.getLocationOnScreen(viewCoordinates);

        int left = viewCoordinates[0] - rootViewRect.left;
        int top = viewCoordinates[1] - rootViewRect.top;

        return new Rect(left, top, left + view.getWidth(), top + view.getHeight());
    }

    /**
     * Clips the content view to a rounded outline defined by a theme attribute.
     *
     * @param contentView The view to be clipped.
     * @param cornerRadiusAttr The attribute ID (e.g., R.attr.popupBgCornerRadius) defining the
     *     radius.
     */
    public static void clipContentViewOutline(View contentView, @AttrRes int cornerRadiusAttr) {
        GradientDrawable outlineDrawable = new GradientDrawable();
        outlineDrawable.setShape(GradientDrawable.RECTANGLE);
        outlineDrawable.setCornerRadius(
                AttrUtils.getDimensionPixelSize(contentView.getContext(), cornerRadiusAttr));
        contentView.setBackground(outlineDrawable);
        contentView.setClipToOutline(true);
    }

    /**
     * Creates an instance of {@link HierarchicalMenuController} for {@link ListMenu}.
     *
     * @param <T> The type of the popup window managed by the controller's {@link FlyoutHandler}.
     * @param context The {@link Context} for the controller to use.
     * @return A new {@link HierarchicalMenuController} instance.
     */
    public static <T> HierarchicalMenuController<T> createHierarchicalMenuController(
            Context context) {
        HierarchicalMenuKeyProvider keyProvider = new ListMenuUtils.ListMenuKeyProvider();
        SubmenuHeaderFactory headerFactory =
                (clickedItem, backRunnable) -> {
                    PropertyModel.Builder builder =
                            new PropertyModel.Builder(ListMenuSubmenuItemProperties.ALL_KEYS);
                    HierarchicalMenuController.populateDefaultHeaderProperties(
                            builder,
                            keyProvider,
                            clickedItem.model.get(ListMenuItemProperties.TITLE),
                            backRunnable);

                    if (clickedItem.model.containsKey(ListMenuItemProperties.TEXT_APPEARANCE_ID)) {
                        builder.with(
                                ListMenuItemProperties.TEXT_APPEARANCE_ID,
                                clickedItem.model.get(ListMenuItemProperties.TEXT_APPEARANCE_ID));
                    }
                    if (clickedItem.model.containsKey(
                            ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID)) {
                        builder.with(
                                ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID,
                                clickedItem.model.get(
                                        ListMenuItemProperties.ICON_TINT_COLOR_STATE_LIST_ID));
                    }

                    return new ListItem(ListItemType.SUBMENU_HEADER, builder.build());
                };
        return new HierarchicalMenuController<>(context, keyProvider, headerFactory);
    }

    public static class ListMenuKeyProvider implements HierarchicalMenuKeyProvider {
        @Override
        public WritableObjectPropertyKey<View.@Nullable OnClickListener> getClickListenerKey() {
            return CLICK_LISTENER;
        }

        @Override
        public WritableBooleanPropertyKey getEnabledKey() {
            return ENABLED;
        }

        @Override
        public WritableObjectPropertyKey<View.@Nullable OnHoverListener> getHoverListenerKey() {
            return HOVER_LISTENER;
        }

        @Override
        public WritableObjectPropertyKey<CharSequence> getTitleKey() {
            return TITLE;
        }

        @Override
        public WritableIntPropertyKey getTitleIdKey() {
            return TITLE_ID;
        }

        @Override
        public WritableObjectPropertyKey<View.OnKeyListener> getKeyListenerKey() {
            return KEY_LISTENER;
        }

        @Override
        public WritableObjectPropertyKey<Supplier<List<ListItem>>> getSubmenuProviderKey() {
            return SUBMENU_PROVIDER;
        }

        @Override
        public WritableBooleanPropertyKey getIsHighlightedKey() {
            return IS_HIGHLIGHTED;
        }

        @Override
        public WritableBooleanPropertyKey getIsExpandedKey() {
            return IS_EXPANDED;
        }
    }

    /**
     * Iterates through the view hierarchy and applies the specified tint to all ImageViews.
     *
     * @param view The root view to start the iteration from.
     * @param tintList The tint color state list to apply.
     */
    public static void applyTintToAllIcons(View view, @Nullable ColorStateList tintList) {
        if (view instanceof ImageView imageView) {
            // General icons and submenu arrows are usually ImageViews.
            ImageViewCompat.setImageTintList(imageView, tintList);
        } else if (view instanceof CompoundButton compoundButton) {
            // Checkboxes and radio buttons are CompoundButtons.
            CompoundButtonCompat.setButtonTintList(compoundButton, tintList);
        } else if (view instanceof ViewGroup viewGroup) {
            for (int i = 0; i < viewGroup.getChildCount(); i++) {
                applyTintToAllIcons(viewGroup.getChildAt(i), tintList);
            }
        }
    }

    /**
     * Resolves the color resource ID to a ColorStateList and applies it to all icons in the view.
     *
     * @param view The root view.
     * @param colorResId The color resource ID.
     */
    public static void applyTintToAllIcons(View view, @ColorRes int colorResId) {
        ColorStateList tintList =
                colorResId != Resources.ID_NULL
                        ? view.getContext().getColorStateList(colorResId)
                        : null;
        applyTintToAllIcons(view, tintList);
    }

    /**
     * Computes the content width and total height of a menu's {@link ListAdapter}, sizing menus
     * that display keyboard shortcut hints so hints start after the longest label row ({@code
     * longest label + gap + longest shortcut hint}).
     *
     * <p>When no item in the menu has a visible {@code R.id.menu_item_shortcut} view, returns the
     * maximum single-row width.
     *
     * <p>WARNING: do not call this on a {@link ListAdapter} with more than a handful of items, as
     * it measures every single item.
     *
     * @param adapter The adapter for the menu list.
     * @param parentView The parent view for the list, or {@code null}.
     * @param excludedTypesForWidth Set of item view types to exclude from width calculation.
     * @return An int array with content width at index 0 and total height at index 1.
     */
    public static int[] computeMenuContentDimensions(
            ListAdapter adapter,
            @Nullable ViewGroup parentView,
            Set<Integer> excludedTypesForWidth) {
        final int widthMeasureSpec = MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED);
        final int heightMeasureSpec = MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED);
        AbsListView.LayoutParams params =
                new AbsListView.LayoutParams(
                        AbsListView.LayoutParams.WRAP_CONTENT,
                        AbsListView.LayoutParams.WRAP_CONTENT);

        int maxRowWidth = 0;
        int maxLabelAreaWidth = 0;
        int maxShortcutWidth = 0;
        int totalHeight = 0;
        View[] itemViews = new View[adapter.getViewTypeCount()];
        for (int i = 0; i < adapter.getCount(); ++i) {
            View itemView;
            int type = adapter.getItemViewType(i);
            if (type < 0) {
                itemView = adapter.getView(i, null, parentView);
            } else {
                itemViews[type] = adapter.getView(i, itemViews[type], parentView);
                itemView = itemViews[type];
            }

            itemView.setLayoutParams(params);
            itemView.measure(widthMeasureSpec, heightMeasureSpec);
            if (!excludedTypesForWidth.contains(type)) {
                int rowWidth = itemView.getMeasuredWidth();
                maxRowWidth = Math.max(maxRowWidth, rowWidth);

                View shortcutView = itemView.findViewById(R.id.menu_item_shortcut);
                if (shortcutView != null && shortcutView.getParent() == itemView) {
                    int shortcutWidth = getMeasuredWidthWithMargins(shortcutView);
                    // Exclude trailing icons from label width so they don't inflate the gap before
                    // shortcuts. custom_view_menu_item.xml's R.id.trailing_icon is intentionally
                    // unhandled because it is defined in chrome/ (inaccessible from ui/) and only
                    // appears on policy-forced "New tab" / "New window" rows, which are narrower
                    // than other AppMenu rows and don't affect menu width.
                    int endIconWidth =
                            getMeasuredWidthWithMargins(
                                    itemView.findViewById(R.id.menu_item_end_icon));
                    // Also exclude R.id.menu_item_icon when placed after R.id.menu_item_text (e.g.
                    // menu_item.xml).
                    if (itemView instanceof ViewGroup row) {
                        View iconView = row.findViewById(R.id.menu_item_icon);
                        View textView = row.findViewById(R.id.menu_item_text);
                        int textIndex = textView == null ? -1 : row.indexOfChild(textView);
                        if (textIndex >= 0 && row.indexOfChild(iconView) > textIndex) {
                            endIconWidth += getMeasuredWidthWithMargins(iconView);
                        }
                    }
                    maxLabelAreaWidth =
                            Math.max(maxLabelAreaWidth, rowWidth - shortcutWidth - endIconWidth);
                    if (shortcutView.getVisibility() == View.VISIBLE) {
                        maxShortcutWidth = Math.max(maxShortcutWidth, shortcutWidth);
                    }
                } else if (itemView instanceof MenuItemWithSubmenuView) {
                    int arrowWidth =
                            getMeasuredWidthWithMargins(itemView.findViewById(R.id.submenu_arrow));
                    maxLabelAreaWidth = Math.max(maxLabelAreaWidth, rowWidth - arrowWidth);
                }
            }
            totalHeight += itemView.getMeasuredHeight();
        }

        int contentWidth =
                maxShortcutWidth > 0
                        ? Math.max(maxRowWidth, maxLabelAreaWidth + maxShortcutWidth)
                        : maxRowWidth;
        return new int[] {contentWidth, totalHeight};
    }

    /**
     * Clears {@link ListMenuItemProperties#SHORTCUT_TEXT} on all {@link ListItem}s in {@code
     * adapter} that have a non-empty shortcut hint.
     *
     * @param adapter The adapter whose items should have shortcut hints cleared.
     * @return Whether at least one item's shortcut hint was cleared.
     */
    public static boolean clearShortcutHints(ListAdapter adapter) {
        boolean cleared = false;
        for (int i = 0; i < adapter.getCount(); i++) {
            if (adapter.getItem(i) instanceof ListItem listItem) {
                cleared |= clearShortcutHint(listItem.model);
            }
        }
        return cleared;
    }

    /**
     * Clears {@link ListMenuItemProperties#SHORTCUT_TEXT} on all {@link ListItem}s in {@code items}
     * that have a non-empty shortcut hint.
     *
     * @param items The items whose shortcut hints should be cleared.
     * @return Whether at least one item's shortcut hint was cleared.
     */
    public static boolean clearShortcutHints(Iterable<ListItem> items) {
        boolean cleared = false;
        for (ListItem item : items) {
            cleared |= clearShortcutHint(item.model);
        }
        return cleared;
    }

    private static boolean clearShortcutHint(@Nullable PropertyModel model) {
        if (model != null
                && model.containsKey(SHORTCUT_TEXT)
                && !TextUtils.isEmpty(model.get(SHORTCUT_TEXT))) {
            model.set(SHORTCUT_TEXT, null);
            return true;
        }
        return false;
    }

    private static int getMeasuredWidthWithMargins(@Nullable View view) {
        if (view == null || view.getVisibility() == View.GONE) return 0;
        int width = view.getMeasuredWidth();
        if (view.getLayoutParams() instanceof ViewGroup.MarginLayoutParams lp) {
            width += lp.getMarginStart() + lp.getMarginEnd();
        }
        return width;
    }
}
