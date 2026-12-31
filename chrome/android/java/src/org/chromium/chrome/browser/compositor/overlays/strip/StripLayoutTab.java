// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.overlays.strip;

import static org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil.FOLIO_FOOT_LENGTH_DP;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.content.Context;
import android.content.res.Resources;
import android.content.res.TypedArray;
import android.graphics.Rect;
import android.graphics.RectF;
import android.util.FloatProperty;
import android.util.Size;

import androidx.annotation.ColorInt;
import androidx.annotation.ColorRes;
import androidx.annotation.DrawableRes;
import androidx.annotation.StringRes;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ContextUtils;
import org.chromium.base.ObserverList;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.layouts.LayoutUpdateHost;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton;
import org.chromium.chrome.browser.compositor.layouts.components.CompositorButton.ButtonType;
import org.chromium.chrome.browser.compositor.layouts.components.TintedCompositorButton;
import org.chromium.chrome.browser.compositor.overlays.strip.StripLayoutTabDelegate.VisualState;
import org.chromium.chrome.browser.compositor.overlays.strip.TabLoadTracker.TabLoadTrackerCallback;
import org.chromium.chrome.browser.layouts.animation.CompositorAnimator;
import org.chromium.chrome.browser.layouts.components.VirtualView;
import org.chromium.chrome.browser.tab.SplitViewPosition;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tasks.tab_management.TabAlertUtils;
import org.chromium.chrome.browser.tasks.tab_management.TabUiThemeUtil;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.tabs.TabAlert;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.util.MotionEventUtils;
import org.chromium.ui.util.StyleUtils;

import java.util.List;

/**
 * {@link StripLayoutTab} is used to keep track of the strip position and rendering information for
 * a particular tab so it can draw itself onto the GL canvas.
 */
@NullMarked
public class StripLayoutTab extends StripLayoutView {
    /** An observer interface for StripLayoutTab. */
    public interface Observer {
        /**
         * @param newVisibility Whether the StripLayoutTab is visible.
         */
        void onVisibilityChanged(boolean newVisibility);
    }

    /** A property for animations to use for changing the Y offset of the tab. */
    public static final FloatProperty<StripLayoutTab> Y_OFFSET =
            new FloatProperty<>("offsetY") {
                @Override
                public void setValue(StripLayoutTab object, float value) {
                    object.setOffsetY(value);
                }

                @Override
                public Float get(StripLayoutTab object) {
                    return object.getOffsetY();
                }
            };

    /** A property for animations to use for changing the bottom margin of the tab. */
    public static final FloatProperty<StripLayoutTab> BOTTOM_MARGIN =
            new FloatProperty<>("bottomMargin") {
                @Override
                public void setValue(StripLayoutTab object, float value) {
                    object.setBottomMargin(value);
                }

                @Override
                public Float get(StripLayoutTab object) {
                    return object.getBottomMargin();
                }
            };

    /** A property for animations to use for changing the opacity of the tab. */
    public static final FloatProperty<StripLayoutTab> OPACITY =
            new FloatProperty<>("opacity") {
                @Override
                public void setValue(StripLayoutTab object, float value) {
                    object.setContainerOpacity(value);
                }

                @Override
                public Float get(StripLayoutTab object) {
                    return object.getContainerOpacity();
                }
            };

    /** A property for animations to use for changing the Glic underline opacity. */
    public static final FloatProperty<StripLayoutTab> UNDERLINE_OPACITY =
            new FloatProperty<>("underlineOpacity") {
                @Override
                public void setValue(StripLayoutTab object, float value) {
                    object.mUnderlineOpacity = value;
                }

                @Override
                public Float get(StripLayoutTab object) {
                    return object.getUnderlineOpacity();
                }
            };

    /**
     * A property for animations to use for changing the Glic underline shimmer offset. The shimmer
     * offset drives a left-to-right "wave/shimmer" effect where parts of the underline dynamically
     * get lighter or darker.
     */
    public static final FloatProperty<StripLayoutTab> UNDERLINE_SHIMMER_OFFSET =
            new FloatProperty<>("underlineShimmerOffset") {
                @Override
                public void setValue(StripLayoutTab object, float value) {
                    object.mUnderlineShimmerOffset = value;
                }

                @Override
                public Float get(StripLayoutTab object) {
                    return object.getUnderlineShimmerOffset();
                }
            };

    // Animation/Timer Constants
    private static final int ANIM_TAB_CLOSE_BUTTON_FADE_MS = 150;
    private static final int ANIM_UNDERLINE_RAMP_UP_MS = 500;
    private static final int ANIM_UNDERLINE_RAMP_DOWN_MS = 200;
    private static final int ANIM_UNDERLINE_SHIMMER_CYCLE_MS = 3000;

    // Close Button Constants
    // Close button padding value comes from the built-in padding in the source png.
    private static final int CLOSE_BUTTON_PADDING_DESKTOP_DP = 5;
    private static final int CLOSE_BUTTON_PADDING_DP = 7;
    private static final int CLOSE_BUTTON_EXTRA_OFFSET_DESKTOP_DP = 3;
    // 7dp(ContentOffsetY) - (20dp(Close button height) - 20dp(Divider height)) / 2 + 2dp(TabDrawY)
    // = 9dp.
    private static final int CLOSE_BUTTON_OFFSET_Y_DESKTOP_DP = 9;

    // Strip Tab Offset Constants
    protected static final float TOP_MARGIN_DP = 2.f;
    private static final float FOLIO_CONTENT_OFFSET_Y = 8.f;
    private static final int TAB_TOUCH_TARGET_END_OFFSET_X_DP = 12;
    // Adjacent tabs overlap by TAB_OVERLAP_WIDTH_DP (28dp). Splitting that overlap evenly (matching
    // WML's GetTabOverlap() / 2) places the inner seam at the overlap midpoint so START and END
    // touch targets, containers, and anchor rects meet with zero gap in both LTR and RTL.
    public static final float SPLIT_SEAM_INSET_DP = StripLayoutUtils.TAB_OVERLAP_WIDTH_DP / 2.f;
    public static final float SPLIT_SEAM_DIVIDER_WIDTH_DP = 1.f;

    // Visibility Constants.
    public static final float FAVICON_WIDTH = 16.f;
    private static final float CONTENT_PADDING_MARGIN_DP = 10.f;
    private static final float CONTENT_PADDING_X = FOLIO_FOOT_LENGTH_DP + CONTENT_PADDING_MARGIN_DP;
    protected static final float MIN_WIDTH = FAVICON_WIDTH + (FOLIO_FOOT_LENGTH_DP * 2);
    private static final float WIDTH_TO_HIDE_ICON = 86.f;

    // Alert Indicator Constants.
    @VisibleForTesting static final float ALERT_INDICATOR_WIDTH = 16.f;
    @VisibleForTesting static final float DYNAMIC_GLIC_ACTUATION_INDICATOR_WIDTH = 14.f;
    private static final float ALERT_INDICATOR_OVERLAY_WIDTH = 24.f;
    // Spacing between the alert indicator and the close button.
    private static final float ALERT_INDICATOR_TO_CLOSE_BUTTON_SPACING_DP = 12.f;
    // The alert indicator icon has internal padding of approx 2dp when scaled to 16dp.
    private static final float ALERT_INDICATOR_INTERNAL_PADDING_DP = 2.f;
    // We want the visual gap between title and alert indicator to be the same as the visual gap
    // between title and close button (which is CLOSE_BUTTON_PADDING_DP).
    private static final float TITLE_TO_ALERT_INDICATOR_SPACING_DP =
            getCloseButtonPadding() - ALERT_INDICATOR_INTERNAL_PADDING_DP;
    private static final float WIDTH_TO_HIDE_FAVICON_FOR_ALERT_INDICATOR =
            WIDTH_TO_HIDE_ICON
                    + ALERT_INDICATOR_WIDTH
                    + (ALERT_INDICATOR_TO_CLOSE_BUTTON_SPACING_DP
                            - getCloseButtonPadding()
                            - ALERT_INDICATOR_INTERNAL_PADDING_DP);

    // Tab Underline Constants
    public static final float TAB_UNDERLINE_THICKNESS_DP = 2.f;
    public static final float TAB_UNDERLINE_CORNER_RADIUS_DP = TAB_UNDERLINE_THICKNESS_DP / 2;
    // Used to ensure a 2dp gap between tab group underline and Glic underline.
    public static final float TAB_UNDERLINE_BOTTOM_MARGIN_DP =
            StripLayoutGroupTitle.BOTTOM_INDICATOR_HEIGHT_DP + 2.f;

    // Divider Constants
    private static final int DIVIDER_OFFSET_X = 13;

    private static final int UNINITIALIZED_VISUAL_STATE = -1;

    // Tab's ID this view refers to.
    private int mTabId;

    private final TabLoadTracker mLoadTracker;
    private final LayoutUpdateHost mUpdateHost;
    private final Size mCloseButtonSize;
    private TintedCompositorButton mCloseButton;

    private boolean mIsActivated;
    private boolean mIsPinned;
    private boolean mIsHovered;
    private boolean mIsMultiSelected;
    private @Nullable SplitTabId mSplitTabId;
    private @SplitViewPosition int mSplitViewPosition = SplitViewPosition.NONE;
    private boolean mCanShowCloseButton = true;
    private boolean mFolioAttached = true;
    private boolean mStartDividerVisible;
    private boolean mEndDividerVisible;
    private boolean mForceHideEndDivider;
    private float mBottomMargin;
    private float mContainerOpacity;
    private @Nullable CompositorAnimator mContainerOpacityAnimator;
    private @TabAlert int mAlertState;
    private float mAlertIndicatorOverlayRotation;
    private boolean mIsUnderlined;
    // The offset of the left-to-right wave/shimmer effect on the tab underline (from 0.f to 1.f).
    private float mUnderlineShimmerOffset;
    private float mUnderlineOpacity;
    private @Nullable CompositorAnimator mUnderlineOpacityAnimator;
    private @Nullable CompositorAnimator mUnderlineShimmerAnimator;

    // For avoiding unnecessary accessibility description updates.
    private @Nullable String mCachedA11yDescriptionTitle;
    private @StringRes int mCachedA11yTabstripIdentifierResId;

    // Startup parameters
    private boolean mIsPlaceholder;

    private boolean mShowingCloseButton = true;

    // Content Animations
    private @Nullable CompositorAnimator mButtonOpacityAnimator;

    private float mLoadingSpinnerRotationDegrees;

    // Preallocated
    private final RectF mClosePlacement = new RectF();

    private @Nullable ObserverList<Observer> mObservers;

    private @VisualState int mVisualState = VisualState.NORMAL;

    private int mCachedTintVisualState = UNINITIALIZED_VISUAL_STATE;
    private @ColorInt int mCachedTint;
    private boolean mHasCachedDividerTint;
    private @ColorInt int mCachedDividerTint;

    /**
     * Create a {@link StripLayoutTab} that represents the {@link Tab} with an id of {@code id}.
     *
     * @param context An Android context for accessing system resources.
     * @param id The id of the {@link Tab} to visually represent.
     * @param clickHandler Handles clicks on this {@link StripLayoutTab}.
     * @param longClickHandler Handles long clicks on this {@link StripLayoutTab}.
     * @param keyboardFocusHandler Handles keyboard focus gain/loss on this {@link StripLayoutTab}.
     * @param accessibilityFocusHandler Handles accessibility focus on this {@link StripLayoutTab}.
     * @param loadTrackerCallback The {@link TabLoadTrackerCallback} to be notified of loading state
     *     changes.
     * @param updateHost The {@link LayoutUpdateHost}.
     * @param incognito Whether or not this layout tab is incognito.
     * @param isPinned Whether or not this tab is pinned.
     * @param alertState The {@link TabAlert} state of the tab.
     */
    public StripLayoutTab(
            Context context,
            int id,
            StripLayoutViewOnClickHandler clickHandler,
            @Nullable StripLayoutViewOnLongClickHandler longClickHandler,
            StripLayoutViewOnKeyboardFocusHandler keyboardFocusHandler,
            StripLayoutViewOnAccessibilityFocusHandler accessibilityFocusHandler,
            TabLoadTrackerCallback loadTrackerCallback,
            LayoutUpdateHost updateHost,
            boolean incognito,
            boolean isPinned,
            @TabAlert int alertState) {
        super(
                incognito,
                clickHandler,
                longClickHandler,
                keyboardFocusHandler,
                accessibilityFocusHandler,
                context);
        mTabId = id;
        mAlertState = alertState;
        mIsPinned = isPinned;
        mLoadTracker = new TabLoadTracker(id, loadTrackerCallback);
        mUpdateHost = updateHost;
        mCloseButton =
                new TintedCompositorButton(
                        context,
                        incognito,
                        ButtonType.TAB_CLOSE,
                        /* parentView= */ this,
                        /* width= */ 0,
                        /* height= */ 0,
                        /* tooltipHandler= */ null,
                        clickHandler,
                        keyboardFocusHandler,
                        StyleUtils.shouldApplyDesktopDensity()
                                ? R.drawable.ic_tab_close_tabstrip_20dp
                                : R.drawable.ic_tab_close_tabstrip_24dp,
                        StyleUtils.shouldApplyDesktopDensity()
                                ? R.drawable.tab_close_button_bg_20dp
                                : R.drawable.tab_close_button_bg_24dp,
                        /* clickSlopDp= */ 0f,
                        /* hasLongClickAction= */ true);
        mCloseButton.setOnLongClickHandler(longClickHandler);

        @ColorRes
        int iconTintRes =
                incognito ? R.color.default_icon_color_light : R.color.default_icon_color_tint_list;
        @ColorRes
        int bgTintRes =
                incognito
                        ? R.color.tab_strip_close_bg_incognito_tint_list
                        : R.color.tab_strip_close_bg_tint_list;
        mCloseButton.setTint(context.getColor(iconTintRes));
        mCloseButton.setBackgroundTint(context.getColorStateList(bgTintRes));

        mCloseButtonSize = getCloseButtonSize();
        resetCloseRect();
        updateTouchTargetInsetsX();
    }

    /**
     * Sets the activated state for this tab.
     *
     * @param isActivated Whether the tab is activated.
     */
    public void setIsActivated(boolean isActivated) {
        mIsActivated = isActivated;
    }

    /** Gets the activated state for this tab. */
    public boolean getIsActivated() {
        return mIsActivated;
    }

    /**
     * Sets the hovered state for this tab.
     *
     * @param isHovered Whether the tab is hovered.
     */
    public void setIsHovered(boolean isHovered) {
        mIsHovered = isHovered;
    }

    /** Gets the hovered state for this tab. */
    public boolean getIsHovered() {
        return mIsHovered;
    }

    /** Sets the {@link VisualState} for this tab. */
    public void setVisualState(@VisualState int visualState) {
        mVisualState = visualState;
    }

    /** Gets the {@link VisualState} for this tab. */
    public int getVisualState() {
        return mVisualState;
    }

    /**
     * Sets the multi-selected state for this tab.
     *
     * @param isMultiSelected whether this tab is multi-selected. ie, Ctrl Clicked or Shift Clicked.
     */
    public void setIsMultiSelected(boolean isMultiSelected) {
        mIsMultiSelected = isMultiSelected;
    }

    /** gets the multi-selected state of this tab */
    public boolean getIsMultiSelected() {
        return mIsMultiSelected;
    }

    /**
     * Sets whether this tab has been pinned.
     *
     * @param isPinned whether this tab has been pinned.
     */
    public void setIsPinned(boolean isPinned) {
        mIsPinned = isPinned;
    }

    /** Gets whether this tab has been pinned */
    public boolean getIsPinned() {
        return mIsPinned;
    }

    /* package */ void setAlertState(@TabAlert int alertState) {
        mAlertState = alertState;
    }

    /**
     * Returns the {@link TabAlert} state of this tab, or {@link TabAlert#NONE} if no alert is
     * active.
     */
    public @TabAlert int getAlertState() {
        return mAlertState;
    }

    /** Returns the width of the alert indicator overlay. */
    public float getAlertIndicatorOverlayWidth() {
        return ALERT_INDICATOR_OVERLAY_WIDTH;
    }

    /** Returns the rotation of the alert indicator overlay. */
    public float getAlertIndicatorOverlayRotation() {
        return mAlertIndicatorOverlayRotation;
    }

    /**
     * Adds rotation to the alert indicator overlay.
     *
     * @param degrees The degrees to add to the rotation.
     */
    public void addAlertIndicatorOverlayRotation(float degrees) {
        mAlertIndicatorOverlayRotation = (mAlertIndicatorOverlayRotation + degrees) % 1080;
    }

    /** Returns whether an alert indicator should be shown. */
    public boolean shouldShowAlertIndicator() {
        if (mAlertState == TabAlert.GLIC_ACCESSING
                || mAlertState == TabAlert.GLIC_SHARING
                || mAlertState == TabAlert.AI_MODE_SHARING) {
            // Tab underlines replace the alert indicator for Glic accessing and sharing states on
            // the tab strip.
            return false;
        }
        boolean hasSpace =
                mCloseButton.getOpacity() == 0.f
                        || getWidth() > WIDTH_TO_HIDE_ICON - getHorizontalPaddingReduction();
        return TabAlertUtils.getTabAlertDrawable(mAlertState) != Resources.ID_NULL && hasSpace;
    }

    /** Returns the resource ID of the alert indicator to show. */
    public @DrawableRes int getAlertIndicatorRes() {
        if (!shouldShowAlertIndicator()) {
            return Resources.ID_NULL;
        }
        return TabAlertUtils.getTabAlertDrawable(mAlertState);
    }

    /** Returns the tint color for the active alert indicator. */
    public @ColorInt int getAlertIndicatorTint() {
        return TabAlertUtils.getTabAlertTintColor(
                mContext, mAlertState, getCloseButton().getTint());
    }

    /** Returns the resource ID of the alert indicator overlay to show. */
    public @DrawableRes int getAlertIndicatorOverlayRes() {
        if (mAlertState == TabAlert.ACTOR_ACCESSING) {
            return R.drawable.tab_indicator_spinner;
        }
        return Resources.ID_NULL;
    }

    /**
     * Sets whether this tab is underlined, with optional opacity and motion animations.
     *
     * @param isUnderlined whether this tab is underlined.
     */
    public void setIsUnderlined(boolean isUnderlined) {
        if (mIsUnderlined == isUnderlined) return;
        mIsUnderlined = isUnderlined;

        if (mUnderlineOpacityAnimator != null) {
            mUnderlineOpacityAnimator.cancel();
        }
        if (mUnderlineShimmerAnimator != null) {
            mUnderlineShimmerAnimator.cancel();
        }

        float targetOpacity = isUnderlined ? 1.0f : 0.0f;
        if (!AccessibilityState.prefersReducedMotion()) {
            // 1. Opacity Transition
            int duration = isUnderlined ? ANIM_UNDERLINE_RAMP_UP_MS : ANIM_UNDERLINE_RAMP_DOWN_MS;
            mUnderlineOpacityAnimator =
                    CompositorAnimator.ofFloatProperty(
                            mUpdateHost.getAnimationHandler(),
                            this,
                            UNDERLINE_OPACITY,
                            mUnderlineOpacity,
                            targetOpacity,
                            duration);
            mUnderlineOpacityAnimator.start();

            // 2. Motion Transition
            if (isUnderlined) {
                if (mUnderlineShimmerAnimator == null) {
                    mUnderlineShimmerAnimator =
                            CompositorAnimator.ofFloatProperty(
                                    mUpdateHost.getAnimationHandler(),
                                    this,
                                    UNDERLINE_SHIMMER_OFFSET,
                                    0.0f,
                                    1.0f,
                                    ANIM_UNDERLINE_SHIMMER_CYCLE_MS);
                }
                mUnderlineShimmerAnimator.start();
            }
        } else {
            mUnderlineOpacity = targetOpacity;
            mUnderlineShimmerOffset = 0.0f;
            mUpdateHost.requestUpdate();
        }
    }

    /** Retriggers the underline animation cycle. */
    public void resetUnderlineAnimationCycle() {
        if (mIsUnderlined
                && mUnderlineShimmerAnimator != null
                && !AccessibilityState.prefersReducedMotion()) {
            mUnderlineShimmerAnimator.cancel();
            mUnderlineShimmerAnimator.start();
        }
    }

    /**
     * Returns the fraction (from 0.f to 1.f) of how opaque the Glic underline should be.
     *
     * @return The underline opacity.
     */
    public float getUnderlineOpacity() {
        return mUnderlineOpacity;
    }

    /**
     * Returns the shimmer offset (from 0.f to 1.f) of the Glic underline.
     *
     * @return The underline shimmer offset.
     */
    public float getUnderlineShimmerOffset() {
        return mUnderlineShimmerOffset;
    }

    /** Gets whether this tab is underlined. */
    public boolean isUnderlinedForTesting() {
        return mIsUnderlined;
    }

    /**
     * @param observer The observer to add.
     */
    @VisibleForTesting
    public void addObserver(Observer observer) {
        if (mObservers == null) {
            mObservers = new ObserverList<>();
        }
        mObservers.addObserver(observer);
    }

    /**
     * @param observer The observer to remove.
     */
    public void removeObserver(Observer observer) {
        if (mObservers != null) {
            mObservers.removeObserver(observer);
        }
    }

    @Override
    public void getVirtualViews(List<VirtualView> views) {
        if (isCollapsed() || isDying()) return;
        super.getVirtualViews(views);
        if (mShowingCloseButton || mIsActivated) mCloseButton.getVirtualViews(views);
    }

    @Override
    public int getVirtualViewPriority() {
        // Pinned tabs are foregrounded, meaning they show above all other views, so HIGH priority.
        if (mIsPinned) return VirtualViewPriority.HIGH;
        // Shows beneath the foregrounded buttons when scrolling offscreen, beneath groups when the
        // group is collapsed, and beneath the tab's close button, so LOW priority.
        return VirtualViewPriority.LOW;
    }

    /**
     * Set strip tab and close button accessibility description.
     *
     * @param description A description for accessibility events.
     * @param title The title of the tab.
     * @param newA11yTabstripIdentifierResId The String resource ID the description uses.
     */
    public void setAccessibilityDescription(
            String description,
            @Nullable String title,
            @StringRes int newA11yTabstripIdentifierResId) {
        super.setAccessibilityDescription(description);
        String closeButtonDescription =
                ContextUtils.getApplicationContext()
                        .getString(R.string.accessibility_tabstrip_btn_close_tab, title);
        mCloseButton.setAccessibilityDescription(closeButtonDescription);

        // Cache the title + resource ID used to create this description so we can avoid unnecessary
        // updates.
        mCachedA11yDescriptionTitle = title;
        mCachedA11yTabstripIdentifierResId = newA11yTabstripIdentifierResId;
    }

    /**
     * @param newTitle The title that would be used in the new accessibility description.
     * @param newA11yTabstripIdentifierResId The String resource ID the description would use.
     * @return True if the accessibility description should be updated, false if the resulting
     *     description would match the current description.
     */
    public boolean needsAccessibilityDescriptionUpdate(
            @Nullable String newTitle, @StringRes int newA11yTabstripIdentifierResId) {
        if (mCachedA11yTabstripIdentifierResId != newA11yTabstripIdentifierResId) {
            // A different resource ID was used to create the description.
            return true;
        }
        if (mCachedA11yDescriptionTitle != null && newTitle == null) {
            // Going from non-null title to null title.
            return true;
        }
        if (newTitle != null && !newTitle.equals(mCachedA11yDescriptionTitle)) {
            // Going from non-null title to some other title (may even be null).
            return true;
        }
        // The page title is the same as before and the resource ID we'd use to construct the
        // a11y description is the same, so no need to update it.
        return false;
    }

    @Override
    public boolean checkClickedOrHovered(float x, float y) {
        // Since both the close button as well as the tab inhabit the same coordinates, the tab
        // should not consider itself hit if the close button is also hit, since it is on top.
        if (checkCloseHitTest(x, y)) return false;
        return super.checkClickedOrHovered(x, y);
    }

    /**
     * Marks if tab container is attached to the toolbar for the Tab Strip Redesign folio treatment.
     *
     * @param folioAttached Whether the tab should be attached or not.
     */
    public void setFolioAttached(boolean folioAttached) {
        mFolioAttached = folioAttached;
    }

    public boolean getFolioAttached() {
        return mFolioAttached;
    }

    void setCloseButtonForTesting(TintedCompositorButton closeButton) {
        mCloseButton = closeButton;
    }

    void setShowingCloseButtonForTesting(boolean showingCloseButton) {
        mShowingCloseButton = showingCloseButton;
    }

    /** Sets the id of the {@link Tab} this {@link StripLayoutTab} represents. */
    public void setTabId(int id) {
        mTabId = id;
    }

    /** Returns the id of the {@link Tab} this {@link StripLayoutTab} represents. */
    public int getTabId() {
        return mTabId;
    }

    /** Returns the Android resource that represents the tab background. */
    public @DrawableRes int getResourceId() {
        if (!mFolioAttached || mIsPlaceholder) {
            return TabUiThemeUtil.getDetachedResource();
        } else {
            return TabUiThemeUtil.getTabResource();
        }
    }

    /** Returns the Android resource that represents the tab outline. */
    public @DrawableRes int getOutlineResourceId() {
        return R.drawable.tab_group_outline;
    }

    /** Returns the Android resource that represents the tab divider. */
    public @DrawableRes int getDividerResourceId() {
        return R.drawable.bg_tabstrip_tab_divider;
    }

    /**
     * Gets the tint color for the tab background based on its current VisualState.
     *
     * @return The tint color resource that represents the tab background.
     */
    public @ColorInt int getTint() {
        if (mCachedTintVisualState == mVisualState) {
            return mCachedTint;
        }
        boolean isIncognito = isIncognito();
        @ColorInt int tint;
        switch (mVisualState) {
            case VisualState.ACTIVATED_HOVERED:
            case VisualState.ACTIVATED:
                tint = TabUiThemeUtil.getTabStripSelectedTabColor(mContext, isIncognito);
                break;
            case VisualState.NON_DRAG_REORDERING:
                tint = TabUiThemeUtil.getTabStripBackgroundColor(mContext, isIncognito);
                break;
            case VisualState.MULTISELECT_HOVERED:
                tint =
                        TabUiThemeUtil.getTabStripMultiSelectedHoveredTabColor(
                                mContext, isIncognito);
                break;
            case VisualState.MULTISELECT:
                tint = TabUiThemeUtil.getTabStripMultiSelectedTabColor(mContext, isIncognito);
                break;
            case VisualState.HOVERED:
                tint = TabUiThemeUtil.getHoveredTabContainerColor(mContext, isIncognito);
                break;
            case VisualState.PLACEHOLDER:
                tint = TabUiThemeUtil.getTabStripStartupContainerColor(mContext);
                break;
            case VisualState.NORMAL:
                tint = ChromeColors.getDefaultBgColor(mContext, isIncognito);
                break;
            default:
                assert false : "Invalid Visual State";
                return -1;
        }
        mCachedTint = tint;
        mCachedTintVisualState = mVisualState;
        return mCachedTint;
    }

    /** Returns the tint color resource for the tab divider. */
    public @ColorInt int getDividerTint() {
        if (!mHasCachedDividerTint) {
            mCachedDividerTint = TabUiThemeUtil.getDividerTint(mContext, isIncognito());
            mHasCachedDividerTint = true;
        }
        return mCachedDividerTint;
    }

    /**
     * @param visible Visibility of tab's start divider.
     */
    public void setStartDividerVisible(boolean visible) {
        mStartDividerVisible = visible;
    }

    /** Returns visibility of tab's start divider. */
    public boolean isStartDividerVisible() {
        return mStartDividerVisible;
    }

    /**
     * @param visible Visibility of end divider.
     */
    public void setEndDividerVisible(boolean visible) {
        mEndDividerVisible = visible;
    }

    /** Returns visibility of tab's end divider. */
    public boolean isEndDividerVisible() {
        return mEndDividerVisible;
    }

    /** Sets if the end divider will be forced hidden for group reorder. */
    public void setForceHideEndDivider(boolean forceHide) {
        mForceHideEndDivider = forceHide;
    }

    /** Returns {@code true} if the end divider will be forced hidden for group reorder. */
    boolean shouldForceHideEndDivider() {
        return mForceHideEndDivider;
    }

    @Override
    public void onVisibilityChanged(boolean newVisibility) {
        if (!newVisibility) {
            // TODO(crbug.com/358205243): Re-build the bitmaps if the tab becomes visible here.
            mUpdateHost.releaseResourcesForTab(mTabId);
        }

        if (mObservers != null) {
            for (Observer observer : mObservers) {
                observer.onVisibilityChanged(isVisible());
            }
        }
    }

    @Override
    public void setIncognito(boolean incognito) {
        assert false : "Incognito state of a tab cannot change";
    }

    /** Returns whether or not this tab should be visually represented as loading. */
    public boolean isLoading() {
        return mLoadTracker.isLoading();
    }

    /** Returns the rotation of the loading spinner in degrees. */
    public float getLoadingSpinnerRotation() {
        return mLoadingSpinnerRotationDegrees;
    }

    /**
     * Additive spinner rotation update.
     *
     * @param rotation The amount to rotate the spinner by in degrees.
     */
    public void addLoadingSpinnerRotation(float rotation) {
        mLoadingSpinnerRotationDegrees = (mLoadingSpinnerRotationDegrees + rotation) % 1080;
    }

    /** Called when this tab has started loading resources. */
    public void loadingStarted() {
        mLoadTracker.loadingStarted();
    }

    /** Called when this tab has finished loading resources. */
    public void loadingFinished() {
        mLoadTracker.loadingFinished();
    }

    /** Sets the Split View ID associated with this tab, or {@code null} if not split. */
    public void setSplitTabId(@Nullable SplitTabId splitTabId) {
        mSplitTabId = splitTabId;
        if (splitTabId == null && mSplitViewPosition != SplitViewPosition.NONE) {
            setSplitViewPosition(SplitViewPosition.NONE);
        }
    }

    /** Returns the Split View ID associated with this tab, or {@code null} if not split. */
    public @Nullable SplitTabId getSplitTabId() {
        return mSplitTabId;
    }

    /** Returns whether this tab belongs to a Split View. */
    public boolean isSplit() {
        return mSplitTabId != null;
    }

    /** Sets the {@link SplitViewPosition} of this tab within a Split View. */
    public void setSplitViewPosition(@SplitViewPosition int splitViewPosition) {
        if (mSplitViewPosition == splitViewPosition) return;
        mSplitViewPosition = splitViewPosition;
        resetCloseRect();
        updateTouchTargetInsetsX();
    }

    /** Returns the {@link SplitViewPosition} of this tab within a Split View. */
    public @SplitViewPosition int getSplitViewPosition() {
        return mSplitViewPosition;
    }

    /**
     * @param opacity The fraction (from 0.f to 1.f) of how opaque the tab container should be.
     */
    void setContainerOpacity(float opacity) {
        mContainerOpacity = opacity;
    }

    /** Returns the fraction (from 0.f to 1.f) of how opaque the tab container should be. */
    public float getContainerOpacity() {
        return mContainerOpacity;
    }

    /** Cancels any running container opacity animation, tracks {@code animator}, and starts it. */
    void startContainerOpacityAnimation(CompositorAnimator animator) {
        cancelContainerOpacityAnimation();
        mContainerOpacityAnimator = animator;
        animator.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationEnd(Animator animation) {
                        if (mContainerOpacityAnimator == animation) {
                            mContainerOpacityAnimator = null;
                        }
                    }
                });
        animator.start();
    }

    /** Cancels any running container opacity animation without snapping to its end value. */
    void cancelContainerOpacityAnimation() {
        if (mContainerOpacityAnimator != null) {
            mContainerOpacityAnimator.cancel();
            mContainerOpacityAnimator = null;
        }
    }

    /** Returns how far to vertically offset the tab content. */
    public static float getContentOffsetY() {
        return FOLIO_CONTENT_OFFSET_Y - (TOP_MARGIN_DP / 2);
    }

    /** Returns the trailing offset for the tab divider. */
    public float getDividerOffsetX() {
        return DIVIDER_OFFSET_X;
    }

    /**
     * @param bottomMargin How far to offset the bottom of the tab container from the toolbar.
     */
    public void setBottomMargin(float bottomMargin) {
        mBottomMargin = bottomMargin;
    }

    /** Returns how far to offset the bottom of the tab container from the toolbar. */
    public float getBottomMargin() {
        return mBottomMargin;
    }

    /** Returns how far to offset the top of the tab container from the top of the tab strip. */
    public static float getTopMargin() {
        return TOP_MARGIN_DP;
    }

    /** Returns the leading horizontal padding between the start edge of a tab and its contents. */
    public float getContentPaddingStart() {
        return getContainerStartInset() + CONTENT_PADDING_MARGIN_DP;
    }

    /** Returns the trailing horizontal padding between the end edge of a tab and its contents. */
    public float getContentPaddingEnd() {
        return getContainerEndInset() + CONTENT_PADDING_MARGIN_DP;
    }

    /**
     * Returns how much less total horizontal padding this tab uses compared to a normal tab's
     * symmetric padding.
     */
    public float getHorizontalPaddingReduction() {
        return (CONTENT_PADDING_X * 2) - getContentPaddingStart() - getContentPaddingEnd();
    }

    /** Returns the leading horizontal inset for this tab's container bounds in DP. */
    float getContainerStartInset() {
        return mSplitViewPosition == SplitViewPosition.END
                ? SPLIT_SEAM_INSET_DP
                : FOLIO_FOOT_LENGTH_DP;
    }

    /** Returns the trailing horizontal inset for this tab's container bounds in DP. */
    float getContainerEndInset() {
        return mSplitViewPosition == SplitViewPosition.START
                ? SPLIT_SEAM_INSET_DP
                : FOLIO_FOOT_LENGTH_DP;
    }

    /** Returns the size of the tab favicon. */
    public float getFaviconSize() {
        return FAVICON_WIDTH;
    }

    /**
     * @param show Whether or not the close button is allowed to be shown.
     * @param animate Whether or not to animate the close button showing/hiding.
     */
    public void setCanShowCloseButton(boolean show, boolean animate) {
        mCanShowCloseButton = show;
        checkCloseButtonVisibility(animate);
    }

    /** Returns whether the close button is allowed to be shown. */
    public boolean canShowCloseButton() {
        return mCanShowCloseButton;
    }

    /** {@link StripLayoutView} Implementation */
    @Override
    public void setDrawX(float x) {
        mCloseButton.setDrawX(mCloseButton.getDrawX() + (x - getDrawX()));
        super.setDrawX(x);
    }

    @Override
    public void setDrawY(float y) {
        mCloseButton.setDrawY(mCloseButton.getDrawY() + (y - getDrawY()));
        super.setDrawY(y);
    }

    @Override
    public void setWidth(float width) {
        super.setWidth(width);
        resetCloseRect();
    }

    @Override
    public void setHeight(float height) {
        super.setHeight(height);
        resetCloseRect();
    }

    @Override
    public void setTouchTargetInsets(
            @Nullable Float left,
            @Nullable Float top,
            @Nullable Float right,
            @Nullable Float bottom) {
        super.setTouchTargetInsets(left, top, right, bottom);

        mCloseButton.setTouchTargetInsets(null, top, null, bottom);
    }

    /**
     * @param closePressed The current pressed state of the attached button.
     * @param buttons Buttons in the motion event.
     */
    public void setClosePressed(boolean closePressed, int buttons) {
        mCloseButton.setPressed(closePressed, MotionEventUtils.isPrimaryButton(buttons));
    }

    /**
     * @param closeHovered The current hovered state of the attached button.
     */
    public void setCloseHovered(boolean closeHovered) {
        mCloseButton.setHovered(closeHovered);
    }

    /** Returns the current hovered state of the close button. */
    public boolean isCloseHovered() {
        return mCloseButton.isHovered();
    }

    /** Returns the current pressed state of the close button. */
    public boolean getClosePressed() {
        return mCloseButton.isPressed();
    }

    /** Returns the close button for this tab. */
    public TintedCompositorButton getCloseButton() {
        return mCloseButton;
    }

    /**
     * @param x The x position of the position to test.
     * @param y The y position of the position to test.
     * @return Whether or not {@code x} and {@code y} is over the close button for this tab and if
     *     the button can be clicked.
     */
    public boolean checkCloseHitTest(float x, float y) {
        return mShowingCloseButton ? mCloseButton.checkClickedOrHovered(x, y) : false;
    }

    /**
     * This is used to determine if the tab is a placeholder or not. If it is a placeholder, it will
     * show as an empty tab on the tab strip (without tab contents, such as title & favicon,
     * generated).
     *
     * @param isPlaceholder Whether or not the tab is a placeholder used on startup.
     */
    public void setIsPlaceholder(boolean isPlaceholder) {
        mIsPlaceholder = isPlaceholder;
        checkCloseButtonVisibility(false);
    }

    /**
     * This is used to determine if the tab is a placeholder or not. If it is a placeholder, it will
     * show as an empty tab on the tab strip (without tab contents, such as title & favicon,
     * generated).
     *
     * @return Whether or not the tab is a placeholder used on startup.
     */
    public boolean getIsPlaceholder() {
        return mIsPlaceholder;
    }

    @Override
    public void setIsDraggedOffStrip(boolean isDraggedOffStrip) {
        super.setIsDraggedOffStrip(isDraggedOffStrip);

        // Views that are dragged off strip need to hide their dividers.
        setStartDividerVisible(/* visible= */ false);
        setEndDividerVisible(/* visible= */ false);
    }

    private void resetCloseRect() {
        RectF closeRect = getCloseRect();
        mCloseButton.setBounds(closeRect);
    }

    private RectF getCloseRect() {
        int closeButtonWidth = mCloseButtonSize.getWidth();
        int closeButtonHeight = mCloseButtonSize.getHeight();
        int closeButtonOffsetX = getCloseButtonOffsetX();
        if (!LocalizationUtils.isLayoutRtl()) {
            mClosePlacement.left = getWidth() - closeButtonWidth - closeButtonOffsetX;
            mClosePlacement.right = mClosePlacement.left + closeButtonWidth;
        } else {
            mClosePlacement.left = closeButtonOffsetX;
            mClosePlacement.right = closeButtonWidth + closeButtonOffsetX;
        }

        mClosePlacement.top =
                StyleUtils.shouldApplyDesktopDensity() ? CLOSE_BUTTON_OFFSET_Y_DESKTOP_DP : 0;
        mClosePlacement.bottom =
                StyleUtils.shouldApplyDesktopDensity()
                        ? mClosePlacement.top + closeButtonHeight
                        : getHeight();

        mClosePlacement.offset(getDrawX(), getDrawY());
        return mClosePlacement;
    }

    private Size getCloseButtonSize() {
        float dpToPx = getDpToPx();
        TypedArray closeAttributes =
                mContext.obtainStyledAttributes(
                        new int[] {R.attr.closeButtonWidth, R.attr.closeButtonHeight});
        int widthPx = closeAttributes.getDimensionPixelSize(0, 0);
        int heightPx = closeAttributes.getDimensionPixelSize(1, 0);
        closeAttributes.recycle();
        return new Size(Math.round(widthPx / dpToPx), Math.round(heightPx / dpToPx));
    }

    public static int getCloseButtonPadding() {
        return StyleUtils.shouldApplyDesktopDensity()
                ? CLOSE_BUTTON_PADDING_DESKTOP_DP
                : CLOSE_BUTTON_PADDING_DP;
    }

    public static int getCloseButtonExtraOffset() {
        return StyleUtils.shouldApplyDesktopDensity() ? CLOSE_BUTTON_EXTRA_OFFSET_DESKTOP_DP : 0;
    }

    public int getTabTouchTargetEndOffsetX() {
        return TAB_TOUCH_TARGET_END_OFFSET_X_DP;
    }

    public int getCloseButtonOffsetX() {
        if (StyleUtils.shouldApplyDesktopDensity()) {
            // (16dp folio foot or 14dp inner seam) + 10dp content margin - 5dp close icon padding
            // + 3dp desktop extra offset = 24dp outer / 22dp inner.
            return Math.round(getContentPaddingEnd())
                    - CLOSE_BUTTON_PADDING_DESKTOP_DP
                    + CLOSE_BUTTON_EXTRA_OFFSET_DESKTOP_DP;
        }
        return mSplitViewPosition == SplitViewPosition.START
                ? Math.round(SPLIT_SEAM_INSET_DP)
                : getTabTouchTargetEndOffsetX();
    }

    public boolean shouldHideFavicon(boolean alertIndicatorIsPresent) {
        if (mIsPinned) return alertIndicatorIsPresent;

        final float width = getWidth();
        final boolean closeButtonVisible = mCloseButton.getOpacity() > 0.f;
        final float paddingReduction = getHorizontalPaddingReduction();

        if (alertIndicatorIsPresent) {
            float widthThreshold =
                    (closeButtonVisible
                                    ? WIDTH_TO_HIDE_FAVICON_FOR_ALERT_INDICATOR
                                    : WIDTH_TO_HIDE_ICON)
                            - paddingReduction;
            return width <= widthThreshold;
        }

        return closeButtonVisible && width <= WIDTH_TO_HIDE_ICON - paddingReduction;
    }

    /** Returns the width of the alert indicator. */
    public float getAlertIndicatorWidth() {
        if (mAlertState == TabAlert.ACTOR_ACCESSING) {
            return DYNAMIC_GLIC_ACTUATION_INDICATOR_WIDTH;
        }
        return ALERT_INDICATOR_WIDTH;
    }

    public float getAlertIndicatorToCloseButtonSpacing() {
        return ALERT_INDICATOR_TO_CLOSE_BUTTON_SPACING_DP;
    }

    public float getTitleToAlertIndicatorSpacing() {
        return TITLE_TO_ALERT_INDICATOR_SPACING_DP;
    }

    public float getAlertIndicatorInternalPadding() {
        return ALERT_INDICATOR_INTERNAL_PADDING_DP;
    }

    @Override
    public void getAnchorRect(Rect out) {
        float dpToPx = getDpToPx();
        boolean isRtl = LocalizationUtils.isLayoutRtl();
        float leftInset = isRtl ? getContainerEndInset() : getContainerStartInset();
        float rightInset = isRtl ? getContainerStartInset() : getContainerEndInset();
        out.set(
                Math.round((getDrawX() + leftInset) * dpToPx),
                Math.round(getDrawY() * dpToPx),
                Math.round((getDrawX() + getWidth() - rightInset) * dpToPx),
                Math.round((getDrawY() + getHeight()) * dpToPx));
    }

    private void updateTouchTargetInsetsX() {
        float startInset = getContainerStartInset();
        float endInset =
                mSplitViewPosition == SplitViewPosition.START
                        ? SPLIT_SEAM_INSET_DP
                        : getTabTouchTargetEndOffsetX();
        if (LocalizationUtils.isLayoutRtl()) {
            super.setTouchTargetInsets(endInset, null, startInset, null);
        } else {
            super.setTouchTargetInsets(startInset, null, endInset, null);
        }
    }

    void finishAnimations() {
        if (mButtonOpacityAnimator != null) mButtonOpacityAnimator.end();
        if (mContainerOpacityAnimator != null) mContainerOpacityAnimator.end();
    }

    // TODO(dtrainor): Don't animate this if we're activating or deactivating this tab.
    private void checkCloseButtonVisibility(boolean animate) {
        boolean shouldShow = mCanShowCloseButton && !mIsPlaceholder;

        if (shouldShow != mShowingCloseButton) {
            float opacity = shouldShow ? 1.0f : 0.0f;
            if (animate) {
                if (mButtonOpacityAnimator != null) mButtonOpacityAnimator.end();
                mButtonOpacityAnimator =
                        CompositorAnimator.ofFloatProperty(
                                mUpdateHost.getAnimationHandler(),
                                mCloseButton,
                                CompositorButton.OPACITY,
                                mCloseButton.getOpacity(),
                                opacity,
                                ANIM_TAB_CLOSE_BUTTON_FADE_MS);
                mButtonOpacityAnimator.addListener(
                        new AnimatorListenerAdapter() {
                            @Override
                            public void onAnimationEnd(Animator animation) {
                                mButtonOpacityAnimator = null;
                            }
                        });
                mButtonOpacityAnimator.start();
            } else {
                if (mButtonOpacityAnimator != null) mButtonOpacityAnimator.end();
                mCloseButton.setOpacity(opacity);
            }
            mShowingCloseButton = shouldShow;
            if (!mShowingCloseButton) mCloseButton.setPressed(false);
        }
    }
}
