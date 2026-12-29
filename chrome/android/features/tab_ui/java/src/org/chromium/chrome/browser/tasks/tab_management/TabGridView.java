// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.chrome.browser.tasks.tab_management.TabListModel.CardProperties.BASE_ANIMATION_DURATION_MS;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.AnimatorSet;
import android.animation.ObjectAnimator;
import android.content.Context;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.InsetDrawable;
import android.util.AttributeSet;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewStub;
import android.view.accessibility.AccessibilityNodeInfo;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.DrawableRes;
import androidx.annotation.IntDef;
import androidx.constraintlayout.widget.ConstraintLayout;
import androidx.core.content.ContextCompat;
import androidx.core.content.res.ResourcesCompat;
import androidx.core.widget.ImageViewCompat;
import androidx.vectordrawable.graphics.drawable.AnimatedVectorDrawableCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.actor.ui.InnerGlowDrawable;
import org.chromium.chrome.browser.quick_delete.QuickDeleteAnimationGradientDrawable;
import org.chromium.chrome.browser.tab_ui.TabThumbnailView;
import org.chromium.chrome.browser.tab_ui.TabThumbnailView.ThumbnailViewState;
import org.chromium.chrome.browser.tasks.tab_management.TabActionButtonData.TabActionButtonType;
import org.chromium.chrome.browser.tasks.tab_management.TabListModel.AnimationStatus;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.TabActionState;
import org.chromium.chrome.browser.tasks.tab_management.TabProperties.TabCardHighlightState;
import org.chromium.chrome.browser.tasks.tab_management.labels.TabCardHighlightHandler;
import org.chromium.chrome.tab_ui.R;
import org.chromium.components.browser_ui.widget.selectable_list.SelectableItemViewBase;
import org.chromium.components.tabs.TabAlert;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.ref.WeakReference;

/** Holds the view for a selectable tab grid. */
@NullMarked
public class TabGridView extends SelectableItemViewBase<TabListEditorItemSelectionId> {
    private static final long RESTORE_ANIMATION_DURATION_MS = 50;
    private static final float ZOOM_IN_SCALE = 0.8f;

    private static @Nullable WeakReference<Bitmap> sCloseButtonBitmapWeakRef;

    @IntDef({
        QuickDeleteAnimationStatus.TAB_HIDE,
        QuickDeleteAnimationStatus.TAB_PREPARE,
        QuickDeleteAnimationStatus.TAB_RESTORE
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface QuickDeleteAnimationStatus {
        int TAB_RESTORE = 0;
        int TAB_PREPARE = 1;
        int TAB_HIDE = 2;
        int NUM_ENTRIES = 3;
    }

    private TabCardHighlightHandler mTabCardHighlightHandler;
    private boolean mIsAnimating;
    private @TabActionButtonType int mTabActionButtonType;
    private @TabActionState int mTabActionState = TabActionState.UNSET;
    private @Nullable ObjectAnimator mQuickDeleteAnimation;
    private @Nullable QuickDeleteAnimationGradientDrawable mQuickDeleteAnimationDrawable;
    private ImageView mActionButton;
    private @Nullable ColorStateList mActionButtonTint;
    private boolean mActorIndicatorVisible;
    private boolean mActorGlowVisible;
    private boolean mIsAttachedToWindow;

    public TabGridView(Context context, AttributeSet attrs) {
        super(context, attrs);
        setSelectionOnLongClick(false);
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();
        mActionButton = findViewById(R.id.action_button);
        // Cards start in UNSET, which has no action button. Use INVISIBLE rather than GONE so the
        // alert indicator, which is constrained to the action button, stays inside the card.
        mActionButton.setVisibility(View.INVISIBLE);
        mActionButton.setFocusable(false);
        View cardWrapper = findViewById(R.id.card_wrapper);
        assert cardWrapper != null;
        mTabCardHighlightHandler = new TabCardHighlightHandler(cardWrapper);
    }

    /**
     * Play the zoom-in and zoom-out animations for tab grid card.
     *
     * @param status The target animation status in {@link AnimationStatus}.
     */
    void scaleTabGridCardView(@AnimationStatus int status) {
        assert mTabActionState != TabActionState.UNSET;
        assert status < AnimationStatus.NUM_ENTRIES;

        final View backgroundView = fastFindViewById(R.id.background_view);
        final View contentView = fastFindViewById(R.id.content_view);
        boolean isZoomIn =
                status == AnimationStatus.SELECTED_CARD_ZOOM_IN
                        || status == AnimationStatus.HOVERED_CARD_ZOOM_IN;
        boolean isHovered =
                status == AnimationStatus.HOVERED_CARD_ZOOM_IN
                        || status == AnimationStatus.HOVERED_CARD_ZOOM_OUT;
        boolean isRestore = status == AnimationStatus.CARD_RESTORE;
        long duration = isRestore ? RESTORE_ANIMATION_DURATION_MS : BASE_ANIMATION_DURATION_MS;
        float scale = isZoomIn ? ZOOM_IN_SCALE : 1f;
        View animateView = isHovered ? contentView : this;

        if (status == AnimationStatus.HOVERED_CARD_ZOOM_IN) {
            backgroundView.setVisibility(View.VISIBLE);
        }

        AnimatorSet scaleAnimator = new AnimatorSet();
        scaleAnimator.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationEnd(Animator animation) {
                        if (!isZoomIn) {
                            backgroundView.setVisibility(View.GONE);
                        }
                        mIsAnimating = false;
                    }
                });

        ObjectAnimator scaleX = ObjectAnimator.ofFloat(animateView, View.SCALE_X, scale);
        ObjectAnimator scaleY = ObjectAnimator.ofFloat(animateView, View.SCALE_Y, scale);
        scaleX.setDuration(duration);
        scaleY.setDuration(duration);
        scaleAnimator.play(scaleX).with(scaleY);
        mIsAnimating = true;
        scaleAnimator.start();
    }

    void setThumbnailSpinnerVisibility(boolean isVisible) {
        View spinner = fastFindViewById(R.id.fetch_thumbnail_spinner);
        if (spinner == null) {
            ViewStub stub = fastFindViewById(R.id.fetch_thumbnail_spinner_stub);
            if (stub == null) return;
            if (isVisible) {
                spinner = stub.inflate();
            }
        }
        if (spinner != null) {
            spinner.setVisibility(isVisible ? View.VISIBLE : View.GONE);
        }
        TabThumbnailView thumbnail = fastFindViewById(R.id.tab_thumbnail);
        if (thumbnail != null) {
            thumbnail.setThumbnailViewState(
                    isVisible ? ThumbnailViewState.LOADING : ThumbnailViewState.PLACEHOLDER_LOADED);
        }
    }

    void hideTabGridCardViewForQuickDelete(
            @QuickDeleteAnimationStatus int status, boolean isIncognito) {
        assert mTabActionState != TabActionState.UNSET;
        assert status < QuickDeleteAnimationStatus.NUM_ENTRIES;

        final ViewGroup contentView = (ViewGroup) fastFindViewById(R.id.content_view);
        if (contentView == null) return;

        if (status == QuickDeleteAnimationStatus.TAB_HIDE) {
            assert mQuickDeleteAnimation != null && mQuickDeleteAnimationDrawable != null;

            contentView.setForeground(mQuickDeleteAnimationDrawable);
            mQuickDeleteAnimation.start();
        } else if (status == QuickDeleteAnimationStatus.TAB_PREPARE) {
            Drawable originalForeground = contentView.getForeground();
            int tabHeight = contentView.getHeight();
            mQuickDeleteAnimationDrawable =
                    QuickDeleteAnimationGradientDrawable.createQuickDeleteFadeAnimationDrawable(
                            getContext(), tabHeight, isIncognito);
            mQuickDeleteAnimation = mQuickDeleteAnimationDrawable.createFadeAnimator(tabHeight);

            mQuickDeleteAnimation.addListener(
                    new AnimatorListenerAdapter() {
                        @Override
                        public void onAnimationEnd(Animator animation) {
                            contentView.setVisibility(GONE);
                            contentView.setForeground(originalForeground);
                        }
                    });
        } else if (status == QuickDeleteAnimationStatus.TAB_RESTORE) {
            // Reset to original values to allow the tab to be recycled correctly.
            mQuickDeleteAnimation = null;
            mQuickDeleteAnimationDrawable = null;
            contentView.setVisibility(VISIBLE);
        }
    }

    void setTabActionButtonDrawable(@TabActionButtonType int type) {
        if (mTabActionState != TabActionState.CLOSABLE) return;

        mTabActionButtonType = type;
        setTabActionButtonDrawable();

        applyActionButtonTint();
    }

    void setTabActionButtonTint(ColorStateList actionButtonTint) {
        mActionButtonTint = actionButtonTint;
        applyActionButtonTint();
    }

    void updateActionButtonBackground(boolean isSelected, boolean isIncognito) {
        if (mTabActionState != TabActionState.CLOSABLE) return;
        if (mTabActionButtonType == TabActionButtonType.PIN) return;

        mActionButton.setBackgroundResource(
                isSelected && !isIncognito
                        ? R.drawable.small_icon_background_on_primary
                        : R.drawable.small_icon_background);
    }

    void setTabActionState(@TabActionState int tabActionState) {
        if (mTabActionState == tabActionState) return;

        mTabActionState = tabActionState;
        int accessibilityMode = IMPORTANT_FOR_ACCESSIBILITY_YES;
        if (mTabActionState == TabActionState.CLOSABLE) {
            mActionButton.setVisibility(View.VISIBLE);
            setTabActionButtonDrawable();
        } else if (mTabActionState == TabActionState.SELECTABLE) {
            mActionButton.setVisibility(View.VISIBLE);
            accessibilityMode = IMPORTANT_FOR_ACCESSIBILITY_NO;
            setTabActionButtonSelectionDrawable();
        } else {
            // INVISIBLE rather than GONE; see onFinishInflate().
            mActionButton.setVisibility(View.INVISIBLE);
            mActionButton.setImageDrawable(null);
            mActionButton.setBackground(null);
            mActionButton.setFocusable(false);
            accessibilityMode = IMPORTANT_FOR_ACCESSIBILITY_NO;
        }

        mActionButton.setImportantForAccessibility(accessibilityMode);
    }

    void setIsHighlighted(@TabCardHighlightState int highlightState, boolean isIncognito) {
        mTabCardHighlightHandler.maybeAnimateForHighlightState(highlightState, isIncognito);
    }

    void setAlertState(@TabAlert int alertState) {
        TextView tabTitle = fastFindViewById(R.id.tab_title);
        ImageView tabAlertIndicator = fastFindViewById(R.id.alert_indicator_icon);
        @DrawableRes int iconRes = TabAlertUtils.getTabAlertDrawable(alertState);
        tabAlertIndicator.setImageResource(iconRes);
        ConstraintLayout.LayoutParams titleParams =
                (ConstraintLayout.LayoutParams) tabTitle.getLayoutParams();

        // Default values when no indicator is shown.
        int alertIndicatorVisibility = View.GONE;
        int marginResId = R.dimen.tab_grid_card_title_end_margin;

        if (iconRes != Resources.ID_NULL) {
            marginResId = R.dimen.tab_grid_card_title_end_margin_alert_indicator;
            alertIndicatorVisibility = View.VISIBLE;
        }

        int endMargin = getResources().getDimensionPixelSize(marginResId);

        titleParams.setMarginEnd(endMargin);
        tabTitle.setLayoutParams(titleParams);
        tabAlertIndicator.setVisibility(alertIndicatorVisibility);
    }

    void clearHighlight() {
        mTabCardHighlightHandler.clearHighlight();
    }

    private void setTabActionButtonCloseDrawable() {
        assert mTabActionState != TabActionState.UNSET;

        if (sCloseButtonBitmapWeakRef == null || sCloseButtonBitmapWeakRef.get() == null) {
            int closeButtonSize =
                    (int) getResources().getDimension(R.dimen.tab_grid_close_button_size);
            Bitmap bitmap = BitmapFactory.decodeResource(getResources(), R.drawable.btn_close);
            sCloseButtonBitmapWeakRef =
                    new WeakReference<>(
                            Bitmap.createScaledBitmap(
                                    bitmap, closeButtonSize, closeButtonSize, true));
            bitmap.recycle();
        }
        mActionButton.setBackgroundResource(R.drawable.small_icon_background);
        mActionButton.setImageBitmap(sCloseButtonBitmapWeakRef.get());
        mActionButton.setFocusable(true);
    }

    private void setTabActionButtonPinDrawable() {
        assert mTabActionState != TabActionState.UNSET;

        mActionButton.setImageDrawable(
                ContextCompat.getDrawable(getContext(), R.drawable.ic_keep_24dp));
        mActionButton.setBackground(null);
        mActionButton.setFocusable(false);
    }

    private void setTabActionButtonOverflowDrawable() {
        mActionButton.setImageDrawable(
                ResourcesCompat.getDrawable(
                        getResources(), R.drawable.ic_more_vert_24dp, getContext().getTheme()));
        mActionButton.setBackgroundResource(R.drawable.small_icon_background);
        mActionButton.setFocusable(true);
    }

    private void applyActionButtonTint() {
        ImageViewCompat.setImageTintList(mActionButton, mActionButtonTint);
    }

    private void setTabActionButtonSelectionDrawable() {
        assert mTabActionState != TabActionState.UNSET;
        var resources = getResources();
        Drawable selectionListIcon =
                ResourcesCompat.getDrawable(
                        resources,
                        R.drawable.tab_grid_selection_list_icon,
                        getContext().getTheme());

        InsetDrawable drawable =
                new InsetDrawable(
                        selectionListIcon,
                        (int)
                                resources.getDimension(
                                        R.dimen.selection_tab_grid_toggle_button_inset));
        mActionButton.setBackground(drawable);
        mActionButton
                .getBackground()
                .setLevel(resources.getInteger(R.integer.list_item_level_default));
        mActionButton.setImageDrawable(
                AnimatedVectorDrawableCompat.create(
                        getContext(), R.drawable.ic_check_googblue_20dp_animated));
        mActionButton.setFocusable(false);
    }

    private void setTabActionButtonDrawable() {
        int accessibilityMode = IMPORTANT_FOR_ACCESSIBILITY_YES;
        if (mTabActionButtonType == TabActionButtonType.OVERFLOW) {
            setTabActionButtonOverflowDrawable();
        } else if (mTabActionButtonType == TabActionButtonType.PIN) {
            setTabActionButtonPinDrawable();
            accessibilityMode = IMPORTANT_FOR_ACCESSIBILITY_NO;
        } else {
            setTabActionButtonCloseDrawable();
        }

        applyActionButtonTint();
        mActionButton.setImportantForAccessibility(accessibilityMode);
    }

    private @Nullable View getActorUi(boolean inflateIfMissing) {
        View actorContainer = fastFindViewById(R.id.actor_ui_container);

        if (actorContainer == null && inflateIfMissing) {
            ViewGroup contentView = (ViewGroup) fastFindViewById(R.id.content_view);
            if (contentView == null) return null;

            LayoutInflater.from(getContext())
                    .inflate(R.layout.actor_gts_tab_indicator, contentView, true);

            actorContainer = fastFindViewById(R.id.actor_ui_container);

            assumeNonNull(actorContainer);
            ImageView thumbnailOverlay = actorContainer.findViewById(R.id.actor_thumbnail_overlay);
            thumbnailOverlay.setImageDrawable(InnerGlowDrawable.createGtsPreviewGlow(getContext()));
            contentView.bringChildToFront(actorContainer);
        }
        return actorContainer;
    }

    /**
     * Sets the visibility of the actor indicator icon and thumbnail glow overlay. Injects the view
     * programmatically if it doesn't exist yet.
     *
     * <p>Valid {@code (indicatorVisible, glowVisible)} combinations are {@code (false, false)},
     * {@code (true, false)}, and {@code (true, true)}. Showing the glow without the indicator is
     * invalid.
     *
     * @param indicatorVisible Whether the actor indicator icon should be shown.
     * @param glowVisible Whether the actor thumbnail glow overlay should be shown.
     */
    public void setActorUiVisibility(boolean indicatorVisible, boolean glowVisible) {
        assert !glowVisible || indicatorVisible : "Actor glow requires indicator to be visible.";
        mActorIndicatorVisible = indicatorVisible;
        mActorGlowVisible = glowVisible;
        updateActorUiVisibility();
    }

    private void updateActorUiVisibility() {
        if (!mIsAttachedToWindow) return;

        View actorContainer = getActorUi(mActorIndicatorVisible);
        if (actorContainer == null) return;

        actorContainer.setVisibility(mActorIndicatorVisible ? View.VISIBLE : View.GONE);
        View thumbnailOverlay = actorContainer.findViewById(R.id.actor_thumbnail_overlay);
        if (thumbnailOverlay != null) {
            thumbnailOverlay.setVisibility(mActorGlowVisible ? View.VISIBLE : View.GONE);
        }
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        mIsAttachedToWindow = true;
        updateActorUiVisibility();
    }

    @Override
    protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        mIsAttachedToWindow = false;
    }

    // SelectableItemViewBase implementation.
    @Override
    protected void handleNonSelectionClick() {}

    // TODO(crbug.com/339038201): Consider capturing click events and discarding them while not in
    // selection mode.

    // View implementation.

    @Override
    public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo info) {
        super.onInitializeAccessibilityNodeInfo(info);

        if (mTabActionState == TabActionState.SELECTABLE) {
            info.setCheckable(true);
            info.setChecked(isChecked());
        }
    }

    // Testing methods.

    boolean getIsAnimatingForTesting() {
        return mIsAnimating;
    }
}
