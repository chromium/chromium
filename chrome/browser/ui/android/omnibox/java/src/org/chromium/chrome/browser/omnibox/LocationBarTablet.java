// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Rect;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.os.Handler;
import android.util.AttributeSet;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.View.OnLongClickListener;
import android.view.ViewGroup;
import android.view.ViewOutlineProvider;
import android.widget.FrameLayout;
import android.widget.LinearLayout;

import androidx.annotation.ColorInt;
import androidx.annotation.DrawableRes;
import androidx.annotation.Px;

import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.LocationBarBackgroundDrawable.HairlineBehavior;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.status.StatusCoordinator;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator;
import org.chromium.chrome.browser.theme.ThemeUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.ui.widget.Toast;

import java.util.function.BooleanSupplier;

/** Location bar for tablet form factors. */
@NullMarked
class LocationBarTablet extends LocationBarLayout implements OnLongClickListener {
    // The number of toolbar buttons that can be hidden at small widths (reload, back, forward).
    private static final int HIDEABLE_BUTTON_COUNT = 3;
    private static final int CENTERING_THRESHOLD_DP = 16;
    private static final float OVERLAY_Z_TRANSLATION = 1.0f;
    private static final float NEUTRAL_Z_TRANSLATION = 0.0f;
    private final LayerDrawable mFocusedPopupDrawable;
    private final GradientDrawable mOuterRect;
    private final GradientDrawable mInnerRect;
    private final LocationBarBackgroundDrawable mLocationBarBackground;
    private final LayerDrawable mHoverDrawable;

    private View mLocationBarIcon;
    private View mBookmarkButton;
    private View[] mTargets;
    private final Rect mCachedTargetBounds = new Rect();
    private final GlifStrokeDrawable mGlifBorderDrawable;
    private @Nullable View mGlifForegroundTarget;
    private final Handler mHandler;
    private final Runnable mRecalculateMarginsRunnable = this::updateLayoutAndBackground;

    // Variables needed for animating the location bar and toolbar buttons hiding/showing.
    private final @Px int mToolbarButtonsWidth;
    private final @Px int mMicButtonWidth;
    private final @Px int mLensButtonWidth;
    private boolean mAnimatingWidthChange;
    private float mWidthChangeFraction;
    private float mLayoutLeft;
    private float mLayoutRight;
    private int mToolbarStartPaddingDifference;
    private final int[] mPositionArray = new int[2];

    @SuppressWarnings("HidingField")
    private UrlBar mUrlBar;

    private View mStatusView;

    private WindowAndroid mWindowAndroid;
    private @FuseboxState int mFuseboxState;
    private boolean mHasSuggestions;
    private int mSuggestionsListScrollOffset;
    private int mScreenWidthDp;
    private @Nullable ViewOutlineProvider mOutlineProvider;
    private final @Px int mLocationBarTabletFuseboxPopupInset;
    private final @Px float mOmniboxSuggestionDropdownRoundCornerRadius;
    private final @Px int mModernToolbarBackgroundVerticalOffset;
    private final @Px float mModernToolbarBackgroundCornerRadius;
    private final @Px float mModernToolbarBackgroundInnerCornerRadius;
    private final @Px int mPopoverAdditionalWidth;
    private final @Px int mAiChipMarginEnd;
    private final @Px int mMinTouchTargetSizePx;
    // The holder view dictates our height and width but is otherwise logic-less. It exists to allow
    // us to reparent the LocationBar without needing to explicitly reposition other elements of the
    // toolbar.
    private View mHolder;
    private @Nullable View mContainerView;
    private @Nullable BooleanSupplier mIsFullWidthExpansionAllowedSupplier;
    private @FuseboxLayoutMode int mLayoutMode;
    private boolean mIsReparentedToPopover;
    // Target popover geometry, published directly to OmniboxSuggestionsDropdownEmbedderImpl
    // instead of being applied as holder margins.
    private int mTargetPopoverWidth;
    private int mTargetPopoverLeftOffset;
    // Horizontal margins active during mHolder's most recent measure pass.
    private @Px int mMeasuredLeftMargin;
    private @Px int mMeasuredRightMargin;
    private boolean mShowFocusRing;
    private boolean mIsHovered;
    private boolean mIsGlifActive;
    private boolean mStartGlifOnNextLayout;

    /** Constructor used to inflate from XML. */
    public LocationBarTablet(Context context, AttributeSet attrs) {
        super(context, attrs);

        Resources resources = context.getResources();
        mToolbarButtonsWidth =
                resources.getDimensionPixelOffset(R.dimen.toolbar_button_width)
                        * HIDEABLE_BUTTON_COUNT;
        @Px
        int locationBarIconWidth =
                resources.getDimensionPixelOffset(R.dimen.location_bar_icon_width);
        mMicButtonWidth = locationBarIconWidth;
        mLensButtonWidth = locationBarIconWidth;
        @DrawableRes
        int popupBgRes = R.drawable.modern_toolbar_tablet_text_box_background_focused_popup;
        mFocusedPopupDrawable = (LayerDrawable) assumeNonNull(context.getDrawable(popupBgRes));
        mFocusedPopupDrawable.mutate();
        mOuterRect =
                (GradientDrawable)
                        mFocusedPopupDrawable.findDrawableByLayerId(R.id.focused_popup_bg);
        mInnerRect =
                (GradientDrawable)
                        mFocusedPopupDrawable.findDrawableByLayerId(R.id.focused_popup_inner_bg);
        mGlifBorderDrawable = new GlifStrokeDrawable(context);
        mLocationBarTabletFuseboxPopupInset =
                resources.getDimensionPixelSize(R.dimen.location_bar_tablet_fusebox_popup_inset);
        mOmniboxSuggestionDropdownRoundCornerRadius =
                resources.getDimension(R.dimen.omnibox_suggestion_dropdown_round_corner_radius);
        mModernToolbarBackgroundVerticalOffset =
                resources.getDimensionPixelSize(R.dimen.modern_toolbar_background_vertical_offset);
        mModernToolbarBackgroundCornerRadius =
                resources.getDimension(R.dimen.modern_toolbar_background_corner_radius);
        mModernToolbarBackgroundInnerCornerRadius =
                resources.getDimension(R.dimen.modern_toolbar_background_inner_corner_radius);
        mPopoverAdditionalWidth =
                resources.getDimensionPixelSize(R.dimen.omnibox_suggestion_popover_shift);
        mAiChipMarginEnd =
                resources.getDimensionPixelSize(R.dimen.location_bar_desktop_popover_margin_end);
        mMinTouchTargetSizePx = resources.getDimensionPixelSize(R.dimen.min_touch_target_size);

        @DrawableRes int highlightRes = R.drawable.modern_toolbar_text_box_background_highlight;
        mHoverDrawable = (LayerDrawable) assumeNonNull(getContext().getDrawable(highlightRes));
        mHoverDrawable.mutate();

        @Px float strokeWidth = resources.getDimension(R.dimen.fusebox_glif_stroke_width);
        @Px float blurStrokeWidth = resources.getDimension(R.dimen.fusebox_glif_blur_stroke_width);
        mLocationBarBackground =
                new LocationBarBackgroundDrawable(
                        context,
                        mModernToolbarBackgroundCornerRadius,
                        strokeWidth,
                        blurStrokeWidth);
        @Px
        int verticalInset =
                resources.getDimensionPixelSize(R.dimen.modern_toolbar_background_vertical_offset);
        mLocationBarBackground.setInsets(0, verticalInset, 0, verticalInset);

        mHandler = new Handler();
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();
        setBackground(mLocationBarBackground);

        mLocationBarIcon = findViewById(R.id.location_bar_status_icon);
        mBookmarkButton = findViewById(R.id.bookmark_button);
        mUrlBar = findViewById(R.id.url_bar);
        mStatusView = findViewById(R.id.location_bar_status);

        mUrlBar.setOnHoverListener(
                (v, event) -> {
                    switch (event.getAction()) {
                        case MotionEvent.ACTION_HOVER_ENTER, MotionEvent.ACTION_HOVER_EXIT:
                            mIsHovered = event.getAction() == MotionEvent.ACTION_HOVER_ENTER;
                            updateForegroundAndGlifAnimation();
                            return true;
                        default:
                            return false;
                    }
                });

        setOnLongClickListener(this);

        // Extends the touch targets of location bar action buttons when they are smaller than the
        // minimum touch target size.
        mTargets =
                new View[] {
                    mDeleteButton,
                    mMicButton,
                    mLensButton,
                    mBookmarkButton,
                    mZoomButton,
                    mInstallButton,
                };
        mScreenWidthDp = getResources().getConfiguration().screenWidthDp;
    }

    /**
     * Sets the holder ViewGroup and optional container View used to determine available width and
     * calculate margins for the fusebox expansion.
     *
     * @param holder The parent {@link ViewGroup} containing the location bar.
     * @param containerView The container {@link View} defining the available width for expansion,
     *     or {@code null} if the window width should be used.
     */
    @Initializer
    public void setHolderAndContainer(ViewGroup holder, @Nullable View containerView) {
        mHolder = holder;
        mContainerView = containerView;
        mMeasuredLeftMargin = 0;
        mMeasuredRightMargin = 0;
    }

    @Initializer
    public void setIsFullWidthExpansionAllowedSupplier(
            @Nullable BooleanSupplier isFullWidthExpansionAllowedSupplier) {
        mIsFullWidthExpansionAllowedSupplier = isFullWidthExpansionAllowedSupplier;
    }

    @SuppressLint("ClickableViewAccessibility")
    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (mTargets == null) return true;

        View selectedTarget = null;
        float selectedDistance = 0;
        // newX and newY are in the coordinates of the selectedTarget.
        float newX = 0;
        float newY = 0;
        for (View target : mTargets) {
            if (!target.isShown()) continue;

            mCachedTargetBounds.set(0, 0, target.getWidth(), target.getHeight());
            offsetDescendantRectToMyCoords(target, mCachedTargetBounds);
            float x = event.getX();
            float y = event.getY();
            float dx = distanceToRange(mCachedTargetBounds.left, mCachedTargetBounds.right, x);
            float dy = distanceToRange(mCachedTargetBounds.top, mCachedTargetBounds.bottom, y);
            float maxDx = Math.max(0, mMinTouchTargetSizePx - target.getWidth()) / 2f;
            float maxDy = Math.max(0, mMinTouchTargetSizePx - target.getHeight()) / 2f;
            if (Math.abs(dx) > maxDx || Math.abs(dy) > maxDy) continue;

            float distance = (float) Math.hypot(dx, dy);
            if (selectedTarget == null || distance < selectedDistance) {
                selectedTarget = target;
                selectedDistance = distance;
                newX = x + dx - mCachedTargetBounds.left;
                newY = y + dy - mCachedTargetBounds.top;
            }
        }

        if (selectedTarget == null) return false;

        event.setLocation(newX, newY);
        return selectedTarget.onTouchEvent(event);
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        if (mHolder != null
                && getParent() == mHolder
                && mHolder.getLayoutParams() instanceof MarginLayoutParams parentParams) {
            mMeasuredLeftMargin = parentParams.leftMargin;
            mMeasuredRightMargin = parentParams.rightMargin;
        }
        int measuredWidth = getMeasuredWidth();

        super.onMeasure(widthMeasureSpec, heightMeasureSpec);

        if (getMeasuredWidth() != measuredWidth && setUnfocusedWidth(getMeasuredWidth())) {
            super.onMeasure(widthMeasureSpec, heightMeasureSpec);
        }
    }

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        super.onLayout(changed, left, top, right, bottom);
        mLayoutLeft = left;
        mLayoutRight = right;

        if (mAnimatingWidthChange) {
            setWidthChangeAnimationFraction(mWidthChangeFraction);
        }

        int screenWidthDp = getResources().getConfiguration().screenWidthDp;
        boolean widthChangedSinceLastLayout = screenWidthDp != mScreenWidthDp;
        if (widthChangedSinceLastLayout) {
            mScreenWidthDp = screenWidthDp;
            if (shouldExpandLayout()) {
                postFuseboxMarginRecalculation();
            }
        }

        if (mStartGlifOnNextLayout) {
            mStartGlifOnNextLayout = false;
            if (mLayoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER
                    && (mUrlCoordinator == null || !mUrlCoordinator.hasFocus())) {
                mIsGlifActive = false;
            }
            if (mIsGlifActive) {
                mGlifBorderDrawable.start();
            }
        }
    }

    @Override
    protected void setUrlFocusChangePercent(
            float ntpSearchBoxScrollFraction,
            float urlFocusChangeFraction,
            boolean isUrlFocusChangeInProgress) {
        super.setUrlFocusChangePercent(
                ntpSearchBoxScrollFraction, urlFocusChangeFraction, isUrlFocusChangeInProgress);
        updateForegroundAndGlifAnimation();
    }

    @Override
    public void setOutlineProvider(ViewOutlineProvider provider) {
        mOutlineProvider = provider;
        super.setOutlineProvider(provider);
    }

    /** Returns amount by which to adjust to move value inside the given range. */
    private static float distanceToRange(float min, float max, float value) {
        return value < min ? (min - value) : value > max ? (max - value) : 0;
    }

    /**
     * Resets the alpha and translation X for all views affected by the animations for showing or
     * hiding buttons.
     */
    /* package */ void resetValuesAfterAnimation() {
        setLocationBarButtonTranslationForNtpAnimation(0.f);
        mUrlBar.setTranslationX(0);

        mMicButton.setAlpha(1.f);
        mLensButton.setAlpha(1.f);
        mDeleteButton.setAlpha(1.f);
        mBookmarkButton.setAlpha(1.f);
    }

    /**
     * Updates completion progress for the location bar width change animation.
     *
     * @param fraction How complete the animation is, where 0 represents the normal width (toolbar
     *     buttons fully visible) and 1.f represents the expanded width (toolbar buttons fully
     *     hidden).
     */
    /* package */ void setWidthChangeAnimationFraction(float fraction) {
        mWidthChangeFraction = fraction;

        float offset = (mToolbarButtonsWidth + mToolbarStartPaddingDifference) * fraction;

        if (LocalizationUtils.isLayoutRtl()) {
            // The location bar's right edge is its regular layout position when toolbar buttons are
            // completely visible and its layout position + mToolbarButtonsWidth when toolbar
            // buttons are completely hidden.
            setRight((int) (mLayoutRight + offset));
        } else {
            // The location bar's left edge is it's regular layout position when toolbar buttons are
            // completely visible and its layout position - mToolbarButtonsWidth when they are
            // completely hidden.
            setLeft((int) (mLayoutLeft - offset));
        }

        // As the location bar's right edge moves right (increases) or left edge moves left
        // (decreases), the child views' translation X increases, keeping them visually in the same
        // location for the duration of the animation.
        int deleteOffset = (int) (mMicButtonWidth * fraction);
        if (isLensButtonVisible()) {
            deleteOffset += (int) (mLensButtonWidth * fraction);
        }
        setChildTranslationsForWidthChangeAnimation((int) offset, deleteOffset);
    }

    /* package */ float getWidthChangeFraction() {
        return mWidthChangeFraction;
    }

    /**
     * Sets the translation X values for child views during the width change animation. This
     * compensates for the change to the left/right position of the location bar and ensures child
     * views stay in the same spot visually during the animation.
     *
     * <p>The delete button is special because if it's visible during the animation its start and
     * end location are not the same. When buttons are shown in the unfocused location bar, the
     * delete button is left of the microphone. When buttons are not shown in the unfocused location
     * bar, the delete button is aligned with the left edge of the location bar.
     *
     * @param offset The offset to use for the child views.
     * @param deleteOffset The additional offset to use for the delete button.
     */
    private void setChildTranslationsForWidthChangeAnimation(int offset, int deleteOffset) {
        if (getLayoutDirection() != LAYOUT_DIRECTION_RTL) {
            // When the location bar layout direction is LTR, the buttons at the end (left side)
            // of the location bar need to stick to the left edge.
            mMicButton.setTranslationX(offset);

            if (mDeleteButton.getVisibility() == View.VISIBLE) {
                mDeleteButton.setTranslationX(offset + deleteOffset);
            } else {
                mBookmarkButton.setTranslationX(offset);
            }
        } else {
            // When the location bar layout direction is RTL, the location bar icon and url
            // container at the start (right side) of the location bar need to stick to the right
            // edge.
            mLocationBarIcon.setTranslationX(offset);
            mUrlBar.setTranslationX(offset);

            if (mDeleteButton.getVisibility() == View.VISIBLE) {
                mDeleteButton.setTranslationX(-deleteOffset);
            }
        }
    }

    /* package */ void setBookmarkButtonVisibility(boolean showBookmarkButton) {
        // The button may be null if this method is called before initialization is finished.
        if (mBookmarkButton == null) return;
        mBookmarkButton.setVisibility(showBookmarkButton ? View.VISIBLE : View.GONE);
    }

    /* package */ boolean isDeleteButtonVisible() {
        return mDeleteButton.getVisibility() == VISIBLE;
    }

    /* package */ boolean isMicButtonVisible() {
        return mMicButton.getVisibility() == VISIBLE;
    }

    /* package */ float getMicButtonAlpha() {
        return mMicButton.getAlpha();
    }

    /* package */ boolean isLensButtonVisible() {
        return mLensButton.getVisibility() == VISIBLE;
    }

    /* package */ float getLensButtonAlpha() {
        return mLensButton.getAlpha();
    }

    /**
     * Gets the bookmark button view for the purposes of creating an animator that targets it. Don't
     * use this for any other reason, e.g. to access or modify the view's properties directly.
     */
    @Deprecated
    /* package */ View getBookmarkButtonForAnimation() {
        return mBookmarkButton;
    }

    /**
     * Gets the mic button view for the purposes of creating an animator that targets it. Don't use
     * this for any other reason, e.g. to access or modify the view's properties directly.
     */
    @Deprecated
    /* package */ View getMicButtonForAnimation() {
        return mMicButton;
    }

    /**
     * Gets the Lens button view for the purposes of creating an animator that targets it. Don't use
     * this for any other reason, e.g. to access or modify the view's properties directly.
     */
    @Deprecated
    /* package */ View getLensButtonForAnimation() {
        return mLensButton;
    }

    /* package */ void startAnimatingWidthChange(int toolbarStartPaddingDifference) {
        mAnimatingWidthChange = true;
        mToolbarStartPaddingDifference = toolbarStartPaddingDifference;
    }

    /* package */ void finishAnimatingWidthChange() {
        mAnimatingWidthChange = false;
        mToolbarStartPaddingDifference = 0;
    }

    @Override
    public boolean onLongClick(View v) {
        String description = null;
        Context context = getContext();
        Resources resources = context.getResources();

        if (v == mBookmarkButton) {
            description = resources.getString(R.string.menu_bookmark);
        }
        return Toast.showAnchoredToast(context, v, description);
    }

    @Override
    public void initialize(
            AutocompleteCoordinator autocompleteCoordinator,
            UrlBarCoordinator urlCoordinator,
            StatusCoordinator statusCoordinator,
            LocationBarDataProvider locationBarDataProvider,
            WindowAndroid windowAndroid,
            OmniboxResourceProvider resourceProvider) {
        super.initialize(
                autocompleteCoordinator,
                urlCoordinator,
                statusCoordinator,
                locationBarDataProvider,
                windowAndroid,
                resourceProvider);
        mWindowAndroid = windowAndroid;
    }

    @Override
    /* package */ void updateVisualsForState() {
        super.updateVisualsForState();

        mOuterRect.setColor(
                mResourceProvider.getSuggestionBackgroundColor(
                        mLayoutMode, /* isDropdownContainer= */ true));
        mInnerRect.setColor(
                mResourceProvider.getSuggestionBackgroundColor(
                        mLayoutMode, /* isDropdownContainer= */ false));

        updateBackgroundColor();
    }

    private void updateBackgroundColor() {
        Context context = getContext();
        if (mShowFocusRing) {
            mLocationBarBackground.setBackgroundColor(
                    mResourceProvider.getTabletToolbarTextBoxStandbyBackgroundColor());
            @ColorInt int standbyBorderColor = mResourceProvider.getColorPrimary();
            mLocationBarBackground.setStandbyColor(standbyBorderColor);
        } else {
            @ColorInt int color = mLocationBarDataProvider.getPrimaryColor();
            @ColorInt
            int textBoxColor =
                    ThemeUtils.getTextBoxColorForToolbarBackgroundInNonNativePage(
                            context,
                            color,
                            mResourceProvider.isIncognito(),
                            /* isCustomTab= */ false);
            mLocationBarBackground.setBackgroundColor(textBoxColor);
        }
    }

    @Override
    /* package */ void setLocationBarButtonTranslationForNtpAnimation(float translationX) {
        super.setLocationBarButtonTranslationForNtpAnimation(translationX);
        mBookmarkButton.setTranslationX(translationX);
    }

    @Override
    /* package */ View getAlignmentView() {
        return mHolder;
    }

    @Override
    void onSuggestionsChanged(boolean hasSuggestions) {
        mHasSuggestions = hasSuggestions;
        if (getBackground() != mFocusedPopupDrawable) {
            return;
        }

        adjustBackgroundForSuggestions();
    }

    @Override
    void onSuggestionsListScrollOffsetChanged(int verticalScrollOffset) {
        mSuggestionsListScrollOffset = verticalScrollOffset;
        if (getBackground() != mFocusedPopupDrawable) {
            return;
        }

        adjustBackgroundForSuggestions();
    }

    @Override
    void onFulfillmentModeChanged(@FulfillmentMode int fulfillmentMode) {
        boolean isGlifActive = fulfillmentMode == FulfillmentMode.AIM;
        if (mIsGlifActive == isGlifActive) {
            return;
        }
        mIsGlifActive = isGlifActive;
        updateForegroundAndGlifAnimation();
        if (mIsGlifActive && mStartGlifOnNextLayout) {
            ViewUtils.requestLayout(this, "LocationBarTablet.onFulfillmentModeChanged");
        }
    }

    @Override
    void setFuseboxLayoutMode(@FuseboxLayoutMode int layoutMode) {
        super.setFuseboxLayoutMode(layoutMode);
        mLayoutMode = layoutMode;
        updateForegroundAndGlifAnimation();
        // We don't expect that the layout mode will ever change back after becoming
        // SUGGESTIONS_POPOVER (it depends only on flags set at build time and startup) and thus
        // don't handle that case.
        if (layoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER) {
            mGlifBorderDrawable.setCornerRadius(mOmniboxSuggestionDropdownRoundCornerRadius);
            updateLayoutAndBackground();
        }
    }

    @Override
    public void onFuseboxStateChanged(@FuseboxState int state) {
        super.onFuseboxStateChanged(state);
        mFuseboxState = state;
        updateLayoutAndBackground();
    }

    private boolean isFuseboxActive() {
        return mFuseboxState == FuseboxState.COMPACT || mFuseboxState == FuseboxState.EXPANDED;
    }

    private boolean shouldExpandLayout() {
        boolean isPopoverMode = mLayoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER;
        boolean isToolbarFuseboxActive = !isPopoverMode && isFuseboxActive();
        return !mShowFocusRing && (mIsReparentedToPopover || isToolbarFuseboxActive);
    }

    private void postFuseboxMarginRecalculation() {
        // Our fusebox-specific margins become wrong when the window width changes, since they
        // depend on the window width. Recalculate margins for the current state + new width using a
        // post(), whose delay allows the full layout pass to finish.
        mHandler.post(mRecalculateMarginsRunnable);
    }

    @Override
    /* package */ void setReparentedToPopover(boolean isReparented) {
        mIsReparentedToPopover = isReparented;
        updateLayoutAndBackground();
    }

    @Override
    /* package */ int getAlignmentViewTargetWidth() {
        return mTargetPopoverWidth > 0 ? mTargetPopoverWidth : super.getAlignmentViewTargetWidth();
    }

    @Override
    /* package */ int getAlignmentViewLeftOffset() {
        return mTargetPopoverLeftOffset;
    }

    @Override
    void setShowFocusRing(boolean showFocusRing) {
        if (showFocusRing == mShowFocusRing) return;
        mShowFocusRing = showFocusRing;
        mLocationBarBackground.setHairlineBehavior(
                showFocusRing ? HairlineBehavior.SOLID : HairlineBehavior.NONE);
        updateLayoutAndBackground();
        updateForegroundAndGlifAnimation();
        updateBackgroundColor();
    }

    private void updateForegroundAndGlifAnimation() {
        // Clear any active GLIF border before updating foreground state.
        if (mGlifForegroundTarget != null) {
            mGlifForegroundTarget.setForeground(null);
            mGlifForegroundTarget = null;
        }

        if (mLayoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER
                && (mUrlCoordinator == null || !mUrlCoordinator.hasFocus())) {
            mIsGlifActive = false;
        }

        if (mIsGlifActive) {
            if (mLayoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER
                    && mIsReparentedToPopover
                    && getParent() instanceof View parentView) {
                // Attach GLIF to the popover container so it traces the full window perimeter.
                parentView.setForeground(mGlifBorderDrawable);
                mGlifForegroundTarget = parentView;
                setForeground(null);
            } else {
                setForeground(mGlifBorderDrawable);
                mGlifForegroundTarget = this;
            }

            if (!mGlifBorderDrawable.isRunning()) {
                mStartGlifOnNextLayout = true;
            }
        } else {
            mStartGlifOnNextLayout = false;
            if (mGlifBorderDrawable.isRunning()) {
                mGlifBorderDrawable.reset();
            }

            if (mIsHovered
                    && (mLayoutMode != FuseboxLayoutMode.SUGGESTIONS_POPOVER
                            || !mUrlCoordinator.hasFocus())) {
                setForeground(mHoverDrawable);
            } else {
                setForeground(null);
            }
        }
    }

    private void updateLayoutAndBackground() {
        // This may be invoked synchronously while an autocomplete state observer is being
        // registered during a tab switch (e.g. closing a tab on tablet). At that moment the
        // LocationBar can be in a transient reparenting / activity-recreation state where it is
        // temporarily attached to an unexpected parent, so getLayoutParams() no longer returns
        // FrameLayout.LayoutParams (and mHolder's params are not LinearLayout.LayoutParams).
        // Casting unconditionally then throws a ClassCastException. Bail out until the view settles
        // back into its normal parent; a subsequent layout pass will refresh correctly. The assert
        // fires in dcheck-enabled builds so we can still collect stack traces for the scenarios
        // that reach this state, while release builds gracefully return.
        if (mHolder == null
                || !(getLayoutParams() instanceof FrameLayout.LayoutParams)
                || !(mHolder.getLayoutParams() instanceof LinearLayout.LayoutParams)) {
            assert false
                    : "updateLayoutAndBackground() invoked while LocationBarTablet is in an "
                            + "unexpected parent state: mHolder="
                            + mHolder
                            + ", layoutParams="
                            + getLayoutParams()
                            + ", holderLayoutParams="
                            + (mHolder == null ? null : mHolder.getLayoutParams());
            return;
        }
        adjustVerticalTranslationForFuseboxState(mFuseboxState);
        updatePopoverAlignmentMargins();
        Resources resources = getResources();
        LinearLayout.LayoutParams parentParams =
                (LinearLayout.LayoutParams) mHolder.getLayoutParams();
        int prevLeftMargin = parentParams.leftMargin;
        int prevRightMargin = parentParams.rightMargin;
        int prevTopMargin = parentParams.topMargin;
        int prevHeight = parentParams.height;
        int prevGravity = parentParams.gravity;
        if (shouldExpandLayout()) {
            boolean isPopoverMode = mLayoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER;
            parentParams.height = ViewGroup.LayoutParams.WRAP_CONTENT;
            int expansionPx = isPopoverMode ? 0 : mLocationBarTabletFuseboxPopupInset;
            int additionalWidth =
                    isPopoverMode ? mPopoverAdditionalWidth : mLocationBarTabletFuseboxPopupInset;
            // Determine available headroom above toolbar (stored in mPositionArray[1]).
            int availableTopHeadroomPx = expansionPx;
            if (mContainerView != null && mHolder.getParent() instanceof View holderParent) {
                ViewUtils.getRelativeLayoutPosition(mContainerView, holderParent, mPositionArray);
                availableTopHeadroomPx = Math.max(0, mPositionArray[1]);
            }
            int topMarginExpansion = Math.min(expansionPx, availableTopHeadroomPx);
            parentParams.topMargin = mIsReparentedToPopover ? 0 : -topMarginExpansion;
            setMarginsForAvailableWidth(parentParams, additionalWidth, isPopoverMode);
            parentParams.gravity = Gravity.TOP;
            int topExpansionPx =
                    mIsReparentedToPopover
                            ? resources.getDimensionPixelSize(
                                    R.dimen.location_bar_tablet_fusebox_popover_top_padding)
                            : expansionPx;
            setPadding(expansionPx, topExpansionPx, expansionPx, getPaddingBottom());
            mHolder.setTranslationZ(OVERLAY_Z_TRANSLATION);
            // Call super to avoid overwriting our locally saved reference to our OutlineProvider.
            // Null out the outline provider to avoid casting a shadow on views with translationZ
            // lower than ours.
            super.setOutlineProvider(null);
            ViewUtils.setAncestorsShouldClipToPadding(this, false, View.NO_ID);
            ViewUtils.setAncestorsShouldClipChildren(this, false, View.NO_ID);
            // When reparented into the popover, OmniboxSuggestionsContainer already paints the
            // popover background and owns the outline/elevation, so leave LocationBar unpainted to
            // avoid overdraw (crbug.com/524149984).
            setBackground(mIsReparentedToPopover ? null : mFocusedPopupDrawable);
        } else {
            parentParams.leftMargin = 0;
            parentParams.rightMargin = 0;
            parentParams.topMargin = 0;
            mTargetPopoverWidth = 0;
            mTargetPopoverLeftOffset = 0;
            parentParams.height =
                    resources.getDimensionPixelSize(R.dimen.modern_toolbar_tablet_background_size);
            parentParams.gravity = Gravity.CENTER_VERTICAL;
            setPadding(0, 0, 0, getPaddingBottom());
            mHolder.setTranslationZ(NEUTRAL_Z_TRANSLATION);
            super.setOutlineProvider(mOutlineProvider);
            ViewUtils.setAncestorsShouldClipToPadding(this, true, View.NO_ID);
            ViewUtils.setAncestorsShouldClipChildren(this, true, View.NO_ID);
            // Reset our background to reflect non-zero suggestion count, which is the typical
            // state. Not setting this risks visual glitches when returning to the fusebox.
            setBackground(mLocationBarBackground);
        }

        // Put the focused foreground back into its starting state before swapping it out;
        // without this, it may still display the GLIF animation when we refocus.
        if (!isFuseboxActive()) {
            mIsGlifActive = false;
            updateForegroundAndGlifAnimation();
        }

        adjustBackgroundForSuggestions();
        applyHolderLayoutParamsIfChanged(
                parentParams,
                prevLeftMargin,
                prevRightMargin,
                prevTopMargin,
                prevHeight,
                prevGravity);
    }

    private void applyHolderLayoutParamsIfChanged(
            LinearLayout.LayoutParams params,
            int prevLeftMargin,
            int prevRightMargin,
            int prevTopMargin,
            int prevHeight,
            int prevGravity) {
        if (params.leftMargin != prevLeftMargin
                || params.rightMargin != prevRightMargin
                || params.topMargin != prevTopMargin
                || params.height != prevHeight
                || params.gravity != prevGravity) {
            mHolder.setLayoutParams(params);
        }
    }

    private void adjustVerticalTranslationForFuseboxState(@FuseboxState int state) {
        MarginLayoutParams statusViewLayoutParams =
                (MarginLayoutParams) mStatusView.getLayoutParams();
        int prevTopMargin = statusViewLayoutParams.topMargin;
        Resources resources = getResources();
        boolean isPopoverMode = mLayoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER;
        if (state == FuseboxState.COMPACT && !mShowFocusRing && !isPopoverMode) {
            // In the compact fusebox state, the location bar is taller than its inner background,
            // creating the appearance of vertical misalignment. We resolve this by translating
            // constituent views to be centered withing the 56 dp inner background, shifting them
            // either 4dp up or down.
            int translationY =
                    resources.getDimensionPixelSize(R.dimen.fusebox_url_bar_translation_y);
            // Url bar and delete button are positioned too high relative to inner background.
            mUrlBar.setTranslationY(translationY);
            mDeleteButton.setTranslationY(translationY);
            // Bottom stacked buttons are positioned too low relative to inner background; use a
            // negative translation.
            setTranslationYOfBottomStackedUrlActionButtons(-translationY);

            // For the LocationBar to have the correct height in COMPACT mode for the two-tone
            // background to look correct (exactly 68dp), we inflate the allocated height of the
            // StatusView by 8dp using top margin. The translation compensates to keep the
            // StatusView vertically centered. This is not very clean and should be resolved by the
            // unified popover.
            statusViewLayoutParams.topMargin =
                    resources.getDimensionPixelSize(R.dimen.fusebox_compact_status_view_top_margin);
            mStatusView.setTranslationY(-translationY);
        } else {
            mUrlBar.setTranslationY(0);
            mDeleteButton.setTranslationY(0);
            statusViewLayoutParams.topMargin = 0;
            mStatusView.setTranslationY(0);
            setTranslationYOfBottomStackedUrlActionButtons(0);
        }
        if (statusViewLayoutParams.topMargin != prevTopMargin) {
            mStatusView.setLayoutParams(statusViewLayoutParams);
        }
    }

    private void updatePopoverAlignmentMargins() {
        @Px
        int popoverMargin =
                (mLayoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER && mIsReparentedToPopover)
                        ? mPopoverAdditionalWidth
                        : 0;

        MarginLayoutParams statusViewLayoutParams =
                (MarginLayoutParams) mStatusView.getLayoutParams();
        if (statusViewLayoutParams.getMarginStart() != popoverMargin) {
            statusViewLayoutParams.setMarginStart(popoverMargin);
            mStatusView.setLayoutParams(statusViewLayoutParams);
        }

        @Px
        int aiChipMarginEnd =
                (mLayoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER && mIsReparentedToPopover)
                        ? mAiChipMarginEnd
                        : 0;

        MarginLayoutParams chipParams = (MarginLayoutParams) mActivationChip.getLayoutParams();
        if (chipParams.getMarginEnd() != aiChipMarginEnd) {
            chipParams.setMarginEnd(aiChipMarginEnd);
            mActivationChip.setLayoutParams(chipParams);
        }
    }

    private void setMarginsForAvailableWidth(
            MarginLayoutParams layoutParams, int minHorizontalExpansionPx, boolean isPopoverMode) {
        Resources resources = getResources();
        int screenWidthDp = resources.getConfiguration().screenWidthDp;

        ViewUtils.getRelativeLayoutPosition(
                mContainerView != null ? mContainerView : getRootView(), mHolder, mPositionArray);

        int availableWidth =
                mContainerView != null
                        ? mContainerView.getMeasuredWidth()
                        : DisplayUtil.dpToPx(mWindowAndroid.getDisplay(), screenWidthDp);
        // Use margins from mHolder's most recent measure pass instead of layoutParams, which may
        // have been mutated earlier in the same frame before layout ran (crbug.com/594789266).
        int unexpandedWidth =
                mHolder.getMeasuredWidth() + mMeasuredLeftMargin + mMeasuredRightMargin;
        int unexpandedLeft = mPositionArray[0] - mMeasuredLeftMargin;
        int unexpandedRight = unexpandedLeft + unexpandedWidth;

        // Step 2: Determine target width
        boolean isFullWidthExpansionAllowed =
                mIsFullWidthExpansionAllowedSupplier == null
                        || mIsFullWidthExpansionAllowedSupplier.getAsBoolean();
        boolean isPhoneWidthScreen =
                isFullWidthExpansionAllowed
                        && screenWidthDp < DeviceFormFactor.MINIMUM_TABLET_WIDTH_DP;
        int minTabletWidthPx = resources.getDimensionPixelSize(R.dimen.fusebox_min_tablet_width);

        int minTargetWidthPx =
                minTabletWidthPx + (isPopoverMode ? 2 * minHorizontalExpansionPx : 0);
        int desiredWidth =
                Math.max(minTargetWidthPx, unexpandedWidth + 2 * minHorizontalExpansionPx);
        int targetWidth =
                Math.min(availableWidth, isPhoneWidthScreen ? availableWidth : desiredWidth);
        int unexpandedCenteredLeft = (availableWidth - unexpandedWidth) / 2;
        int centeringThresholdPx =
                DisplayUtil.dpToPx(mWindowAndroid.getDisplay(), CENTERING_THRESHOLD_DP);

        // Step 3: Determine [finalLeft, finalRight] in container coordinates
        int finalLeft;
        int finalRight;
        boolean isApproximatelyCentered =
                Math.abs(unexpandedLeft - unexpandedCenteredLeft) <= centeringThresholdPx;
        if (isPhoneWidthScreen || isApproximatelyCentered) {
            int centeredLeft = Math.max(0, (availableWidth - targetWidth) / 2);
            finalLeft = centeredLeft;
            finalRight = centeredLeft + targetWidth;
        } else {
            int extraWidth = targetWidth - unexpandedWidth;
            finalLeft = unexpandedLeft - extraWidth / 2;
            finalRight = finalLeft + targetWidth;
        }

        // Step 4. Hard-clamp the interval to container bounds [0, availableWidth]
        if (finalLeft < 0) {
            finalLeft = 0;
            finalRight = Math.min(targetWidth, availableWidth);
        } else if (finalRight > availableWidth) {
            finalRight = availableWidth;
            finalLeft = Math.max(0, availableWidth - targetWidth);
        }

        // Step 5: In popover mode, publish the target rect and leave the holder unexpanded, so its
        // measured width and position are invariant across focus. Otherwise, apply deltas to parent
        // margins.
        if (isPopoverMode) {
            mTargetPopoverWidth = finalRight - finalLeft;
            mTargetPopoverLeftOffset = finalLeft - unexpandedLeft;
            layoutParams.leftMargin = 0;
            layoutParams.rightMargin = 0;
        } else {
            layoutParams.leftMargin = finalLeft - unexpandedLeft;
            layoutParams.rightMargin = -(finalRight - unexpandedRight);
        }
    }

    private void adjustBackgroundForSuggestions() {
        // In popover mode suggestions and the UrlBar live in the same parent container, so we can
        // use ordinary padding to keep the vertical separation between the two consistent instead
        // of manipulating the background like we do below.
        if (mLayoutMode == FuseboxLayoutMode.SUGGESTIONS_POPOVER) return;

        FrameLayout.LayoutParams layoutParams = (FrameLayout.LayoutParams) getLayoutParams();

        // Standby focus ring suppresses popup expansion and bottom insets when there are no
        // suggestions.
        boolean isExpanded = shouldExpandLayout();

        boolean suggestionsListScrolledDown =
                mSuggestionsListScrollOffset > mLocationBarTabletFuseboxPopupInset;
        boolean bleedIntoDropdown =
                !isExpanded || (mHasSuggestions && !suggestionsListScrolledDown);

        int bottomInset = bleedIntoDropdown ? 0 : mLocationBarTabletFuseboxPopupInset;
        boolean roundBottomCorners = !bleedIntoDropdown && !suggestionsListScrolledDown;
        float bottomRadius = roundBottomCorners ? mOmniboxSuggestionDropdownRoundCornerRadius : 0f;

        mOuterRect.setCornerRadii(
                new float[] {
                    mOmniboxSuggestionDropdownRoundCornerRadius,
                            mOmniboxSuggestionDropdownRoundCornerRadius,
                            mOmniboxSuggestionDropdownRoundCornerRadius,
                            mOmniboxSuggestionDropdownRoundCornerRadius, // Top corners
                    bottomRadius, bottomRadius, bottomRadius, bottomRadius // Bottom corners
                });
        mFocusedPopupDrawable.setLayerInsetRelative(
                mFocusedPopupDrawable.findIndexByLayerId(R.id.focused_popup_inner_bg),
                mLocationBarTabletFuseboxPopupInset,
                mLocationBarTabletFuseboxPopupInset,
                mLocationBarTabletFuseboxPopupInset,
                bottomInset);
        mFocusedPopupDrawable.invalidateSelf();
        setPadding(getPaddingLeft(), getPaddingTop(), getPaddingRight(), bottomInset);
        int targetBottomMargin = -bottomInset;
        if (layoutParams.bottomMargin != targetBottomMargin) {
            layoutParams.bottomMargin = targetBottomMargin;
            setLayoutParams(layoutParams);
        }

        GradientDrawable hoverRect = (GradientDrawable) mHoverDrawable.getDrawable(0);
        if (!isExpanded) {
            mHoverDrawable.setLayerInsetRelative(
                    0,
                    0,
                    mModernToolbarBackgroundVerticalOffset,
                    0,
                    mModernToolbarBackgroundVerticalOffset);
            hoverRect.setCornerRadius(mModernToolbarBackgroundCornerRadius);
        } else {
            mHoverDrawable.setLayerInsetRelative(
                    0,
                    mLocationBarTabletFuseboxPopupInset,
                    mLocationBarTabletFuseboxPopupInset,
                    mLocationBarTabletFuseboxPopupInset,
                    bottomInset);
            hoverRect.setCornerRadius(mModernToolbarBackgroundInnerCornerRadius);
        }
        mHoverDrawable.invalidateSelf();
    }

    private void setTranslationYOfBottomStackedUrlActionButtons(float translationY) {
        mMicButton.setTranslationY(translationY);
        mLensButton.setTranslationY(translationY);
    }

    LayerDrawable getHoverDrawableForTesting() {
        return mHoverDrawable;
    }

    /**
     * Returns the width of the container view (screen width minus any sidebars like vertical tabs),
     * falling back to the window width before the container has been laid out.
     */
    private @Px int getAvailableContainerWidth() {
        if (mContainerView != null && mContainerView.getWidth() > 0) {
            return mContainerView.getWidth();
        }
        return getResources().getDisplayMetrics().widthPixels;
    }

    @Override
    /* package */ boolean isTooNarrowForExpandedActivationChip() {
        return getAvailableContainerWidth() <= mMinWidthForExpandedActivationChip;
    }
}
