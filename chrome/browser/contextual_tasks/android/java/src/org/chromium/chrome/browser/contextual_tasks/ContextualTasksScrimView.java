// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextual_tasks;

import android.animation.Animator;
import android.animation.AnimatorSet;
import android.animation.ValueAnimator;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.drawable.GradientDrawable;
import android.util.AttributeSet;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.view.animation.AccelerateDecelerateInterpolator;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.Initializer;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.animation.AnimationHandler;
import org.chromium.ui.util.ColorUtils;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Native overlay scrim for the Contextual Tasks side panel on desktop Android. Displays either a
 * staggered pulsing ghost-loader skeleton or the protected-page error view.
 */
@NullMarked
public class ContextualTasksScrimView extends FrameLayout {
    // Fixed light/dark colors matching desktop ghost_loader.html and toolbar_app.css so the scrim
    // blends seamlessly with the WebUI toolbar instead of using kColorSidePanelContentBackground.
    static final @ColorInt int BACKGROUND_COLOR_LIGHT = 0xFFFFFFFF;
    static final @ColorInt int BACKGROUND_COLOR_DARK = 0xFF22242B;
    static final @ColorInt int CARD_COLOR_LIGHT = 0xFFF3F5F6;
    static final @ColorInt int CARD_COLOR_DARK = 0xFF333438;
    static final @ColorInt int ERROR_ICON_COLOR_LIGHT = 0xFF535353;
    static final @ColorInt int ERROR_ICON_COLOR_DARK = 0xFFE8EAED;
    static final @ColorInt int ERROR_TITLE_COLOR_LIGHT = 0xFF202124;
    static final @ColorInt int ERROR_TITLE_COLOR_DARK = 0xFFE8EAED;
    static final @ColorInt int ERROR_DESCRIPTION_COLOR_LIGHT = 0xFF70757A;
    static final @ColorInt int ERROR_DESCRIPTION_COLOR_DARK = 0xFF9AA0A6;

    @VisibleForTesting static final float HIGH_OPACITY = 1.0f;
    @VisibleForTesting static final float LOW_OPACITY = 0.5f;
    private static final int PULSE_HALF_DURATION_MS = 750;
    private static final long PULSE_STAGGER_STEP_MS = 150L;
    private static final AccelerateDecelerateInterpolator PULSE_INTERPOLATOR =
            new AccelerateDecelerateInterpolator();

    private final AnimationHandler mAnimationHandler = new AnimationHandler();
    private ViewGroup mGhostLoaderContainer;
    private View mErrorPageContainer;
    private ImageView mErrorIconView;
    private TextView mErrorTitleView;
    private TextView mErrorDescriptionView;
    private List<View> mCards;
    private boolean mShowErrorPage;
    private boolean mIsVisible;

    /**
     * Inflates and configures a {@link ContextualTasksScrimView}.
     *
     * @param context The {@link Context} used to inflate the view.
     * @param backgroundColor The opaque scrim background color.
     * @param cardColor The fill color for ghost-loader skeleton cards.
     * @param errorTitle Localized title for the protected-page error state.
     * @param errorDescription Localized body text for the protected-page error state.
     */
    public static ContextualTasksScrimView create(
            Context context,
            @ColorInt int backgroundColor,
            @ColorInt int cardColor,
            String errorTitle,
            String errorDescription) {
        ContextualTasksScrimView view =
                (ContextualTasksScrimView)
                        LayoutInflater.from(context)
                                .inflate(R.layout.contextual_tasks_scrim_view, null, false);
        view.setBackgroundColor(backgroundColor);
        for (View card : view.mCards) {
            ((GradientDrawable) card.getBackground().mutate()).setColor(cardColor);
        }
        boolean isNightMode = ColorUtils.inNightMode(context);
        view.mErrorIconView.setImageTintList(
                ColorStateList.valueOf(
                        isNightMode ? ERROR_ICON_COLOR_DARK : ERROR_ICON_COLOR_LIGHT));
        view.mErrorTitleView.setTextColor(
                isNightMode ? ERROR_TITLE_COLOR_DARK : ERROR_TITLE_COLOR_LIGHT);
        view.mErrorDescriptionView.setTextColor(
                isNightMode ? ERROR_DESCRIPTION_COLOR_DARK : ERROR_DESCRIPTION_COLOR_LIGHT);
        view.mErrorTitleView.setText(errorTitle);
        view.mErrorDescriptionView.setText(errorDescription);
        return view;
    }

    public ContextualTasksScrimView(Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
    }

    @Initializer
    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();
        mGhostLoaderContainer = findViewById(R.id.contextual_tasks_scrim_ghost_loader);
        mErrorPageContainer = findViewById(R.id.contextual_tasks_scrim_error_page);
        mErrorIconView = findViewById(R.id.contextual_tasks_scrim_error_icon);
        mErrorTitleView = findViewById(R.id.contextual_tasks_scrim_error_title);
        mErrorDescriptionView = findViewById(R.id.contextual_tasks_scrim_error_description);
        List<View> cards = new ArrayList<>();
        collectLeafViews(mGhostLoaderContainer, cards);
        mCards = Collections.unmodifiableList(cards);
    }

    /** Switches between the protected-page error state and the ghost-loader skeleton. */
    public void setShowErrorPage(boolean showErrorPage) {
        if (mShowErrorPage == showErrorPage) {
            return;
        }
        mShowErrorPage = showErrorPage;
        mGhostLoaderContainer.setVisibility(showErrorPage ? View.GONE : View.VISIBLE);
        mErrorPageContainer.setVisibility(showErrorPage ? View.VISIBLE : View.GONE);
        updateAnimation();
    }

    @Override
    public void onVisibilityAggregated(boolean isVisible) {
        super.onVisibilityAggregated(isVisible);
        mIsVisible = isVisible;
        updateAnimation();
    }

    private void updateAnimation() {
        if (mIsVisible && !mShowErrorPage && ValueAnimator.areAnimatorsEnabled()) {
            if (!mAnimationHandler.isAnimationPresent()) {
                mAnimationHandler.startAnimation(createPulseAnimatorSet());
            }
        } else {
            mAnimationHandler.forceFinishAnimation();
            for (View card : mCards) {
                card.setAlpha(HIGH_OPACITY);
            }
        }
    }

    private AnimatorSet createPulseAnimatorSet() {
        List<Animator> animators = new ArrayList<>(mCards.size());
        for (int i = 0; i < mCards.size(); i++) {
            View card = mCards.get(i);
            ValueAnimator pulse = ValueAnimator.ofFloat(HIGH_OPACITY, LOW_OPACITY);
            pulse.addUpdateListener(
                    animation -> card.setAlpha((float) animation.getAnimatedValue()));
            pulse.setStartDelay(((i % 4) + (i / 4)) * PULSE_STAGGER_STEP_MS);
            pulse.setDuration(PULSE_HALF_DURATION_MS);
            pulse.setInterpolator(PULSE_INTERPOLATOR);
            pulse.setRepeatCount(ValueAnimator.INFINITE);
            pulse.setRepeatMode(ValueAnimator.REVERSE);
            animators.add(pulse);
        }

        AnimatorSet animatorSet = new AnimatorSet();
        animatorSet.playTogether(animators);
        return animatorSet;
    }

    private static void collectLeafViews(ViewGroup parent, List<View> out) {
        for (int i = 0; i < parent.getChildCount(); i++) {
            View child = parent.getChildAt(i);
            if (child instanceof ViewGroup childGroup) {
                collectLeafViews(childGroup, out);
            } else {
                out.add(child);
            }
        }
    }

    boolean isShowingErrorPageForTesting() {
        return mShowErrorPage;
    }

    boolean isAnimatingForTesting() {
        return mAnimationHandler.isAnimationPresent();
    }

    List<View> getCardsForTesting() {
        return mCards;
    }
}
