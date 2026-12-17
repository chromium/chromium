// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management.vertical_tabs;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.InsetDrawable;
import android.text.TextUtils;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;
import androidx.core.view.ViewCompat;
import androidx.core.widget.ImageViewCompat;

import org.chromium.base.DeviceInfo;
import org.chromium.base.Token;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.tab_ui.TabCardThemeUtil;
import org.chromium.chrome.browser.tasks.tab_management.TabActionButtonData;
import org.chromium.chrome.browser.tasks.tab_management.TabActionButtonData.TabActionButtonType;
import org.chromium.chrome.browser.tasks.tab_management.TabActionListener;
import org.chromium.chrome.browser.tasks.tab_management.TabAlertUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabListViewBinderUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabItemHoverController.TabHoverListener;
import org.chromium.chrome.browser.tasks.tab_management.vertical_tabs.VerticalTabListProperties.RailCollapseState;
import org.chromium.chrome.browser.ui.vertical_tabs.VerticalTabUtils;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.util.TextResolver;
import org.chromium.components.browser_ui.util.motion.MotionEventInfo;
import org.chromium.components.tab_groups.TabGroupColorPickerUtils;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.components.tabs.TabAlert;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.util.MotionEventUtils;

/** View binder for the Vertical Tab List item rows. */
@NullMarked
class TabVerticalViewBinder {
    private static final float ROTATION_COLLAPSED = 0f;
    private static final float ROTATION_EXPANDED = 180f;
    @VisibleForTesting static final long CHEVRON_ANIMATION_DURATION_MS = 200L;

    private static boolean isTablet(Context context) {
        return VerticalTabUtils.isTablet(context);
    }

    // ---------------------------------------------------------------------------------------------
    // Public Entry-Point Binders
    // ---------------------------------------------------------------------------------------------

    /**
     * Binds PropertyModel properties of a standard tab item to the row's ViewGroup elements.
     *
     * @param model the model containing the tab properties.
     * @param view the root VerticalTabItemLayout representing the standard tab row item.
     * @param propertyKey the specific property key to bind, or null to bind all properties.
     */
    static void bindTab(PropertyModel model, VerticalTabItemLayout view, PropertyKey propertyKey) {
        bindTabCommonProperties(model, view, propertyKey);

        if (TabProperties.IS_SELECTED == propertyKey
                || TabProperties.IS_MULTI_SELECTED == propertyKey
                || TabProperties.IS_INCOGNITO == propertyKey) {
            updateRegularColors(model, view);
        } else if (TabProperties.TAB_ACTION_BUTTON_DATA == propertyKey) {
            TabListViewBinderUtils.bindActionButton(
                    model, view.getActionButton(), model.get(TabProperties.TAB_ACTION_BUTTON_DATA));
            updateIcons(model, view);
        } else if (TabProperties.TAB_GROUP_ID == propertyKey) {
            updateChildRowPadding(model, view);
        }
    }

    /**
     * Binds PropertyModel properties of a compact, icon-only pinned tab row to the view elements.
     *
     * @param model the model containing the tab properties.
     * @param view the root VerticalTabItemLayout representing the pinned tab row item. It must
     *     already have been switched to pinned display by {@link
     *     VerticalTabItemLayout#configureAsPinnedTab()}, which the view factory that creates pinned
     *     rows does once per view.
     * @param propertyKey the specific property key to bind, or null to bind all properties.
     */
    static void bindPinnedTab(
            PropertyModel model, VerticalTabItemLayout view, @Nullable PropertyKey propertyKey) {
        bindTabCommonProperties(model, view, propertyKey);

        if (TabProperties.IS_PINNED == propertyKey) {
            updateContentDescription(model, view);
        } else if (TabProperties.IS_SELECTED == propertyKey
                || TabProperties.IS_MULTI_SELECTED == propertyKey
                || TabProperties.IS_INCOGNITO == propertyKey) {
            updatePinnedColors(model, view);
        }
    }

    /**
     * Binds properties of a tab group header row item to its ViewGroup elements.
     *
     * @param model the model containing the tab properties.
     * @param view the root ViewGroup representing the tab group header row item.
     * @param propertyKey the specific property key to bind.
     */
    static void bindTabGroupHeader(PropertyModel model, ViewGroup view, PropertyKey propertyKey) {
        bindCommonProperties(model, view, propertyKey);

        if (TabProperties.TAB_GROUP_HEADER_ID == propertyKey) {
            resetRowViewState(view);
            setupTabGroupHeaderHoverListener(model, view);
        } else if (TabProperties.TITLE == propertyKey) {
            updateTitle(R.id.group_title, model, view);
        } else if (TabProperties.TAB_GROUP_CARD_COLOR == propertyKey
                || TabProperties.IS_INCOGNITO == propertyKey) {
            updateGroupHeaderColors(model, view);
        } else if (TabProperties.IS_COLLAPSED == propertyKey) {
            updateChevronRotation(model, view);
            updateContentDescription(model, view);
        } else if (TabProperties.RAIL_COLLAPSE_STATE == propertyKey) {
            int itemHeight = getTabItemHeight(view.getContext());
            updateTabItemSize(model, view, ViewGroup.LayoutParams.MATCH_PARENT, itemHeight);
            updateTitle(R.id.group_title, model, view);
            updateChildRowPadding(model, view);
            updateParentPadding(model, view);
            updateGroupHeaderIcons(model, view, view.isHovered());
        } else if (TabProperties.TAB_ACTION_BUTTON_DATA == propertyKey) {
            View menuButton = view.findViewById(R.id.menu_button);
            if (menuButton != null) {
                TabListViewBinderUtils.bindActionButton(
                        model, menuButton, model.get(TabProperties.TAB_ACTION_BUTTON_DATA));
            }
        } else if (TabProperties.TAB_HOVER_LISTENER == propertyKey) {
            setupTabGroupHeaderHoverListener(model, view);
        }
    }

    // ---------------------------------------------------------------------------------------------
    // Tab Dimension Helpers
    // ---------------------------------------------------------------------------------------------

    static int getTabItemHeight(Context context) {
        return context.getResources()
                .getDimensionPixelSize(
                        isTablet(context)
                                ? R.dimen.vertical_tab_item_height_tablet
                                : R.dimen.vertical_tab_item_height);
    }

    static int getPinnedItemHeight(Context context) {
        return context.getResources()
                .getDimensionPixelSize(
                        isTablet(context)
                                ? R.dimen.vertical_tab_pinned_item_height_tablet
                                : R.dimen.vertical_tab_pinned_item_height);
    }

    static int getPinnedItemMinWidth(Context context) {
        return context.getResources()
                .getDimensionPixelSize(
                        isTablet(context)
                                ? R.dimen.vertical_tab_pinned_item_min_width_tablet
                                : R.dimen.vertical_tab_pinned_item_min_width);
    }

    /** Returns the tab height for the row type. */
    private static int getRowHeight(VerticalTabItemLayout view) {
        Context context = view.getContext();
        return view.isPinned() ? getPinnedItemHeight(context) : getTabItemHeight(context);
    }

    // ---------------------------------------------------------------------------------------------
    // Common Property Binding Helpers
    // ---------------------------------------------------------------------------------------------

    /**
     * Binds property keys shared by every row type, including tab group headers.
     *
     * @param model the model containing the tab properties.
     * @param view the root ViewGroup representing the row item.
     * @param propertyKey the specific property key to bind.
     */
    private static void bindCommonProperties(
            PropertyModel model, ViewGroup view, @Nullable PropertyKey propertyKey) {
        if (TabProperties.TAB_CLICK_LISTENER == propertyKey) {
            setNullableClickListener(model.get(TabProperties.TAB_CLICK_LISTENER), view, model);
        } else if (TabProperties.TAB_LONG_CLICK_LISTENER == propertyKey) {
            TabListViewBinderUtils.setNullableLongClickListener(
                    model.get(TabProperties.TAB_LONG_CLICK_LISTENER), view, model);
        } else if (TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER == propertyKey) {
            updateContentDescription(model, view);
        } else if (TabProperties.ACCESSIBILITY_DELEGATE == propertyKey) {
            view.setAccessibilityDelegate(model.get(TabProperties.ACCESSIBILITY_DELEGATE));
        } else if (TabProperties.ACTION_BUTTON_DESCRIPTION_TEXT_RESOLVER == propertyKey) {
            View button = view.findViewById(R.id.action_button);
            if (button == null) button = view.findViewById(R.id.menu_button);
            if (button != null) {
                TabListViewBinderUtils.updateActionButtonContentDescription(model, button);
            }
        }
    }

    /**
     * Binds property keys shared by the standard and pinned tabs, on top of {@link
     * #bindCommonProperties}.
     *
     * @param model the model containing the tab properties.
     * @param view the root VerticalTabItemLayout representing the tab item.
     * @param propertyKey the specific property key to bind.
     */
    private static void bindTabCommonProperties(
            PropertyModel model, VerticalTabItemLayout view, @Nullable PropertyKey propertyKey) {
        bindCommonProperties(model, view, propertyKey);

        if (TabProperties.TAB_ID == propertyKey) {
            resetRowViewState(view);
            setupTabHoverListener(model, view);
        } else if (TabProperties.TITLE == propertyKey) {
            updateTitle(R.id.tab_title, model, view);
        } else if (TabProperties.FAVICON_FETCHER == propertyKey) {
            updateFaviconImage(model, view);
        } else if (TabProperties.IS_LOADING == propertyKey) {
            updateIcons(model, view);
        } else if (TabProperties.ALERT_STATE == propertyKey) {
            updateTabAlertIndicator(model, view);
            updateIcons(model, view);
            updateContentDescription(model, view);
        } else if (TabProperties.IS_GLIC_ACTIVE == propertyKey) {
            updateGlicIndicatorBar(model, view);
        } else if (TabProperties.TAB_HOVER_LISTENER == propertyKey) {
            setupTabHoverListener(model, view);
        } else if (TabProperties.RAIL_COLLAPSE_STATE == propertyKey) {
            updateTabItemSize(model, view, ViewGroup.LayoutParams.MATCH_PARENT, getRowHeight(view));
            updateChildRowPadding(model, view);
            updateTitle(R.id.tab_title, model, view);
            updateParentPadding(model, view);
            updateIcons(model, view);
        }
    }

    // ---------------------------------------------------------------------------------------------
    // Click Listener Helpers
    // ---------------------------------------------------------------------------------------------

    @SuppressLint("ClickableViewAccessibility")
    private static void setNullableClickListener(
            @Nullable TabActionListener listener, View view, PropertyModel propertyModel) {
        if (listener == null) {
            view.setOnTouchListener(null);
            view.setOnClickListener(null);
        } else {
            // A passive tracker that records the last MotionEvent state but does not consume the
            // touch. This ensures standard Android view ripples and other touch handling remain
            // fully intact.
            final MotionEventInfo[] lastMotion = new MotionEventInfo[1];
            // Capture BUTTON_TERTIARY on ACTION_DOWN because MotionEvent#getButtonState() is
            // cleared on ACTION_UP before OnClickListener fires.
            final boolean[] isTertiaryClick = new boolean[1];
            view.setOnTouchListener(
                    (View _, MotionEvent event) -> {
                        lastMotion[0] = MotionEventInfo.fromMotionEvent(event);
                        int action = event.getActionMasked();
                        if (action == MotionEvent.ACTION_DOWN) {
                            isTertiaryClick[0] =
                                    MotionEventUtils.isTertiaryButton(event.getButtonState());
                        } else if (action == MotionEvent.ACTION_CANCEL) {
                            isTertiaryClick[0] = false;
                        } else if (action == MotionEvent.ACTION_UP) {
                            float x = event.getX();
                            float y = event.getY();
                            if (x < 0 || y < 0 || x > view.getWidth() || y > view.getHeight()) {
                                isTertiaryClick[0] = false;
                            }
                        }
                        return false;
                    });

            view.setOnClickListener(
                    (View _) -> {
                        boolean tertiaryClick = isTertiaryClick[0];
                        isTertiaryClick[0] = false;
                        if (tertiaryClick) {
                            TabActionButtonData data =
                                    propertyModel.get(TabProperties.TAB_ACTION_BUTTON_DATA);
                            if (data != null
                                    && data.type == TabActionButtonType.CLOSE
                                    && data.tabActionListener != null) {
                                data.tabActionListener.run(
                                        view,
                                        propertyModel.get(TabProperties.TAB_ID),
                                        lastMotion[0]);
                            }
                            return;
                        }
                        listener.run(view, propertyModel.get(TabProperties.TAB_ID), lastMotion[0]);
                    });
        }
    }

    // ---------------------------------------------------------------------------------------------
    // Icon Update Helpers.
    // ---------------------------------------------------------------------------------------------

    private static void updateFaviconImage(PropertyModel model, VerticalTabItemLayout view) {
        @Nullable ImageView faviconView = view.findViewById(R.id.tab_favicon);
        if (faviconView == null) return;

        TabListViewBinderUtils.updateFaviconImage(model, faviconView);
        updateIcons(model, view);
    }

    private static void updateIcons(PropertyModel model, VerticalTabItemLayout view) {
        updateIcons(model, view, view.isHovered());
    }

    private static void updateIcons(
            PropertyModel model, VerticalTabItemLayout view, boolean isHovered) {
        boolean isPinned = isPinned(model, view);
        boolean showIconOnly = shouldShowIconOnly(model, view);
        boolean isSelected = model.get(TabProperties.IS_SELECTED);

        View actionButton = view.findViewById(R.id.action_button);
        View alertIndicator = view.findViewById(R.id.alert_indicator_icon);
        View loadingSpinner = view.findViewById(R.id.tab_loading_spinner);
        View faviconView = view.findViewById(R.id.tab_favicon);

        // 1. Resolve independent "wanted" states
        TabActionButtonData actionData = model.get(TabProperties.TAB_ACTION_BUTTON_DATA);
        // Close button is always visible on touch devices, but only visible on select/hover on
        // desktop. Pinned tabs never show a close button.
        boolean actionWanted =
                !isPinned
                        && actionButton != null
                        && actionData != null
                        && (showIconOnly
                                ? (isSelected && (!DeviceInfo.isDesktop() || isHovered))
                                : (!DeviceInfo.isDesktop() || isSelected || isHovered));
        @TabAlert
        int alertState =
                model.containsKey(TabProperties.ALERT_STATE)
                        ? model.get(TabProperties.ALERT_STATE)
                        : TabAlert.NONE;
        boolean alertWanted = alertIndicator != null && alertState != TabAlert.NONE;
        boolean loadingWanted = loadingSpinner != null && model.get(TabProperties.IS_LOADING);
        boolean faviconWanted =
                faviconView != null
                        && model.get(TabProperties.FAVICON_FETCHER) != null
                        && !loadingWanted;

        // 2. Apply priority rules for collapsed state.
        // Priority: Close > Tab Alert (Recording/Sharing > Actor > Audio/PiP) > Loading/Favicon.
        if (showIconOnly) {
            if (actionWanted) {
                alertWanted = false;
                loadingWanted = false;
                faviconWanted = false;
            } else if (alertWanted) {
                loadingWanted = false;
                faviconWanted = false;
            }
        }

        // 3. Apply to views, handle animations/bindings and view constraints
        @ColorInt
        int spinnerColor =
                loadingWanted
                        ? getLoadingSpinnerColor(model, view.getContext())
                        : Color.TRANSPARENT;
        view.updateIconDisplay(
                showIconOnly,
                /* showActionButton= */ actionWanted,
                /* showAlertIndicator= */ alertWanted,
                /* isDynamicActorAlert= */ alertWanted && alertState == TabAlert.ACTOR_ACCESSING,
                /* showLoading= */ loadingWanted,
                spinnerColor,
                /* showFavicon= */ faviconWanted);
    }

    private static @ColorInt int getLoadingSpinnerColor(PropertyModel model, Context context) {
        return isIncognito(model)
                ? context.getColor(R.color.default_icon_color_blue_light)
                : SemanticColorUtils.getDefaultIconColorAccent1(context);
    }

    /** Updates the visibility of the Glic indicator bar on the tab row. */
    private static void updateGlicIndicatorBar(PropertyModel model, View view) {
        View glicIndicatorView = view.findViewById(R.id.ai_indicator);
        if (glicIndicatorView == null) return;

        boolean isGlicActive =
                model.containsKey(TabProperties.IS_GLIC_ACTIVE)
                        && model.get(TabProperties.IS_GLIC_ACTIVE);
        glicIndicatorView.setVisibility(isGlicActive ? View.VISIBLE : View.GONE);
    }

    /**
     * Updates the tab alert indicator icon drawable based on the current alert state of the tab.
     *
     * @param model the model containing the tab properties.
     * @param view the root ViewGroup representing the tab row item.
     */
    private static void updateTabAlertIndicator(PropertyModel model, ViewGroup view) {
        ImageView alertIndicator = view.findViewById(R.id.alert_indicator_icon);
        if (alertIndicator != null) {
            @TabAlert
            int alertState =
                    model.containsKey(TabProperties.ALERT_STATE)
                            ? model.get(TabProperties.ALERT_STATE)
                            : TabAlert.NONE;
            if (alertState != TabAlert.NONE) {
                alertIndicator.setImageResource(TabAlertUtils.getTabAlertDrawable(alertState));
            }
            boolean isDynamicActorAlert = alertState == TabAlert.ACTOR_ACCESSING;
            Resources res = view.getResources();
            int iconSize =
                    res.getDimensionPixelSize(
                            isDynamicActorAlert
                                    ? R.dimen.vertical_tab_item_actuation_icon_size
                                    : R.dimen.vertical_tab_item_icon_size);
            int iconPadding =
                    isDynamicActorAlert
                            ? res.getDimensionPixelSize(
                                    R.dimen.vertical_tab_item_actuation_icon_padding)
                            : 0;
            ViewGroup.LayoutParams params = alertIndicator.getLayoutParams();
            if (params.width != iconSize || params.height != iconSize) {
                params.width = iconSize;
                params.height = iconSize;
                alertIndicator.setLayoutParams(params);
            }
            alertIndicator.setPadding(iconPadding, iconPadding, iconPadding, iconPadding);

            updateTabAlertIndicatorTint(model, view);
        }
    }

    private static void updateTabAlertIndicatorTint(PropertyModel model, ViewGroup view) {
        ImageView alertIndicator = view.findViewById(R.id.alert_indicator_icon);
        if (alertIndicator != null) {
            @TabAlert
            int alertState =
                    model.containsKey(TabProperties.ALERT_STATE)
                            ? model.get(TabProperties.ALERT_STATE)
                            : TabAlert.NONE;
            boolean isIncognito = isIncognito(model);
            boolean isSelected = model.get(TabProperties.IS_SELECTED);
            Context context = view.getContext();

            @ColorInt
            int defaultIconColor =
                    getActionButtonTintList(context, isSelected, isIncognito).getDefaultColor();

            ImageViewCompat.setImageTintList(
                    alertIndicator,
                    ColorStateList.valueOf(
                            TabAlertUtils.getTabAlertTintColor(
                                    context, alertState, defaultIconColor)));
        }
    }

    /**
     * Resets view state that may have been left on a recycled row, e.g. by a drag that collapsed
     * and hid the row, and installs the context click consumer.
     *
     * <p>Only called when a model is (re)bound to the view ({@link TabProperties#TAB_ID} for tabs,
     * {@link TabProperties#TAB_GROUP_HEADER_ID} for group headers), so that regular property
     * updates (e.g. title or loading state changes) do not interfere with in-flight drag or item
     * animations.
     */
    private static void resetRowViewState(View view) {
        if (view.getVisibility() != View.VISIBLE) {
            view.setVisibility(View.VISIBLE);
        }
        if (view.getAlpha() != 1.0f) {
            view.setAlpha(1.0f);
        }
        // TAB_CONTEXT_CLICK_LISTENER is not supported for Vertical Tabs, so it is intentionally
        // not bound. Consume context clicks at the row level so performContextClick() does not
        // bubble up to the parent RecyclerView's context click listener. Tab item right-clicks
        // are handled via the RecyclerView's onInterceptTouchEvent.
        view.setOnContextClickListener(v -> true);
    }

    // Row-Specific Layout Color Binder Helpers

    /**
     * Updates the selected visual/accessibility state, background color tints, website favicon, and
     * alert indicator for both standard and pinned vertical tab rows.
     *
     * <p>Applies the resting background tint from {@link #getRestingBackgroundTint}. If the row is
     * currently hovered, the hover tint is re-applied on top so it survives selection changes.
     *
     * @param model the model containing the tab properties.
     * @param view the root ViewGroup representing the tab row item.
     */
    private static void updateSelectionAndBackground(
            PropertyModel model, VerticalTabItemLayout view) {
        boolean isSelected = model.get(TabProperties.IS_SELECTED);
        boolean isMultiSelected = model.get(TabProperties.IS_MULTI_SELECTED);
        view.setSelected(isSelected || isMultiSelected);

        @Nullable ColorStateList tintList = getRestingBackgroundTint(model, view);
        @Nullable Drawable bg = view.getBackground();
        if (bg != null) {
            bg.mutate();
            ViewCompat.setBackgroundTintList(view, tintList);
        }
        if (view.isHovered()) {
            applyHoverBackgroundState(model, view, /* isHovered= */ true, tintList);
        }
        updateFaviconImage(model, view);
        updateTabAlertIndicatorTint(model, view);
    }

    /**
     * Updates the selection state, background tint, text colors, and action button tints for a
     * standard vertical tab row view.
     *
     * <p>When the active tab model is incognito (in a shared window), dark incognito palette colors
     * are dynamically bound for background tints, title text, and action buttons. When unselected,
     * the background remains transparent and title/action button colors use muted incognito tints.
     * When selected, a dark surface tint is applied with high-contrast text and icon colors.
     *
     * @param model the model containing the tab properties.
     * @param view the root VerticalTabItemLayout representing the standard tab row item.
     */
    private static void updateRegularColors(PropertyModel model, VerticalTabItemLayout view) {
        updateSelectionAndBackground(model, view);
        updateBackgroundInsets(view);

        boolean isSelected = model.get(TabProperties.IS_SELECTED);
        boolean isIncognito = isIncognito(model);
        Context context = view.getContext();

        view.getTitleView().setTextColor(getTextColor(context, isSelected, isIncognito));
        ImageViewCompat.setImageTintList(
                view.getActionButton(), getActionButtonTintList(context, isSelected, isIncognito));
    }

    /**
     * Updates the background tint and website favicon specifically for a pinned tab row view. See
     * {@link #getRestingBackgroundTint} for the pinned background tints.
     *
     * @param model the model containing the tab properties.
     * @param view the root VerticalTabItemLayout representing the pinned tab row item.
     */
    private static void updatePinnedColors(PropertyModel model, VerticalTabItemLayout view) {
        updateSelectionAndBackground(model, view);
    }

    /**
     * Updates the background tint, title text color, and chevron icon tint specifically for the tab
     * group header row view.
     *
     * <p>Dynamically resolves group color tints and foreground text/icon colors using {@link
     * TabGroupColorPickerUtils} with the {@code isIncognito} parameter. If no explicit group color
     * ID is set on an incognito group header, fallback card background and title colors from {@link
     * TabCardThemeUtil} are applied so the header matches the dark incognito styling.
     *
     * @param model the model containing the tab group properties.
     * @param view the root ViewGroup representing the tab group header row item.
     */
    private static void updateGroupHeaderColors(PropertyModel model, ViewGroup view) {
        @Nullable Integer colorId = model.get(TabProperties.TAB_GROUP_CARD_COLOR);
        boolean isIncognito = isIncognito(model);
        Context context = view.getContext();
        updateBackgroundInsets(view);

        @Nullable Drawable bg = view.getBackground();
        if (bg == null || (colorId == null && !isIncognito)) {
            return;
        }
        bg.mutate();
        int backgroundColor =
                colorId != null
                        ? TabGroupColorPickerUtils.getTabGroupColorPickerItemColor(
                                context, colorId, isIncognito)
                        : TabCardThemeUtil.getCardViewBackgroundColor(
                                context, isIncognito, /* isSelected= */ false, /* colorId= */ null);
        ViewCompat.setBackgroundTintList(view, ColorStateList.valueOf(backgroundColor));
        view.invalidate();

        @ColorInt
        int foregroundColor =
                colorId != null
                        ? TabGroupColorPickerUtils.getTabGroupColorPickerItemTextColor(
                                context, colorId, isIncognito)
                        : TabCardThemeUtil.getTitleTextColor(
                                context, isIncognito, /* isSelected= */ false, /* colorId= */ null);

        TextView titleView = view.findViewById(R.id.group_title);
        if (titleView != null) {
            titleView.setTextColor(foregroundColor);
        }

        @Nullable ImageView expandChevron = view.findViewById(R.id.expand_chevron);
        if (expandChevron != null) {
            ImageViewCompat.setImageTintList(
                    expandChevron, ColorStateList.valueOf(foregroundColor));
        }

        @Nullable ImageView menuButton = view.findViewById(R.id.menu_button);
        if (menuButton != null) {
            ImageViewCompat.setImageTintList(menuButton, ColorStateList.valueOf(foregroundColor));
        }

        view.setForegroundTintList(ColorStateList.valueOf(foregroundColor));
    }

    /**
     * Returns the background tint of a tab row when it is not hovered.
     *
     * <p>Selected and multi-selected rows use {@link #getBackgroundTintList}. Otherwise, standard
     * rows are transparent. Unselected pinned rows clear the tint (set to {@code null}) in regular
     * mode to allow the solid XML container drawable to render; in incognito mode on foldables
     * (shared window) they use the dark baseline surface container high tint ({@link
     * R.color#gm3_baseline_surface_container_high_dark}) to provide a distinct pill container
     * without dynamic colors.
     *
     * @param model the model containing the tab properties.
     * @param view the root VerticalTabItemLayout representing the tab row item.
     */
    private static @Nullable ColorStateList getRestingBackgroundTint(
            PropertyModel model, VerticalTabItemLayout view) {
        boolean isSelected = model.get(TabProperties.IS_SELECTED);
        boolean isMultiSelected = model.get(TabProperties.IS_MULTI_SELECTED);
        boolean isIncognito = isIncognito(model);
        Context context = view.getContext();
        if (isSelected || isMultiSelected) {
            return getBackgroundTintList(context, isSelected, isMultiSelected, isIncognito);
        }
        if (!view.isPinned()) {
            return ColorStateList.valueOf(Color.TRANSPARENT);
        }
        return isIncognito
                ? ColorStateList.valueOf(
                        context.getColor(R.color.gm3_baseline_surface_container_high_dark))
                : null;
    }

    private static void updateTabItemSize(
            PropertyModel model, ViewGroup view, int expandedWidth, int expandedHeight) {
        @RailCollapseState int railCollapseState = model.get(TabProperties.RAIL_COLLAPSE_STATE);
        boolean isRailCollapsed = railCollapseState == RailCollapseState.COLLAPSED;
        // Rows stretch to fit the expanded content when the rail is expanded for hovering, but keep
        // the collapsed height.
        boolean usesCollapsedPositioning =
                VerticalTabRailCollapseController.shouldUseCollapsedPositioning(railCollapseState);
        Context context = view.getContext();
        ViewGroup.LayoutParams params = view.getLayoutParams();
        if (params == null) return;

        int width = isRailCollapsed ? getCollapsedTabItemWidth(context) : expandedWidth;
        int height = usesCollapsedPositioning ? getCollapsedTabItemHeight(context) : expandedHeight;

        if (params.width != width || params.height != height) {
            params.width = width;
            params.height = height;
            view.setLayoutParams(params);
        }
    }

    static int getCollapsedTabItemWidth(Context context) {
        return context.getResources()
                .getDimensionPixelSize(
                        isTablet(context)
                                ? R.dimen.vertical_tab_item_collapsed_width_tablet
                                : R.dimen.vertical_tab_item_collapsed_size);
    }

    private static int getCollapsedTabItemHeight(Context context) {
        return context.getResources()
                .getDimensionPixelSize(
                        isTablet(context)
                                ? R.dimen.vertical_tab_item_collapsed_height_tablet
                                : R.dimen.vertical_tab_item_collapsed_size);
    }

    private static void updateTitle(int titleViewId, PropertyModel model, ViewGroup view) {
        TextView titleView = view.findViewById(titleViewId);
        if (titleView == null) return;

        if (shouldShowIconOnly(model, view)) {
            titleView.setVisibility(View.GONE);
        } else {
            titleView.setVisibility(View.VISIBLE);
            titleView.setText(model.get(TabProperties.TITLE));
        }
        updateContentDescription(model, view);
    }

    /**
     * Updates the content description of a tab row. Tab groups use {@link
     * TabProperties#CONTENT_DESCRIPTION_TEXT_RESOLVER}. Individual tabs format a compound string:
     * {@code "<Title> [ - Gemini is working...], [Pinned] [Media] Tab"}.
     */
    private static void updateContentDescription(PropertyModel model, View view) {
        Context context = view.getContext();
        @Nullable TextResolver contentDescriptionTextResolver =
                model.get(TabProperties.CONTENT_DESCRIPTION_TEXT_RESOLVER);
        @Nullable CharSequence contentDescriptionString =
                contentDescriptionTextResolver != null
                        ? contentDescriptionTextResolver.resolve(context)
                        : null;
        if (TextUtils.isEmpty(contentDescriptionString) && model.containsKey(TabProperties.TITLE)) {
            String title = model.get(TabProperties.TITLE);
            boolean isPinned = isPinned(model, view);
            @TabAlert
            int alertState =
                    model.containsKey(TabProperties.ALERT_STATE)
                            ? model.get(TabProperties.ALERT_STATE)
                            : TabAlert.NONE;

            if (alertState == TabAlert.ACTOR_ACCESSING
                    || alertState == TabAlert.ACTOR_WAITING_ON_USER) {
                // Appends "- Gemini is working on your task..." to the title when Actor is active.
                title = context.getString(R.string.tab_ax_label_actor_accessing, title);
            }

            @StringRes
            int stringRes =
                    TabListViewBinderUtils.getTabContentDescriptionStringId(isPinned, alertState);
            contentDescriptionString = context.getString(stringRes, title);
        }
        view.setContentDescription(contentDescriptionString);
    }

    // Row-Specific Layout Geometry & Rotation Helpers

    private static void updateChevronRotation(PropertyModel model, ViewGroup view) {
        boolean isCollapsed = model.get(TabProperties.IS_COLLAPSED);
        @Nullable ImageView expandChevron = view.findViewById(R.id.expand_chevron);
        if (expandChevron != null) {
            expandChevron.animate().cancel();
            float targetRotation = isCollapsed ? ROTATION_COLLAPSED : ROTATION_EXPANDED;

            if (expandChevron.getRotation() == targetRotation) return;

            if (expandChevron.isAttachedToWindow()) {
                expandChevron
                        .animate()
                        .rotation(targetRotation)
                        .setDuration(CHEVRON_ANIMATION_DURATION_MS)
                        .start();
            } else {
                expandChevron.setRotation(targetRotation);
            }
        }
    }

    private static void updateChildRowPadding(PropertyModel model, View view) {
        boolean isInGroup = model.get(TabProperties.TAB_GROUP_ID) != null;
        boolean usesCollapsedPositioning =
                VerticalTabRailCollapseController.shouldUseCollapsedPositioning(
                        model.get(TabProperties.RAIL_COLLAPSE_STATE));

        boolean isPinned = isPinned(model, view);
        Context context = view.getContext();
        boolean isTablet = isTablet(context);

        int marginStart = 0;
        if (usesCollapsedPositioning) {
            marginStart =
                    VerticalTabRailLayout.getCollapsedRailCenteringMarginStart(
                            context, getCollapsedTabItemWidth(context));
        } else if (isInGroup) {
            marginStart =
                    view.getResources()
                            .getDimensionPixelSize(R.dimen.vertical_tab_child_nesting_margin);
        }

        int marginBottom =
                isPinned
                        ? view.getResources()
                                .getDimensionPixelSize(
                                        R.dimen.vertical_tab_pinned_item_margin_bottom)
                        : view.getResources()
                                .getDimensionPixelSize(
                                        isTablet
                                                ? R.dimen.vertical_tab_item_margin_bottom_tablet
                                                : R.dimen.vertical_tab_item_margin_bottom);

        if (view.getLayoutParams() instanceof ViewGroup.MarginLayoutParams params) {
            if (params.getMarginStart() != marginStart || params.bottomMargin != marginBottom) {
                params.setMarginStart(marginStart);
                params.bottomMargin = marginBottom;
                view.setLayoutParams(params);
            }
        }
    }

    /**
     * Updates the row padding. Rows never have start padding: the start inset comes from the first
     * child (favicon or group title) margin. Non-compact rows add end padding to inset the trailing
     * icons, while compact rows keep symmetric padding so their centered icon stays centered.
     */
    private static void updateParentPadding(PropertyModel model, ViewGroup view) {
        if (isPinned(model, view) && shouldShowIconOnly(model, view)) {
            // Restore the icon-only padding set by VerticalTabItemLayout#configureAsPinnedTab().
            view.setPadding(0, 0, 0, 0);
            return;
        }
        Context context = view.getContext();
        Resources resources = context.getResources();
        updateBackgroundInsets(view);
        int paddingVertical =
                resources.getDimensionPixelSize(
                        isTablet(context)
                                ? R.dimen.vertical_tab_item_padding_vertical_tablet
                                : R.dimen.vertical_tab_item_padding_vertical);
        int paddingEnd =
                shouldShowIconOnly(model, view)
                        ? 0
                        : resources.getDimensionPixelSize(
                                R.dimen.vertical_tab_item_padding_horizontal);
        view.setPaddingRelative(0, paddingVertical, paddingEnd, paddingVertical);
    }

    private static void updateBackgroundInsets(View view) {
        Context context = view.getContext();
        int targetInset =
                context.getResources()
                        .getDimensionPixelSize(
                                isTablet(context)
                                        ? R.dimen.vertical_tab_item_touch_target_inset_tablet
                                        : R.dimen.vertical_tab_item_touch_target_inset);
        Drawable currentBg = view.getBackground();
        if (currentBg == null) return;

        if (currentBg instanceof InsetDrawable insetDrawable) {
            if (targetInset == 0 && insetDrawable.getDrawable() != null) {
                view.setBackground(insetDrawable.getDrawable());
            }
        } else if (targetInset > 0) {
            view.setBackground(new InsetDrawable(currentBg, 0, targetInset, 0, targetInset));
        }
    }

    // Theme & Color Utility Methods

    /**
     * Returns whether incognito color styling should be applied for the given tab model.
     *
     * <p>Incognito colors are only applied dynamically when incognito tabs share an activity window
     * with regular tabs (e.g. foldables and phones where {@link
     * IncognitoUtils#shouldOpenIncognitoAsWindow()} is false). When incognito runs in a dedicated
     * window with an activity-level incognito theme, standard theme colors are used instead.
     */
    private static boolean isIncognito(PropertyModel model) {
        return !IncognitoUtils.shouldOpenIncognitoAsWindow()
                && model.get(TabProperties.IS_INCOGNITO);
    }

    /**
     * Resolves the background tint list for a vertical tab row based on active selection,
     * multi-selection, and incognito state.
     *
     * @param context the context to retrieve theme colors from.
     * @param isSelected whether the tab item is currently active/selected.
     * @param isMultiSelected whether the tab item is currently in the multi-selection set.
     * @param isIncognito whether incognito dark mode colors should be applied.
     * @return a {@link ColorStateList} with transparent background for unselected tabs, dark
     *     surface tint for selected incognito tabs, surface color for selected regular tabs, and
     *     multi-selected tab container tint for multi-selected tabs.
     */
    private static ColorStateList getBackgroundTintList(
            Context context, boolean isSelected, boolean isMultiSelected, boolean isIncognito) {
        if (!isSelected && !isMultiSelected) {
            return ColorStateList.valueOf(Color.TRANSPARENT);
        }
        if (isSelected) {
            int color =
                    isIncognito
                            ? context.getColor(R.color.default_bg_color_dark)
                            : SemanticColorUtils.getColorSurface(context);
            return ColorStateList.valueOf(color);
        }
        int color = TabUiThemeUtil.getTabStripMultiSelectedTabColor(context, isIncognito);
        return ColorStateList.valueOf(color);
    }

    /**
     * Resolves the title text color for a vertical tab row based on selection and incognito state.
     *
     * @param context the context to retrieve theme colors from.
     * @param isSelected whether the tab item is currently active/selected.
     * @param isIncognito whether incognito dark mode colors should be applied.
     * @return text color integer supporting high-contrast white text in incognito or theme surface
     *     text.
     */
    private static @ColorInt int getTextColor(
            Context context, boolean isSelected, boolean isIncognito) {
        if (isSelected) {
            return isIncognito
                    ? context.getColor(R.color.default_text_color_light)
                    : SemanticColorUtils.getColorOnSurface(context);
        } else {
            return isIncognito
                    ? context.getColor(R.color.incognito_tab_title_color)
                    : SemanticColorUtils.getDefaultTextColorSecondary(context);
        }
    }

    /**
     * Resolves the tint list for the action/close button based on selection and incognito state.
     *
     * @param context the context to retrieve theme colors from.
     * @param isSelected whether the tab item is currently active/selected.
     * @param isIncognito whether incognito dark mode colors should be applied.
     * @return a {@link ColorStateList} for the action button icon.
     */
    private static ColorStateList getActionButtonTintList(
            Context context, boolean isSelected, boolean isIncognito) {
        if (isIncognito) {
            return isSelected
                    ? ChromeColors.getPrimaryIconTint(context, /* isIncognito= */ true)
                    : context.getColorStateList(R.color.incognito_tab_action_button_color);
        }
        return ColorStateList.valueOf(
                isSelected
                        ? SemanticColorUtils.getDefaultIconColor(context)
                        : SemanticColorUtils.getDefaultIconColorSecondary(context));
    }

    // Gesture & Interaction Layout Helpers

    private static void applyHoverBackgroundState(
            PropertyModel model,
            ViewGroup view,
            boolean isHovered,
            @Nullable ColorStateList defaultBackgroundColor) {
        boolean isSelected = model.get(TabProperties.IS_SELECTED);
        boolean isMultiSelected = model.get(TabProperties.IS_MULTI_SELECTED);

        @Nullable Drawable bg = view.getBackground();
        if (bg != null) {
            bg.mutate();
        }

        if (isHovered) {
            if (!isSelected && !isMultiSelected) {
                ViewCompat.setBackgroundTintList(
                        view,
                        ColorStateList.valueOf(
                                TabUiThemeUtil.getHoveredTabContainerColor(
                                        view.getContext(), isIncognito(model))));
            } else if (isMultiSelected && !isSelected) {
                ViewCompat.setBackgroundTintList(
                        view,
                        ColorStateList.valueOf(
                                TabUiThemeUtil.getTabStripMultiSelectedHoveredTabColor(
                                        view.getContext(), isIncognito(model))));
            }
        } else {
            if (!isSelected) {
                ViewCompat.setBackgroundTintList(view, defaultBackgroundColor);
            }
        }
        view.invalidate();
    }

    /**
     * Configures mouse hover and keyboard focus listeners for the tab row view and optional action
     * button.
     *
     * <p>When hovered while unselected, applies {@link TabUiThemeUtil#getHoveredTabContainerColor}
     * corresponding to the current incognito state, and restores the resting background tint (see
     * {@link #getRestingBackgroundTint}) on exit. Hover card display is triggered when either mouse
     * hover or keyboard focus is active.
     *
     * @param model the model containing the tab properties.
     * @param view the root ViewGroup representing the tab row item.
     */
    private static void setupTabHoverListener(PropertyModel model, VerticalTabItemLayout view) {
        ImageView actionButton = view.isPinned() ? null : view.getActionButton();
        int tabId = model.get(TabProperties.TAB_ID);
        TabHoverListener listener = model.get(TabProperties.TAB_HOVER_LISTENER);

        VerticalTabItemHoverController.setupTabHover(
                listener,
                tabId,
                view,
                actionButton,
                (isHovered) -> {
                    applyHoverBackgroundState(
                            model, view, isHovered, getRestingBackgroundTint(model, view));
                    updateIcons(model, view, isHovered);
                });
    }

    /**
     * Configures mouse hover and keyboard focus listeners for the tab group header row view and
     * optional menu button.
     *
     * @param model the model containing the tab group properties.
     * @param view the root ViewGroup representing the tab group header row item.
     */
    private static void setupTabGroupHeaderHoverListener(PropertyModel model, ViewGroup view) {
        @Nullable View menuButton = view.findViewById(R.id.menu_button);
        @Nullable Token tabGroupId = model.get(TabProperties.TAB_GROUP_HEADER_ID);
        @Nullable TabHoverListener listener = model.get(TabProperties.TAB_HOVER_LISTENER);

        VerticalTabItemHoverController.setupTabGroupHeaderHover(
                listener,
                TabGroupId.fromOptionalToken(tabGroupId),
                view,
                menuButton,
                (isHovered) -> updateGroupHeaderIcons(model, view, isHovered));
    }

    private static void updateGroupHeaderIcons(
            PropertyModel model, ViewGroup view, boolean isHovered) {
        View menuButton = view.findViewById(R.id.menu_button);
        if (menuButton != null) {
            menuButton.setVisibility(
                    !shouldShowIconOnly(model, view) && isHovered ? View.VISIBLE : View.GONE);
        }
    }

    private static boolean isPinned(PropertyModel model, View view) {
        return (view instanceof VerticalTabItemLayout itemLayout && itemLayout.isPinned())
                || TabProperties.isPinnedTab(model);
    }

    /** See {@link VerticalTabRailCollapseController#shouldShowIconOnly}. */
    private static boolean shouldShowIconOnly(PropertyModel model, View view) {
        return VerticalTabRailCollapseController.shouldShowIconOnly(
                model.get(TabProperties.RAIL_COLLAPSE_STATE), isPinned(model, view));
    }
}
