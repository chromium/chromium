// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.hub;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.hub.HubAnimationConstants.PANE_COLOR_BLEND_ANIMATION_DURATION_MS;
import static org.chromium.chrome.browser.hub.HubAnimationConstants.PANE_FADE_ANIMATION_DURATION_MS;
import static org.chromium.ui.util.ColorBlendAnimationFactory.createMultiColorBlendAnimation;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.AnimatorSet;
import android.animation.ObjectAnimator;
import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.ColorFilter;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffColorFilter;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.util.AttributeSet;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.annotation.Px;
import androidx.annotation.StringRes;
import androidx.core.graphics.drawable.DrawableCompat;

import com.google.android.material.tabs.TabLayout;
import com.google.android.material.tabs.TabLayout.OnTabSelectedListener;
import com.google.android.material.tabs.TabLayout.Tab;

import org.chromium.base.Callback;
import org.chromium.base.CallbackUtils;
import org.chromium.base.supplier.NonNullObservableSupplier;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.hub.HubToolbarProperties.PaneButtonLookup;
import org.chromium.chrome.browser.toolbar.menu_button.MenuButton;
import org.chromium.chrome.browser.ui.actions.button.FullButtonData;
import org.chromium.ui.animation.AnimationHandler;
import org.chromium.ui.interpolators.Interpolators;
import org.chromium.ui.util.ColorUtils;

import java.util.List;

/** Toolbar for the Hub. May contain a single or multiple rows, of which this view is the parent. */
@NullMarked
public class HubToolbarView extends LinearLayout {
    private final HubColorMixerRegistrationHelper mColorMixerHelper =
            new HubColorMixerRegistrationHelper();
    private final HubToolbarBackgroundDrawable mBackgroundDrawable =
            new HubToolbarBackgroundDrawable();
    private final AnimationHandler mHubSearchAnimatorHandler;
    private final Handler mHandler;
    private final int mSearchBoxHeightPx;

    private TabLayout mPaneSwitcher;
    private ViewGroup mSlidingTabIndicator;
    private View mActionContainer;
    private LinearLayout mMenuButtonContainer;
    private ImageButton mMenuButton;
    private MenuButton mMenuButtonWrapper;
    private View mSearchBoxLayout;
    private TextView mSearchBoxTextView;
    private ImageView mSearchLoupeView;
    private ImageView mHairline;
    private FrameLayout mPaneSwitcherCard;
    private ImageButton mCloseButton;
    private Callback<Integer> mToolbarOverviewColorSetter;
    private @Nullable OnTabSelectedListener mOnTabSelectedListener;
    private boolean mBlockTabSelectionCallback;
    private boolean mApplyDelayForSearchBoxAnimation;
    private boolean mManualSearchBoxAnimation;
    private @Nullable NonNullObservableSupplier<Boolean> mXrSpaceModeObservableSupplier;
    private @Nullable List<FullButtonData> mCachedButtonDataList;
    private @Nullable Float mSearchBoxTransitionOffset;
    private @Nullable Boolean mSearchBoxTransitionIsIncognito;
    private float mSearchBoxVisibilityFraction;
    private boolean mSearchBoxVisible;
    private boolean mIsIncognito;

    /** Default {@link LinearLayout} constructor called by inflation. */
    public HubToolbarView(Context context, AttributeSet attributeSet) {
        super(context, attributeSet);
        mHubSearchAnimatorHandler = new AnimationHandler();
        mHandler = new Handler();
        mToolbarOverviewColorSetter = CallbackUtils.emptyCallback();
        mSearchBoxHeightPx = getResources().getDimensionPixelSize(R.dimen.hub_search_box_height);
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();
        // The color blends below update this background through setBackgroundColor().
        setBackground(mBackgroundDrawable);
        mActionContainer = findViewById(R.id.toolbar_action_container);
        mPaneSwitcher = findViewById(R.id.pane_switcher);
        mSlidingTabIndicator = (ViewGroup) mPaneSwitcher.getChildAt(0);
        // Unclip children here to get unbounded ripple to work.
        mSlidingTabIndicator.setClipToPadding(false);
        mSlidingTabIndicator.setClipChildren(false);
        if (HubUtils.isGtsUpdateEnabled()) {
            mPaneSwitcher.setTabIndicatorAnimationMode(TabLayout.INDICATOR_ANIMATION_MODE_LINEAR);
            mPaneSwitcher.setSelectedTabIndicatorGravity(TabLayout.INDICATOR_GRAVITY_CENTER);
            mPaneSwitcher.setSelectedTabIndicator(R.drawable.hub_pane_switcher_item_selector);
        }
        mMenuButtonContainer = findViewById(R.id.menu_button_container);
        mMenuButton = mMenuButtonContainer.findViewById(R.id.menu_button);
        mMenuButtonWrapper = mMenuButtonContainer.findViewById(R.id.menu_button_wrapper);
        mPaneSwitcherCard = findViewById(R.id.pane_switcher_card);

        // SearchBoxLayout is GONE by default, and enabled via the mediator.
        mSearchBoxLayout = findViewById(R.id.search_box);
        mSearchBoxLayout.setAccessibilityDelegate(
                new View.AccessibilityDelegate() {
                    @Override
                    public void onInitializeAccessibilityNodeInfo(
                            View host, AccessibilityNodeInfo info) {
                        super.onInitializeAccessibilityNodeInfo(host, info);
                        info.setClassName(Button.class.getName());
                    }
                });
        mSearchBoxTextView = findViewById(R.id.search_box_text);
        mSearchLoupeView = findViewById(R.id.search_loupe);
        mHairline = findViewById(R.id.toolbar_bottom_hairline);
        mCloseButton = mMenuButtonContainer.findViewById(R.id.toolbar_close_button);

        registerColorBlends();
        registerSearchBoxColorBlends();
    }

    void setMenuButtonVisible(boolean visible) {
        mMenuButtonWrapper.setVisibility(visible ? View.VISIBLE : View.GONE);
    }

    void setCloseButtonVisible(boolean visible) {
        if (mCloseButton != null) {
            mCloseButton.setVisibility(visible ? View.VISIBLE : View.GONE);
        }
    }

    void setPaneSwitcherScrollPosition(int position, float positionOffset) {
        mPaneSwitcher.setScrollPosition(
                position,
                positionOffset,
                /* updateSelectedTabView= */ false,
                /* updateIndicatorPosition= */ true);
    }

    /**
     * Blocks or unblocks tab selection callbacks during active swipe-to-switch gestures to prevent
     * intermediate scroll position changes or simultaneous taps from firing extra pane selection
     * events while a gesture is active.
     */
    @SuppressLint("ClickableViewAccessibility") // Intentionally swallows touches mid-swipe.
    void setBlockTabSelectionCallback(boolean block) {
        mBlockTabSelectionCallback = block;
        mPaneSwitcher.setOnTouchListener(block ? (v, event) -> true : null);
    }

    void setPaneSwitcherButtonData(
            @Nullable List<FullButtonData> buttonDataList, int selectedIndex) {
        if (canPerformPaneSwitcherUpdate(buttonDataList)) {
            updatePaneSwitcherButtonList(assumeNonNull(buttonDataList), selectedIndex);
        } else {
            buildPaneSwitcherButtonList(buttonDataList, selectedIndex);
        }

        mCachedButtonDataList = buttonDataList;
    }

    private void updatePaneSwitcherButtonData(FullButtonData buttonData, int index) {
        // Currently, we only support in-place updates for panel switchers. Therefore, the index
        // should remain valid.
        assert index < mPaneSwitcher.getTabCount();

        Tab tab = mPaneSwitcher.getTabAt(index);
        assertNonNull(tab);

        Context context = getContext();
        Drawable drawable = buttonData.resolveIcon(context);
        tab.setIcon(drawable);
        tab.setContentDescription(buttonData.resolveContentDescription(context));
    }

    /**
     * Determines if we can perform an update of the existing pane switcher button list instead of
     * rebuilding it. We can only do this if the new list is non-null, the same size as the existing
     * list, and has more than one button.
     */
    private boolean canPerformPaneSwitcherUpdate(@Nullable List<FullButtonData> newList) {
        if (mCachedButtonDataList == null || newList == null) return false;

        // Currently, we only support updating the pane switcher when the button count remains
        // unchanged. If there exist more pane addition/creation cases, we should revisit this.
        if (mCachedButtonDataList.size() != newList.size()) return false;

        return newList.size() > 1;
    }

    private void updatePaneSwitcherButtonList(
            List<FullButtonData> buttonDataList, int selectedIndex) {
        for (int i = 0; i < buttonDataList.size(); i++) {
            FullButtonData newButtonData = buttonDataList.get(i);
            FullButtonData oldButtonData = assumeNonNull(mCachedButtonDataList).get(i);

            if (!oldButtonData.buttonDataEquals(newButtonData)) {
                updatePaneSwitcherButtonData(newButtonData, i);
            }
        }

        setPaneSwitcherTabSelectedListenerAndSetIndex(buttonDataList, selectedIndex);
    }

    private void buildPaneSwitcherButtonList(
            @Nullable List<FullButtonData> buttonDataList, int selectedIndex) {
        // Null can safely be passed here.
        mPaneSwitcher.removeAllTabs();

        if (buttonDataList == null || buttonDataList.size() <= 1) {
            mPaneSwitcher.setVisibility(View.GONE);
        } else {
            Context context = getContext();
            Resources resources = getResources();
            @Px
            int tabItemPadding =
                    resources.getDimensionPixelSize(R.dimen.hub_pane_switcher_tab_item_padding);
            @Px
            int tabItemMargin =
                    resources.getDimensionPixelSize(
                            R.dimen.hub_pane_switcher_tab_item_horizontal_margin);
            @Px
            int tabItemHeight = resources.getDimensionPixelSize(R.dimen.hub_pane_switcher_tab_size);
            for (FullButtonData buttonData : buttonDataList) {
                Tab tab = mPaneSwitcher.newTab();

                // TODO(crbug.com/40286849): Conditionally use text instead.
                Drawable drawable = buttonData.resolveIcon(context);
                tab.setIcon(drawable);
                tab.setContentDescription(buttonData.resolveContentDescription(context));
                // Unclip children here to get unbounded ripple to work.
                tab.view.setClipChildren(false);
                tab.view.setClipToPadding(false);
                mPaneSwitcher.addTab(tab);

                if (HubUtils.isGtsUpdateEnabled()) {
                    LinearLayout.LayoutParams tabLayoutParams =
                            (LinearLayout.LayoutParams) tab.view.getLayoutParams();

                    tabLayoutParams.height = tabItemHeight;
                    tabLayoutParams.leftMargin = tabItemMargin;
                    tabLayoutParams.rightMargin = tabItemMargin;
                    tabLayoutParams.gravity = Gravity.CENTER;
                    tab.view.setLayoutParams(tabLayoutParams);
                    tab.view.setPadding(
                            tabItemPadding, tabItemPadding, tabItemPadding, tabItemPadding);
                    tab.view.setBackground(buildBackgroundDrawableForTab());
                }
            }
            mPaneSwitcher.setVisibility(View.VISIBLE);

            if (HubUtils.isGtsUpdateEnabled()) {
                @Px
                int paneSwitcherHorizontalPadding =
                        resources.getDimensionPixelSize(
                                R.dimen.hub_pane_switcher_horizontal_padding);
                @Px
                int paneSwitcherVerticalPadding =
                        resources.getDimensionPixelSize(R.dimen.hub_pane_switcher_vertical_padding);
                mPaneSwitcherCard.setPaddingRelative(
                        paneSwitcherHorizontalPadding,
                        paneSwitcherVerticalPadding,
                        paneSwitcherHorizontalPadding,
                        paneSwitcherVerticalPadding);

                // Pane switcher in new design needs to be center aligned in the toolbar.
                FrameLayout.LayoutParams params =
                        (FrameLayout.LayoutParams) mPaneSwitcherCard.getLayoutParams();
                params.gravity = Gravity.CENTER;
                params.height =
                        resources.getDimensionPixelSize(R.dimen.hub_pane_switcher_card_height);
                mPaneSwitcherCard.setLayoutParams(params);
            }
        }

        setPaneSwitcherTabSelectedListenerAndSetIndex(buttonDataList, selectedIndex);
    }

    private void setPaneSwitcherTabSelectedListenerAndSetIndex(
            @Nullable List<FullButtonData> buttonDataList, int selectedIndex) {
        if (mOnTabSelectedListener != null) {
            mPaneSwitcher.removeOnTabSelectedListener(mOnTabSelectedListener);
        }
        if (buttonDataList == null || buttonDataList.size() <= 1) {
            mOnTabSelectedListener = null;
            return;
        }

        mOnTabSelectedListener = makeTabSelectedListener(buttonDataList);
        mPaneSwitcher.addOnTabSelectedListener(mOnTabSelectedListener);

        setPaneSwitcherIndex(selectedIndex);
    }

    void setPaneSwitcherIndex(int index) {
        @Nullable Tab tab = mPaneSwitcher.getTabAt(index);
        if (tab == null) return;

        // Setting the selected tab should never trigger the callback.
        mBlockTabSelectionCallback = true;
        tab.select();
        mBlockTabSelectionCallback = false;
    }

    void setColorMixer(HubColorMixer mixer) {
        mColorMixerHelper.setColorMixer(mixer);
    }

    private void registerColorBlends() {
        Context context = getContext();
        boolean isGtsUpdateEnabled = HubUtils.isGtsUpdateEnabled();

        mColorMixerHelper.registerBlend(
                new SingleHubViewColorBlend(
                        PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                        colorScheme -> getBackgroundColor(context, colorScheme),
                        this::setBackgroundColor));

        mColorMixerHelper.registerBlend(
                new SingleHubViewColorBlend(
                        PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                        colorScheme -> {
                            if (isGtsUpdateEnabled) {
                                return HubColors.geTabItemSelectorColor(context, colorScheme);
                            } else {
                                return HubColors.getSelectedIconColor(
                                        context, colorScheme, /* isGtsUpdateEnabled= */ false);
                            }
                        },
                        this::updateSelectedTabIndicatorColor));

        mColorMixerHelper.registerBlend(
                new SingleHubViewColorBlend(
                        PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                        colorScheme -> HubColors.getHairlineColor(context, colorScheme),
                        this::setHairlineColor));

        HubViewColorBlend multiColorBlend =
                new HubViewColorBlend() {
                    @Override
                    public Animator createAnimationForTransition(
                            @HubColorScheme int prevColorScheme,
                            @HubColorScheme int newColorScheme) {
                        @ColorInt
                        int newIconColor = HubColors.getIconColor(context, newColorScheme);
                        @ColorInt
                        int newSelectedIconColor =
                                HubColors.getSelectedIconColor(
                                        context, newColorScheme, isGtsUpdateEnabled);
                        @ColorInt
                        int prevIconColor = HubColors.getIconColor(context, prevColorScheme);
                        @ColorInt
                        int prevSelectedIconColor =
                                HubColors.getSelectedIconColor(
                                        context, prevColorScheme, isGtsUpdateEnabled);
                        Animator animation =
                                createMultiColorBlendAnimation(
                                        PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                                        new int[] {prevIconColor, prevSelectedIconColor},
                                        new int[] {newIconColor, newSelectedIconColor},
                                        colorList -> {
                                            @ColorInt int interpolatedIconColor = colorList[0];
                                            @ColorInt
                                            int interpolatedSelectedIconColor = colorList[1];
                                            updateTabIconTintInternal(
                                                    interpolatedIconColor,
                                                    interpolatedSelectedIconColor);
                                        });
                        animation.setInterpolator(Interpolators.LINEAR_INTERPOLATOR);
                        return animation;
                    }

                    @Override
                    public void updateProgress(
                            @HubColorScheme int startScheme,
                            @HubColorScheme int endScheme,
                            float fraction) {
                        @ColorInt int startIconColor = HubColors.getIconColor(context, startScheme);
                        @ColorInt
                        int startSelectedIconColor =
                                HubColors.getSelectedIconColor(
                                        context, startScheme, isGtsUpdateEnabled);
                        @ColorInt int endIconColor = HubColors.getIconColor(context, endScheme);
                        @ColorInt
                        int endSelectedIconColor =
                                HubColors.getSelectedIconColor(
                                        context, endScheme, isGtsUpdateEnabled);

                        @ColorInt
                        int interpolatedIconColor =
                                ColorUtils.blendColorsMultiply(
                                        startIconColor, endIconColor, fraction);
                        @ColorInt
                        int interpolatedSelectedIconColor =
                                ColorUtils.blendColorsMultiply(
                                        startSelectedIconColor, endSelectedIconColor, fraction);
                        updateTabIconTintInternal(
                                interpolatedIconColor, interpolatedSelectedIconColor);
                    }
                };
        mColorMixerHelper.registerBlend(multiColorBlend);

        mColorMixerHelper.registerBlend(
                new SingleHubViewColorBlend(
                        PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                        colorScheme -> HubColors.getIconColor(context, colorScheme),
                        interpolatedColor -> {
                            ColorStateList iconColor = ColorStateList.valueOf(interpolatedColor);
                            mMenuButton.setImageTintList(iconColor);
                            if (mCloseButton != null) {
                                mCloseButton.setImageTintList(iconColor);
                            }
                        }));

        // We don't want to pass a method reference. Lambdas will ensure we run the most recent
        // setter.
        mColorMixerHelper.registerBlend(
                new SingleHubViewColorBlend(
                        PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                        colorScheme -> HubColors.getBackgroundColor(context, colorScheme),
                        color -> mToolbarOverviewColorSetter.onResult(color)));

        if (isGtsUpdateEnabled) {
            mColorMixerHelper.registerBlend(
                    new SingleHubViewColorBlend(
                            PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                            colorScheme ->
                                    HubColors.getPaneSwitcherBackgroundColor(context, colorScheme),
                            color -> {
                                ColorFilter filter =
                                        new PorterDuffColorFilter(color, PorterDuff.Mode.SRC);
                                mPaneSwitcherCard.getBackground().setColorFilter(filter);
                            }));

            mColorMixerHelper.registerBlend(
                    new SingleHubViewColorBlend(
                            PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                            colorScheme ->
                                    HubColors.getPaneSwitcherTabItemHoverColor(
                                            context, colorScheme),
                            color -> updateTabItemBackgroundColor(context, color)));

            mColorMixerHelper.registerBlend(
                    new SingleHubViewColorBlend(
                            PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                            colorScheme ->
                                    HubColors.getPaneSwitcherTabItemFocusColor(
                                            context, colorScheme),
                            color -> updateTabItemFocusColor(context, color)));
        }
    }

    private void updateSelectedTabIndicatorColor(@ColorInt int color) {
        DrawableCompat.setTint(mPaneSwitcher.getTabSelectedIndicator(), color);
        mSlidingTabIndicator.invalidate();
    }

    private void registerSearchBoxColorBlends() {
        Context context = getContext();

        mColorMixerHelper.registerBlend(
                new SingleHubViewColorBlend(
                        PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                        colorScheme -> HubColors.getSearchBoxHintTextColor(context, colorScheme),
                        mSearchBoxTextView::setHintTextColor));

        GradientDrawable backgroundDrawable =
                (GradientDrawable) mSearchBoxLayout.getBackground().mutate();
        mColorMixerHelper.registerBlend(
                new SingleHubViewColorBlend(
                        PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                        colorScheme -> HubColors.getSearchBoxBgColor(context, colorScheme),
                        backgroundDrawable::setColor));

        mColorMixerHelper.registerBlend(
                new SingleHubViewColorBlend(
                        PANE_COLOR_BLEND_ANIMATION_DURATION_MS,
                        colorScheme -> HubColors.getIconColor(context, colorScheme),
                        this::updateSearchLoupeColor));
    }

    private void updateTabIconTintInternal(
            @ColorInt int iconColor, @ColorInt int selectedIconColor) {
        ColorStateList selectableIconList =
                HubColors.getSelectableIconList(selectedIconColor, iconColor);
        mPaneSwitcher.setTabIconTint(selectableIconList);
    }

    private void updateSearchLoupeColor(@ColorInt int color) {
        ColorStateList colorStateList = ColorStateList.valueOf(color);
        mSearchLoupeView.setImageTintList(colorStateList);
    }

    private void updateTabItemBackgroundColor(Context context, @ColorInt int color) {
        ColorStateList colorStateList =
                HubColors.generateHoveredStateColorStateList(context, color);
        for (int i = 0; i < mPaneSwitcher.getTabCount(); i++) {
            View tabView = getButtonView(i);
            if (tabView != null) {
                GradientDrawable background = (GradientDrawable) tabView.getBackground();
                background.setColor(colorStateList);
            }
        }
    }

    private void updateTabItemFocusColor(Context context, @ColorInt int color) {
        ColorStateList colorStateList = HubColors.generateFocusStrokeColorStateList(color);
        int strokeWidth =
                context.getResources()
                        .getDimensionPixelSize(R.dimen.hub_pane_switcher_tab_stroke_width);
        for (int i = 0; i < mPaneSwitcher.getTabCount(); i++) {
            View tabView = getButtonView(i);
            if (tabView != null) {
                GradientDrawable background = (GradientDrawable) tabView.getBackground();
                background.setStroke(strokeWidth, colorStateList);
            }
        }
    }

    void setButtonLookupConsumer(Callback<PaneButtonLookup> lookupConsumer) {
        lookupConsumer.onResult(this::getButtonView);
    }

    void setSearchBoxVisible(boolean visible) {
        mSearchBoxVisible = visible;
        // While the search box moves with a pane, the final visibility is applied without
        // animation once the transition finishes.
        if (mSearchBoxTransitionOffset != null) return;

        // When manual search box animation is enabled, the visibility is controlled directly
        // by the HubToolbarMediator and HubToolbarViewBinder via the
        // SEARCH_BOX_VISIBILITY_FRACTION property, and no animation is applied here.
        if (mManualSearchBoxAnimation) {
            mSearchBoxLayout.setVisibility(visible ? View.VISIBLE : View.GONE);
            return;
        }

        AnimatorSet hubSearchTransitionAnimation = getHubSearchBoxTransitionAnimation(visible);
        AnimatorListenerAdapter animationListener =
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationStart(Animator animation) {
                        if (visible) {
                            mSearchBoxLayout.setVisibility(View.VISIBLE);
                        }
                    }

                    @Override
                    public void onAnimationEnd(Animator animation) {
                        if (!visible) {
                            mSearchBoxLayout.setVisibility(View.GONE);
                        }
                    }
                };
        hubSearchTransitionAnimation.addListener(animationListener);
        mHubSearchAnimatorHandler.startAnimation(hubSearchTransitionAnimation);
    }

    void setHubSearchEnabledState(boolean enabled) {
        mSearchBoxLayout.setEnabled(enabled);
        mSearchBoxTextView.setEnabled(enabled);
        mSearchLoupeView.setEnabled(enabled);

        // Manually apply disabled alpha since the color is applied programmatically and not through
        // a color state list.
        float alpha = getSearchEnabledStateAlpha();
        mSearchBoxLayout.setAlpha(alpha);
        mSearchBoxTextView.setAlpha(alpha);
        mSearchLoupeView.setAlpha(alpha);
    }

    /** Returns the search box alpha for whether Hub search is enabled. */
    private float getSearchEnabledStateAlpha() {
        if (mSearchBoxLayout.isEnabled()) return 1.0f;

        TypedValue disabledAlpha = new TypedValue();
        getResources()
                .getValue(R.dimen.default_disabled_alpha, disabledAlpha, /* resolveRefs= */ true);
        return disabledAlpha.getFloat();
    }

    void setHairlineVisibility(boolean visible) {
        mHairline.setVisibility(visible ? View.VISIBLE : View.GONE);
    }

    void setHairlineColor(@ColorInt int hairlineColor) {
        mHairline.setImageTintList(ColorStateList.valueOf(hairlineColor));
    }

    void setApplyDelayForSearchBoxAnimation(boolean applyDelay) {
        mApplyDelayForSearchBoxAnimation = applyDelay;
    }

    void setManualSearchBoxAnimation(boolean manual) {
        mManualSearchBoxAnimation = manual;
    }

    void setSearchBoxVisibilityFraction(float fraction) {
        mSearchBoxVisibilityFraction = fraction;
        // The search box stays fully open while it moves with a pane.
        if (!mManualSearchBoxAnimation || mSearchBoxTransitionOffset != null) return;

        applySearchBoxCollapse(fraction);
    }

    private void applySearchBoxCollapse(float fraction) {
        mSearchBoxLayout.setAlpha(fraction * getSearchEnabledStateAlpha());
        mSearchBoxLayout.setPivotY(0);
        mSearchBoxLayout.setScaleY(fraction);
        mSearchBoxLayout.setTranslationY(0);

        // Physical Height Reduction (Reduces the Canvas size).
        int targetHeight =
                Math.max(1, Math.round(mSearchBoxHeightPx * fraction)); // Avoid 0 height.

        ViewGroup.LayoutParams params = mSearchBoxLayout.getLayoutParams();
        if (params.height != targetHeight) {
            params.height = targetHeight;
            mSearchBoxLayout.setLayoutParams(params);
        }
    }

    public void setSearchLoupeVisible(boolean visible) {
        mSearchLoupeView.setVisibility(visible ? View.VISIBLE : View.GONE);
    }

    void setSearchListener(Runnable searchBarListener) {
        mSearchBoxLayout.setOnClickListener(v -> searchBarListener.run());
        mSearchLoupeView.setOnClickListener(v -> searchBarListener.run());
    }

    void setToolbarColorOverviewListener(Callback<Integer> colorSetter) {
        mToolbarOverviewColorSetter = colorSetter;
    }

    void updateIncognitoElements(boolean isIncognito) {
        updateSearchBoxElements(isIncognito);
    }

    private @Nullable View getButtonView(int index) {
        Tab tab = mPaneSwitcher.getTabAt(index);
        return tab == null ? null : tab.view;
    }

    private OnTabSelectedListener makeTabSelectedListener(List<FullButtonData> buttonDataList) {
        return new OnTabSelectedListener() {
            @Override
            public void onTabSelected(Tab tab) {
                if (!mBlockTabSelectionCallback) {
                    buttonDataList.get(tab.getPosition()).onPress(tab.view);
                }
            }

            @Override
            public void onTabUnselected(Tab tab) {}

            @Override
            public void onTabReselected(Tab tab) {}
        };
    }

    private void updateSearchBoxElements(boolean isIncognito) {
        mIsIncognito = isIncognito;

        // Delay the text from changing until the hub search animation is finished to prevent the
        // incorrect text from showing too early on pane toggles.
        if (mApplyDelayForSearchBoxAnimation) {
            mHandler.postDelayed(this::updateSearchBoxHint, PANE_FADE_ANIMATION_DURATION_MS);
        } else {
            updateSearchBoxHint();
        }
    }

    private void updateSearchBoxHint() {
        // During a pane transition, the search box shows the hint of the pane it belongs to.
        @Nullable Boolean transitionIsIncognito = mSearchBoxTransitionIsIncognito;
        boolean isIncognito = transitionIsIncognito != null ? transitionIsIncognito : mIsIncognito;
        @StringRes
        int emptyHintRes =
                isIncognito
                        ? R.string.hub_search_empty_hint_incognito
                        : R.string.hub_search_empty_hint;
        String hint = getContext().getString(emptyHintRes);
        mSearchBoxTextView.setHint(hint);
        mSearchBoxLayout.setContentDescription(hint);
    }

    void setSearchBoxTransitionIsIncognito(@Nullable Boolean isIncognito) {
        mSearchBoxTransitionIsIncognito = isIncognito;
        updateSearchBoxHint();
    }

    void setSearchBoxTransitionOffset(@Nullable Float offset) {
        boolean wasInTransition = mSearchBoxTransitionOffset != null;
        mSearchBoxTransitionOffset = offset;
        if (offset == null) {
            if (wasInTransition) finishSearchBoxTransition();
            return;
        }

        if (!wasInTransition) startSearchBoxTransition();
        // Keep the search box in lockstep with the pane it belongs to.
        int width = getWidth();
        float translationX = offset * width;
        mSearchBoxLayout.setTranslationX(translationX);
        // The hairline closes the search row, so it moves with the pane that owns that row.
        mHairline.setTranslationX(translationX);
        // The toolbar grows to fit the search box. Only paint that extra row behind the pane that
        // owns the search box, so the other pane's content stays visible underneath.
        mBackgroundDrawable.clipSearchRow(
                mActionContainer.getBottom(), translationX, translationX + width);
    }

    private void startSearchBoxTransition() {
        // Snap the search box fully open, replacing any vertical animation or partial collapse.
        mHubSearchAnimatorHandler.forceFinishAnimation();
        applySearchBoxCollapse(1.0f);
        mSearchBoxLayout.setVisibility(View.VISIBLE);
    }

    private void finishSearchBoxTransition() {
        mSearchBoxLayout.setTranslationX(0);
        mHairline.setTranslationX(0);
        mBackgroundDrawable.clearSearchRowClip();
        mSearchBoxLayout.setVisibility(mSearchBoxVisible ? View.VISIBLE : View.GONE);
        // A pinned tabs reveal shows a hidden search box before its first fraction arrives, so a
        // hidden search box must drop the snap open as well.
        if (mManualSearchBoxAnimation || !mSearchBoxVisible) {
            applySearchBoxCollapse(mSearchBoxVisibilityFraction);
        }
    }

    AnimatorSet getHubSearchBoxTransitionAnimation(boolean visible) {
        // Reset the search box height to its default for regular transitions.
        // This is necessary because manual animation might have adjusted its height.
        ViewGroup.LayoutParams layoutParams = mSearchBoxLayout.getLayoutParams();
        layoutParams.height = mSearchBoxHeightPx;
        mSearchBoxLayout.setLayoutParams(layoutParams);

        AnimatorSet transitionAnimator = new AnimatorSet();

        float fadeAlphaFrom = visible ? 0 : 1;
        float fadeAlphaTo = visible ? 1 : 0;
        Animator fade =
                ObjectAnimator.ofFloat(mSearchBoxLayout, View.ALPHA, fadeAlphaFrom, fadeAlphaTo);

        Animator primaryAnimator;
        primaryAnimator = createSquishAnimation(visible);

        transitionAnimator.play(primaryAnimator).with(fade);
        transitionAnimator.setDuration(PANE_FADE_ANIMATION_DURATION_MS);

        return transitionAnimator;
    }

    private Animator createSquishAnimation(boolean visible) {
        mSearchBoxLayout.setPivotY(0);
        float scaleYFrom = visible ? 0f : 1f;
        float scaleYTo = visible ? 1f : 0f;
        return ObjectAnimator.ofFloat(mSearchBoxLayout, View.SCALE_Y, scaleYFrom, scaleYTo);
    }

    private GradientDrawable buildBackgroundDrawableForTab() {
        int radius = getResources().getDimensionPixelSize(R.dimen.hub_pane_switcher_tab_radius);
        GradientDrawable hoverDrawable = new GradientDrawable();

        hoverDrawable.setShape(GradientDrawable.RECTANGLE);
        hoverDrawable.setCornerRadius(radius);
        return hoverDrawable;
    }

    private @ColorInt int getBackgroundColor(Context context, @HubColorScheme int colorScheme) {
        boolean isXrFullSpaceMode =
                mXrSpaceModeObservableSupplier != null && mXrSpaceModeObservableSupplier.get();
        return HubColors.getBackgroundColor(context, colorScheme, isXrFullSpaceMode);
    }

    public void setXrSpaceModeObservableSupplier(
            NonNullObservableSupplier<Boolean> xrSpaceModeObservableSupplier) {
        mXrSpaceModeObservableSupplier = xrSpaceModeObservableSupplier;
        HubColors.setXrSpaceModeObservableSupplier(xrSpaceModeObservableSupplier);
    }

    public void destroy() {
        mHubSearchAnimatorHandler.forceFinishAnimation();
        mColorMixerHelper.destroy();
        mHandler.removeCallbacksAndMessages(null);
        if (mOnTabSelectedListener != null) {
            mPaneSwitcher.removeOnTabSelectedListener(mOnTabSelectedListener);
            mOnTabSelectedListener = null;
        }
    }
}
