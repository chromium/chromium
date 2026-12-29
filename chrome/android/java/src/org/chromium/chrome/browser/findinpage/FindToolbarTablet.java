// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.findinpage;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ObjectAnimator;
import android.content.Context;
import android.content.res.Resources;
import android.graphics.Rect;
import android.transition.ChangeBounds;
import android.transition.Transition;
import android.util.AttributeSet;
import android.view.View;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.AnchorSide;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.HeightType;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.SideUiSpecs;
import org.chromium.chrome.browser.ui.side_ui.SideUiCoordinator.UiUpdateRequest;
import org.chromium.chrome.browser.ui.side_ui.SideUiObserver;
import org.chromium.components.browser_ui.widget.animation.CancelAwareAnimatorListener;
import org.chromium.components.find_in_page.SelectionAction;
import org.chromium.ui.base.LocalizationUtils;
import org.chromium.ui.interpolators.Interpolators;

/** A tablet specific version of the {@link FindToolbar}. */
@NullMarked
public class FindToolbarTablet extends FindToolbar implements SideUiObserver {
    private static final int ENTER_EXIT_ANIMATION_DURATION_MS = 200;
    private static final int MAKE_ROOM_ANIMATION_DURATION_MS = 200;

    private static final float Y_INSET_DP = 8.f;

    private @Nullable ObjectAnimator mCurrentAnimation;

    private ObjectAnimator mAnimationEnter;
    private ObjectAnimator mAnimationLeave;

    private final int mYInsetPx;
    private int mBaseMarginEnd;
    private int mCurrentSideUiMarginEnd;

    /**
     * Creates an instance of a {@link FindToolbarTablet}.
     *
     * @param context The Context to create the {@link FindToolbarTablet} under.
     * @param attrs The AttributeSet used to create the {@link FindToolbarTablet}.
     */
    public FindToolbarTablet(Context context, AttributeSet attrs) {
        super(context, attrs);

        mYInsetPx = (int) (context.getResources().getDisplayMetrics().density * Y_INSET_DP);
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();

        setVisibility(View.GONE);

        Resources resources = getContext().getResources();
        int width = resources.getDimensionPixelSize(R.dimen.find_in_page_popup_width);
        mBaseMarginEnd = resources.getDimensionPixelOffset(R.dimen.find_in_page_popup_margin_end);
        int translateWidth = width + mBaseMarginEnd;

        mAnimationEnter = ObjectAnimator.ofFloat(this, View.TRANSLATION_X, translateWidth, 0);
        mAnimationEnter.setDuration(ENTER_EXIT_ANIMATION_DURATION_MS);
        mAnimationEnter.setInterpolator(Interpolators.DECELERATE_INTERPOLATOR);
        mAnimationEnter.addListener(
                new CancelAwareAnimatorListener() {
                    @Override
                    public void onStart(Animator animation) {
                        setVisibility(View.VISIBLE);
                        postInvalidateOnAnimation();
                        FindToolbarTablet.super.handleActivate();
                    }

                    @Override
                    public void onEnd(Animator animation) {
                        mCurrentAnimation = null;
                    }
                });

        mAnimationLeave = ObjectAnimator.ofFloat(this, View.TRANSLATION_X, 0, translateWidth);
        mAnimationLeave.setDuration(ENTER_EXIT_ANIMATION_DURATION_MS);
        mAnimationLeave.setInterpolator(Interpolators.DECELERATE_INTERPOLATOR);
        mAnimationLeave.addListener(
                new CancelAwareAnimatorListener() {
                    @Override
                    public void onStart(Animator animator) {
                        setVisibility(View.VISIBLE);
                        postInvalidateOnAnimation();
                    }

                    @Override
                    public void onEnd(Animator animator) {
                        setVisibility(View.GONE);
                        mCurrentAnimation = null;
                    }
                });
    }

    @Override
    protected void handleActivate() {
        if (mCurrentAnimation == mAnimationEnter) return;
        assert isWebContentAvailable();
        setShowState(true);
    }

    @Override
    protected void handleDeactivation(@SelectionAction int selectionAction) {
        if (mCurrentAnimation != mAnimationLeave) setShowState(false);
        super.handleDeactivation(selectionAction);
    }

    @Override
    public boolean isAnimating() {
        return mCurrentAnimation != null;
    }

    @Override
    protected void findResultSelected(Rect rect) {
        super.findResultSelected(rect);

        boolean makeRoom = false;
        float density = getContext().getResources().getDisplayMetrics().density;

        if (rect != null
                && rect.intersects(
                        (int) (getLeft() / density),
                        0,
                        (int) (getRight() / density),
                        (int) (getHeight() / density))) {
            makeRoom = true;
        }

        setMakeRoomForResults(makeRoom);
    }

    @Override
    protected void clearResults() {
        super.clearResults();
        setMakeRoomForResults(false);
    }

    private void setMakeRoomForResults(boolean makeRoom) {
        float translationY = makeRoom ? -(getHeight() - mYInsetPx) : 0.f;

        if (translationY == getTranslationY()) return;

        if (mCurrentAnimation != null) {
            if (mCurrentAnimation == mAnimationEnter || mCurrentAnimation == mAnimationLeave) {
                mCurrentAnimation.end();
            } else {
                mCurrentAnimation.cancel();
            }
        }

        mCurrentAnimation = ObjectAnimator.ofFloat(this, View.TRANSLATION_Y, translationY);
        mCurrentAnimation.setDuration(MAKE_ROOM_ANIMATION_DURATION_MS);
        mCurrentAnimation.setInterpolator(Interpolators.DECELERATE_INTERPOLATOR);
        mCurrentAnimation.addListener(
                new AnimatorListenerAdapter() {
                    @Override
                    public void onAnimationStart(Animator animation) {
                        postInvalidateOnAnimation();
                    }

                    @Override
                    public void onAnimationEnd(Animator animation) {
                        mCurrentAnimation = null;
                    }
                });
        startAnimationOverContent(mCurrentAnimation);
    }

    private void setShowState(boolean show) {
        ObjectAnimator nextAnimator = null;

        if (show && getVisibility() != View.VISIBLE && mCurrentAnimation != mAnimationEnter) {
            int anchorBottom = mAnchorView != null ? mAnchorView.getBottom() : 0;
            var lp = (MarginLayoutParams) getLayoutParams();
            lp.topMargin = Math.max(0, anchorBottom - mYInsetPx);
            lp.setMarginEnd(mBaseMarginEnd + mCurrentSideUiMarginEnd);
            setLayoutParams(lp);
            nextAnimator = mAnimationEnter;
        } else if (!show && getVisibility() != View.GONE && mCurrentAnimation != mAnimationLeave) {
            nextAnimator = mAnimationLeave;
            onHideAnimationStart();
        }

        if (nextAnimator != null) {
            if (mCurrentAnimation != null) mCurrentAnimation.cancel();

            mCurrentAnimation = nextAnimator;
            startAnimationOverContent(nextAnimator);
            postInvalidateOnAnimation();
        }
    }

    /**
     * Prepares a {@link ChangeBounds} transition targeting this view when visible so that opening,
     * closing, or resizing any Side UI animates the Find in page popup smoothly.
     */
    @Override
    public @Nullable Transition onPreSideUiSpecsChange(
            SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
        if (getVisibility() != View.VISIBLE) return null;
        ChangeBounds changeBounds = new ChangeBounds();
        changeBounds.addTarget(this);
        return changeBounds;
    }

    @Override
    public void onSideUiSpecsChangeStarted(SideUiSpecs sideUiSpecs, UiUpdateRequest request) {
        updateEndMarginForSideUi(sideUiSpecs);
    }

    @Override
    public void onSideUiSpecsChangeCompleted(SideUiSpecs sideUiSpecs, UiUpdateRequest request) {}

    /**
     * Adjusts the end margin of the toolbar when a Side UI container is active on the anchor side
     * with {@link HeightType#WEB_CONTENTS} (e.g. in Vertical Tabs mode where the parent toolbar
     * does not shrink).
     */
    @Override
    protected void updateEndMarginForSideUi(SideUiSpecs sideUiSpecs) {
        int anchorSide = LocalizationUtils.isLayoutRtl() ? AnchorSide.LEFT : AnchorSide.RIGHT;
        mCurrentSideUiMarginEnd =
                sideUiSpecs.getHeightType(anchorSide) == HeightType.WEB_CONTENTS
                        ? sideUiSpecs.getReservedWidth(anchorSide)
                        : 0;
        if (getLayoutParams() instanceof MarginLayoutParams lp) {
            lp.setMarginEnd(mBaseMarginEnd + mCurrentSideUiMarginEnd);
            setLayoutParams(lp);
        }
    }
}
