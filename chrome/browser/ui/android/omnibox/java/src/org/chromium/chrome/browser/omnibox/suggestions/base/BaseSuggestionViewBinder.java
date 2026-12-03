// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.suggestions.base;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.Drawable.ConstantState;
import android.text.TextUtils;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;
import androidx.appcompat.widget.TooltipCompat;
import androidx.core.view.ViewCompat;
import androidx.core.widget.ImageViewCompat;

import org.chromium.base.Callback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.styles.OmniboxDrawableState;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionCommonProperties;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionCommonProperties.FormFactor;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionCommonProperties.PositionalMode;
import org.chromium.chrome.browser.omnibox.suggestions.SuggestionCommonProperties.RoundSides;
import org.chromium.chrome.browser.omnibox.suggestions.base.BaseSuggestionViewProperties.Action;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.components.browser_ui.widget.chips.ChipView;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor.ViewBinder;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;
import org.chromium.ui.util.ColorUtils;

import java.util.List;

/**
 * Binds base suggestion view properties.
 *
 * <p>This binder should be used by all suggestions that also utilize BaseSuggestionView<T> to
 * construct the view, and manages shared suggestion properties (such as decorations or theme).
 *
 * @param <T> The inner content view type being updated.
 */
@NullMarked
public abstract class BaseSuggestionViewBinder<T extends View>
        implements ViewBinder<PropertyModel, BaseSuggestionView<T>, PropertyKey> {
    /**
     * Holder of metadata about a view's current state w.r.t. a suggestion's visual properties. This
     * allows us to avoid calling setters when the current state of the view is already correct.
     */
    private static class BaseSuggestionViewMetadata {
        public @Nullable ConstantState backgroundConstantState;
    }

    /** Drawable ConstantState used to expedite creation of Focus ripples. */
    @VisibleForTesting static @Nullable ConstantState sFocusableDrawableState;

    private static @BrandedColorScheme int sFocusableDrawableStateTheme;
    private static boolean sFocusableDrawableStateInNightMode;

    protected static OmniboxResourceProvider getResourceProvider(PropertyModel model) {
        OmniboxResourceProvider provider = model.get(SuggestionCommonProperties.RESOURCE_PROVIDER);
        return assumeNonNull(provider);
    }

    @Override
    public void bind(PropertyModel model, BaseSuggestionView<T> view, PropertyKey propertyKey) {
        if (BaseSuggestionViewProperties.ACTION_BUTTONS == propertyKey) {
            bindActionButtons(model, view, model.get(BaseSuggestionViewProperties.ACTION_BUTTONS));
        } else if (BaseSuggestionViewProperties.ACTION_CHIPS == propertyKey) {
            bindActionChips(model, view);
        } else if (BaseSuggestionViewProperties.ACTION_CHIP_LEAD_IN_SPACING == propertyKey) {
            view.setActionChipLeadInSpacing(
                    model.get(BaseSuggestionViewProperties.ACTION_CHIP_LEAD_IN_SPACING));
        } else if (SuggestionCommonProperties.APPLY_SIDE_SPACING == propertyKey) {
            view.applySideSpacing(
                    model.get(SuggestionCommonProperties.APPLY_SIDE_SPACING),
                    getResourceProvider(model).getSideSpacing());
        } else if (SuggestionCommonProperties.BG_POSITIONAL_MODE == propertyKey
                || SuggestionCommonProperties.BG_ROUND_SIDES == propertyKey) {
            updateRounding(model, view);
        } else if (SuggestionCommonProperties.COLOR_SCHEME == propertyKey) {
            updateColorScheme(model, view);
            bindContent(model, view.contentView, propertyKey);
        } else if (SuggestionCommonProperties.DEVICE_FORM_FACTOR == propertyKey) {
            view.setActionChipsHorizontalFadingEdgeEnabled(
                    model.get(SuggestionCommonProperties.DEVICE_FORM_FACTOR) == FormFactor.TABLET);
        } else if (BaseSuggestionViewProperties.END_ICON == propertyKey) {
            bindEndIcon(model, view);
        } else if (SuggestionCommonProperties.FUSEBOX_LAYOUT_MODE == propertyKey
                || SuggestionCommonProperties.GROUP_SEPARATOR_TYPE == propertyKey
                || SuggestionCommonProperties.HEADER_TITLE == propertyKey
                || SuggestionCommonProperties.INDEX_IN_GROUP == propertyKey
                || SuggestionCommonProperties.SHOW_DIVIDER == propertyKey
                || SuggestionCommonProperties.TOTAL_IN_GROUP == propertyKey) {
            // Properties read by item decorations; not bound to BaseSuggestionView.
        } else if (BaseSuggestionViewProperties.ICON == propertyKey) {
            updateSuggestionIcon(model, view);
        } else if (SuggestionCommonProperties.LAYOUT_DIRECTION == propertyKey) {
            ViewCompat.setLayoutDirection(
                    view, model.get(SuggestionCommonProperties.LAYOUT_DIRECTION));
        } else if (BaseSuggestionViewProperties.ON_ACTIVATE == propertyKey) {
            view.setOnActivateListener(model.get(BaseSuggestionViewProperties.ON_ACTIVATE));
        } else if (BaseSuggestionViewProperties.ON_FOCUS_VIA_SELECTION == propertyKey) {
            view.setOnFocusViaSelectionListener(
                    model.get(BaseSuggestionViewProperties.ON_FOCUS_VIA_SELECTION));
        } else if (BaseSuggestionViewProperties.ON_LONG_CLICK == propertyKey) {
            bindOnLongClick(model, view);
        } else if (BaseSuggestionViewProperties.ON_TOUCH_DOWN_EVENT == propertyKey) {
            bindOnTouchDownEvent(model, view);
        } else if (SuggestionCommonProperties.RESOURCE_PROVIDER == propertyKey) {
            bindResourceProvider(model, view);
        } else if (BaseSuggestionViewProperties.SHOW_DECORATION == propertyKey) {
            view.setShowDecorationIcon(model.get(BaseSuggestionViewProperties.SHOW_DECORATION));
        } else if (BaseSuggestionViewProperties.TOP_PADDING == propertyKey) {
            bindTopPadding(model, view);
        } else if (BaseSuggestionViewProperties.USE_LARGE_DECORATION == propertyKey) {
            view.setUseLargeDecorationIcon(
                    model.get(BaseSuggestionViewProperties.USE_LARGE_DECORATION));
        } else {
            bindContent(model, view.contentView, propertyKey);
        }
    }

    private static <T extends View> void bindOnLongClick(
            PropertyModel model, BaseSuggestionView<T> view) {
        Runnable listener = model.get(BaseSuggestionViewProperties.ON_LONG_CLICK);
        if (listener == null) {
            view.setOnLongClickListener(null);
        } else {
            view.setOnLongClickListener(
                    v -> {
                        listener.run();
                        return true;
                    });
        }
    }

    @SuppressLint("ClickableViewAccessibility")
    private static <T extends View> void bindOnTouchDownEvent(
            PropertyModel model, BaseSuggestionView<T> view) {
        Callback<Long> listener = model.get(BaseSuggestionViewProperties.ON_TOUCH_DOWN_EVENT);
        if (listener == null) {
            view.setOnTouchListener(null);
        } else {
            view.setOnTouchListener(
                    (v, event) -> {
                        if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                            listener.onResult(event.getEventTime());
                        }
                        return false;
                    });
        }
    }

    private static <T extends View> void bindResourceProvider(
            PropertyModel model, BaseSuggestionView<T> view) {
        OmniboxResourceProvider provider = getResourceProvider(model);
        view.setSuggestionDimensions(
                provider.getSuggestionDecorationIconSizeWidth(),
                provider.getSuggestionContentHeight(),
                provider.getSuggestionCompactContentHeight(),
                provider.getSuggestionContentVerticalPadding());
    }

    private static <T extends View> void bindTopPadding(
            PropertyModel model, BaseSuggestionView<T> view) {
        int topPadding = model.get(BaseSuggestionViewProperties.TOP_PADDING);
        if (view.getPaddingTop() != topPadding) {
            view.setPaddingRelative(
                    view.getPaddingStart(),
                    topPadding,
                    view.getPaddingEnd(),
                    view.getPaddingBottom());
        }
    }

    /**
     * Binds the action chips carousel. The carousel view is created lazily on first use, and its
     * adapter observes the model-owned {@link BaseSuggestionViewProperties#ACTION_CHIPS} list
     * directly: it is reused when the bound list instance is unchanged, swapped when it changes,
     * and detached when the suggestion has no chips. The view itself holds no model state.
     */
    private static <T extends View> void bindActionChips(
            PropertyModel model, BaseSuggestionView<T> view) {
        ModelList chips = model.get(BaseSuggestionViewProperties.ACTION_CHIPS);
        if (chips == null) {
            // Nothing to hide if the carousel was never created for this view.
            if (view.actionChipsView == null) return;
            detachChipsAdapter(view.actionChipsView);
            view.actionChipsView.setSelected(false);
            view.actionChipsView.setVisibility(View.GONE);
            return;
        }

        ActionChipsView carousel = view.ensureActionChipsView();
        attachChipsAdapter(carousel, chips);
        carousel.setSelected(false);
        carousel.setVisibility(View.VISIBLE);
    }

    /**
     * Ensures {@code carousel} presents {@code chips}. Reuses the attached adapter when it already
     * does; otherwise swaps in a new one, retaining the RecycledViewPool.
     */
    private static void attachChipsAdapter(ActionChipsView carousel, ModelList chips) {
        var current = (SimpleRecyclerViewAdapter) carousel.getAdapter();
        if (current != null && current.getModelList() == chips) return;

        if (current != null) current.destroy();
        var adapter = new SimpleRecyclerViewAdapter(chips);
        adapter.registerType(
                ActionChipProperties.ViewType.CHIP,
                BaseSuggestionViewBinder::createChipView,
                ActionChipViewBinder::bind);
        // swapAdapter (unlike setAdapter) keeps the RecycledViewPool populated.
        carousel.swapAdapter(adapter, /* removeAndRecycleExistingViews= */ false);
    }

    /**
     * Detaches any adapter from {@code carousel}, so it stops observing a suggestion's chip list.
     * Chip views are returned to the pool for reuse.
     */
    private static void detachChipsAdapter(ActionChipsView carousel) {
        var current = (SimpleRecyclerViewAdapter) carousel.getAdapter();
        if (current == null) return;
        current.destroy();
        carousel.swapAdapter(null, /* removeAndRecycleExistingViews= */ true);
    }

    private static ChipView createChipView(ViewGroup parent) {
        return new ChipView(parent.getContext(), R.style.OmniboxActionChipThemeOverlay);
    }

    /** Binds action icons for the suggestion view. */
    private static <T extends View> void bindActionButtons(
            PropertyModel model, BaseSuggestionView<T> view, @Nullable List<Action> actions) {
        final int actionCount = actions != null ? actions.size() : 0;
        view.setActionButtonsCount(actionCount);
        if (actions == null || actionCount == 0) return;

        final ColorStateList primaryIconTint = getResourceProvider(model).getPrimaryIconTintList();
        final List<ActionButtonView> actionViews = view.getActionButtons();
        for (int index = 0; index < actionCount; index++) {
            final ActionButtonView actionView = actionViews.get(index);
            final Action action = actions.get(index);
            actionView.setTag(action);
            if (!TextUtils.equals(
                    actionView.getContentDescription(), action.accessibilityDescription)) {
                actionView.setContentDescription(action.accessibilityDescription);
                TooltipCompat.setTooltipText(actionView, action.accessibilityDescription);
            }
            actionView.enableShowOnlyOnFocus(action.showOnlyOnFocus);
            updateIcon(actionView, action.icon, primaryIconTint);
        }
    }

    /** Binds the non-interactive icon at the end of the suggestion. */
    private static <T extends View> void bindEndIcon(
            PropertyModel model, BaseSuggestionView<T> view) {
        OmniboxDrawableState icon = model.get(BaseSuggestionViewProperties.END_ICON);
        // Nothing to hide if the icon was never created for this view.
        if (icon == null && view.endIcon == null) return;

        ImageView endIcon = view.ensureEndIcon();
        endIcon.setVisibility(icon == null ? View.GONE : View.VISIBLE);
        updateIcon(endIcon, icon, getResourceProvider(model).getPrimaryIconTintList());
    }

    private void updateColorScheme(PropertyModel model, BaseSuggestionView<T> view) {
        OmniboxResourceProvider resourceProvider = getResourceProvider(model);
        maybeResetCachedFocusableDrawableState(model, view);
        applySelectableBackground(model, view, resourceProvider);

        OmniboxDrawableState sds = model.get(BaseSuggestionViewProperties.ICON);
        if (sds != null && sds.allowTint) {
            ColorStateList tint = resourceProvider.getSecondaryIconTintList();
            if (ImageViewCompat.getImageTintList(view.decorationIcon) != tint) {
                view.decorationIcon.setForegroundTintList(tint);
                ImageViewCompat.setImageTintList(view.decorationIcon, tint);
            }
        }

        final List<Action> actions = model.get(BaseSuggestionViewProperties.ACTION_BUTTONS);
        // Setting ACTION_BUTTONS and updating actionViews can happen later. Appropriate color
        // scheme will be applied then.
        if (actions == null) return;

        ColorStateList actionTint = resourceProvider.getPrimaryIconTintList();
        final List<ActionButtonView> actionViews = view.getActionButtons();
        int actionCount = Math.min(actionViews.size(), actions.size());
        for (int index = 0; index < actionCount; index++) {
            if (!actions.get(index).icon.allowTint) continue;
            ImageView actionView = actionViews.get(index);
            if (ImageViewCompat.getImageTintList(actionView) != actionTint) {
                actionView.setForegroundTintList(actionTint);
                ImageViewCompat.setImageTintList(actionView, actionTint);
            }
        }
    }

    /** Updates attributes of decorated suggestion icon. */
    private static <T extends View> void updateSuggestionIcon(
            PropertyModel model, BaseSuggestionView<T> baseView) {
        final ImageView rciv = baseView.decorationIcon;
        final OmniboxDrawableState sds = model.get(BaseSuggestionViewProperties.ICON);
        final OmniboxResourceProvider resourceProvider = getResourceProvider(model);

        if (sds != null) {
            // Ensure the decoration icon size does not exceed the maximum edge size.
            int edgeSize = resourceProvider.getEdgeSize(sds.size);
            boolean isTall = sds.drawable.getIntrinsicHeight() > sds.drawable.getIntrinsicWidth();
            rciv.getLayoutParams().width = isTall ? ViewGroup.LayoutParams.WRAP_CONTENT : edgeSize;
            rciv.getLayoutParams().height = isTall ? edgeSize : ViewGroup.LayoutParams.WRAP_CONTENT;

            // Note: ImageView, unlike other View types, includes logic to scale its bounds
            // proportionally to its image aspect ratio. This guarantees behavior consistent with
            // RoundedCornerImageView, dp-accurate rounding and hardware acceleration.
            // The view bound adjustment is controlled by the following three lines.
            rciv.setAdjustViewBounds(true);
            rciv.setMaxWidth(edgeSize);
            rciv.setMaxHeight(edgeSize);

            rciv.setClipToOutline(sds.useRoundedCorners);
            baseView.decorationIconOutline.setRadius(
                    resourceProvider.getIconRoundingRadius(sds.size));
        }

        rciv.setVisibility(sds == null ? View.GONE : View.VISIBLE);
        updateIcon(rciv, sds, resourceProvider.getSecondaryIconTintList());
    }

    /**
     * Access the BaseSuggestionViewMetadata for the given view, creating and attaching a new one if
     * none is currently associated.
     */
    private static BaseSuggestionViewMetadata ensureViewMetadata(View view) {
        BaseSuggestionViewMetadata metadata =
                (BaseSuggestionViewMetadata) view.getTag(R.id.base_suggestion_view_metadata_key);
        if (metadata == null) {
            metadata = new BaseSuggestionViewMetadata();
            view.setTag(R.id.base_suggestion_view_metadata_key, metadata);
        }
        return metadata;
    }

    /**
     * Applies selectable drawable from cache (where possible) or resources (otherwise).
     *
     * <p>The method internally stores the ConstantState for the drawable to be returned to
     * accelerate creation of subsequent objects.
     *
     * @param model A property model to look up relevant properties.
     * @param view A view that receives background.
     * @param resourceProvider Provider for omnibox resources.
     */
    public static void applySelectableBackground(
            PropertyModel model, View view, OmniboxResourceProvider resourceProvider) {
        // Use a throwaway metadata object if caching is off to simplify branching; the performance
        // difference will still manifest because it's not persisted.
        BaseSuggestionViewMetadata metadata = ensureViewMetadata(view);
        Drawable background;

        if (sFocusableDrawableState == null) {
            @FuseboxLayoutMode
            int layoutMode = model.get(SuggestionCommonProperties.FUSEBOX_LAYOUT_MODE);
            // In popover mode the idle suggestion color is identical to the popover background
            // directly beneath it, so skip painting it to reduce overdraw (crbug.com/524149984).
            // Hover/selected states and the ripple are unaffected.
            @ColorInt
            int suggestionBgColor =
                    layoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER
                            ? Color.TRANSPARENT
                            : resourceProvider.getSuggestionBackgroundColor(
                                    layoutMode, /* isDropdownContainer= */ false);
            background = resourceProvider.getStatefulSuggestionBackground(suggestionBgColor);
            sFocusableDrawableState = background.getConstantState();
        } else {
            if (sFocusableDrawableState == metadata.backgroundConstantState) return;
            background = sFocusableDrawableState.newDrawable();
        }

        view.setBackground(background);
        metadata.backgroundConstantState = sFocusableDrawableState;
    }

    /**
     * Checks whether cached FocusableDrawableState should be reset.
     *
     * <p>TODO(ender): Relocate this to appropriate OmniboxResourceManager class.
     *
     * @param model The model to supply app-driven changes.
     * @param view The view to supply additional information, such as UI configuration.
     */
    @VisibleForTesting
    public static void maybeResetCachedFocusableDrawableState(PropertyModel model, View view) {
        // The color theme has changed, or the user opened Incognito window.
        // Reset the cached drawable state to prevent using old colors.
        var theme = model.get(SuggestionCommonProperties.COLOR_SCHEME);
        // The theme change may also originate from the system.
        // Be sure we respond to these changes as well.
        // This aspect should only be relevant when the theme is APP_DEFAULT.
        var isInNightMode = ColorUtils.inNightMode(view.getContext());
        if (theme != sFocusableDrawableStateTheme
                || isInNightMode != sFocusableDrawableStateInNightMode) {
            sFocusableDrawableState = null;
            sFocusableDrawableStateTheme = theme;
            sFocusableDrawableStateInNightMode = isInNightMode;
        }
    }

    /** Updates image view using supplied drawable state object. */
    private static void updateIcon(
            ImageView view, @Nullable OmniboxDrawableState sds, ColorStateList tintList) {
        if (sds == null) {
            // Release any drawable that is still attached to this view to reclaim memory.
            view.setImageDrawable(null);
            return;
        }

        ColorStateList tint = sds.allowTint ? tintList : null;

        view.setImageDrawable(sds.drawable);
        if (ImageViewCompat.getImageTintList(view) != tint) {
            view.setForegroundTintList(tint);
            ImageViewCompat.setImageTintList(view, tint);
        }
    }

    private static void updateRounding(PropertyModel model, BaseSuggestionView<?> view) {
        @PositionalMode
        int positionalMode = model.get(SuggestionCommonProperties.BG_POSITIONAL_MODE);
        @RoundSides int roundSides = model.get(SuggestionCommonProperties.BG_ROUND_SIDES);
        boolean roundTopEdge =
                (roundSides == RoundSides.TOP_AND_BOTTOM)
                        && (positionalMode == PositionalMode.TOP
                                || positionalMode == PositionalMode.SINGLE);
        boolean roundBottomEdge =
                (roundSides == RoundSides.TOP_AND_BOTTOM || roundSides == RoundSides.BOTTOM_ONLY)
                        && (positionalMode == PositionalMode.BOTTOM
                                || positionalMode == PositionalMode.SINGLE);
        view.setRoundingEdges(roundTopEdge, roundBottomEdge);
    }

    public static void resetCachedResources() {
        sFocusableDrawableState = null;
    }

    protected abstract void bindContent(
            PropertyModel model, T contentView, PropertyKey propertyKey);

    /** Returns the cached ConstantState for testing. */
    public static @Nullable ConstantState getFocusableDrawableStateForTesting() {
        return sFocusableDrawableState;
    }
}
