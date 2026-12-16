// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.readaloud.player.mini;

import static org.chromium.chrome.modules.readaloud.PlaybackListener.State.BUFFERING;
import static org.chromium.chrome.modules.readaloud.PlaybackListener.State.ERROR;
import static org.chromium.chrome.modules.readaloud.PlaybackListener.State.PAUSED;
import static org.chromium.chrome.modules.readaloud.PlaybackListener.State.PLAYBACK_CREATION;
import static org.chromium.chrome.modules.readaloud.PlaybackListener.State.PLAYING;
import static org.chromium.chrome.modules.readaloud.PlaybackListener.State.STOPPED;
import static org.chromium.chrome.modules.readaloud.PlaybackListener.State.UNKNOWN;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ObjectAnimator;
import android.content.Context;
import android.util.AttributeSet;
import android.view.MotionEvent;
import android.view.TouchDelegate;
import android.view.View;
import android.view.animation.Interpolator;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import androidx.annotation.ColorInt;
import androidx.annotation.StringRes;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.readaloud.ReadAloudFeatures;
import org.chromium.chrome.browser.readaloud.player.Colors;
import org.chromium.chrome.browser.readaloud.player.InteractionHandler;
import org.chromium.chrome.browser.readaloud.player.R;
import org.chromium.chrome.browser.readaloud.player.TouchDelegateUtil;
import org.chromium.chrome.modules.readaloud.PlaybackArgs.PlaybackMode;
import org.chromium.chrome.modules.readaloud.PlaybackListener;
import org.chromium.components.browser_ui.widget.gesture.SwipeGestureListener;
import org.chromium.components.browser_ui.widget.gesture.SwipeGestureListener.ScrollDirection;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.interpolators.Interpolators;

/** Convenience class for manipulating mini player UI layout. */
@NullMarked
public class MiniPlayerLayout extends LinearLayout implements SwipeGestureListener.SwipeHandler {
    private static final long FADE_DURATION_MS = 300L;
    private static final Interpolator FADE_INTERPOLATOR =
            Interpolators.FAST_OUT_SLOW_IN_INTERPOLATOR;

    private final Context mContext;

    private TextView mTitle;
    private TextView mSubtitle;
    private ProgressBar mProgressBar;
    private ImageView mPlayPauseView;
    private FrameLayout mBackdrop;
    private View mContents;
    private TextView mLoadingMessage;

    // Layouts related to different playback states.
    private LinearLayout mNormalLayout;
    private LinearLayout mBufferingLayout;
    private LinearLayout mErrorLayout;

    private @PlaybackListener.State int mLastPlaybackState;
    private boolean mEnableAnimations;
    private @Nullable ObjectAnimator mAnimator;
    private MiniPlayerMediator mMediator;
    private float mFinalOpacity;
    private @ColorInt int mBackgroundColorArgb;
    private int mYOffset;
    private PlaybackMode mRequestedPlaybackMode = PlaybackMode.UNSPECIFIED;
    private @Nullable TouchDelegate mTouchDelegate;
    private @Nullable InteractionHandler mInteractionHandler;
    private final SwipeGestureListener mSwipeGestureListener;

    private ProgressBar mSpinner;

    /** Constructor for inflating from XML. */
    public MiniPlayerLayout(Context context, AttributeSet attrs) {
        super(context, attrs);
        this.mContext = context;

        mSwipeGestureListener = new SwipeGestureListener(context, this);
    }

    void destroy() {
        destroyAnimator();
    }

    @Override
    protected void onFinishInflate() {
        super.onFinishInflate();

        // Cache important views.
        mTitle = (TextView) findViewById(R.id.title);
        mSubtitle = (TextView) findViewById(R.id.subtitle);
        mProgressBar = (ProgressBar) findViewById(R.id.progress_bar);
        mPlayPauseView = (ImageView) findViewById(R.id.play_button);

        mBackdrop = (FrameLayout) findViewById(R.id.backdrop);
        mContents = findViewById(R.id.mini_player_container);
        mNormalLayout = (LinearLayout) findViewById(R.id.normal_layout);
        mBufferingLayout = (LinearLayout) findViewById(R.id.buffering_layout);
        mErrorLayout = (LinearLayout) findViewById(R.id.error_layout);

        mLoadingMessage = (TextView) findViewById(R.id.loading_message);

        mSpinner = (ProgressBar) findViewById(R.id.readaloud_spinner);

        // Set dynamic colors.
        Context context = getContext();
        mBackgroundColorArgb = Colors.getMiniPlayerBackgroundColor(context);
        Colors.setProgressBarColor(mProgressBar);
        findViewById(R.id.backdrop).setBackgroundColor(mBackgroundColorArgb);
        if (mMediator != null) {
            mMediator.onBackgroundColorUpdated(mBackgroundColorArgb);
        }

        // TODO: Plug in WindowAndroid and use #isWindowOnTablet instead
        if (DeviceFormFactor.isNonMultiDisplayContextOnTablet(context)) {
            int paddingPx =
                    context.getResources()
                            .getDimensionPixelSize(R.dimen.readaloud_mini_player_tablet_padding);
            View container = findViewById(R.id.mini_player_container);
            container.setPadding(paddingPx, 0, paddingPx, 0);
        }
        mLastPlaybackState = PlaybackListener.State.UNKNOWN;
    }

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        super.onLayout(changed, left, top, right, bottom);

        int height = mBackdrop.getHeight();
        if (height == 0) {
            return;
        }

        if (mMediator != null) {
            mMediator.onBackgroundColorUpdated(mBackgroundColorArgb);
            mMediator.onHeightKnown(height);
        }

        if (mTouchDelegate == null) {
            mTouchDelegate = TouchDelegateUtil.createTouchDelegate(this, mPlayPauseView);
        }
    }

    @Override
    public boolean onHoverEvent(MotionEvent event) {
        // Consuming the event is necessary to prevent it from passing through to the
        // content view and triggering the link hover status bar.
        super.onHoverEvent(event);
        return true;
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        // First try to send this event to the TouchDelegate which extends the clickable area of the
        // play/pause button.
        if (mTouchDelegate != null && mTouchDelegate.onTouchEvent(event)) {
            return true;
        }

        // Capture swipes.
        if (mSwipeGestureListener != null && mSwipeGestureListener.onTouchEvent(event)) {
            return true;
        }

        return super.onTouchEvent(event);
    }

    @Override
    public boolean onInterceptTouchEvent(MotionEvent event) {
        if (mSwipeGestureListener != null && mSwipeGestureListener.onTouchEvent(event)) {
            return true;
        }
        return super.onInterceptTouchEvent(event);
    }

    void changeOpacity(float startValue, float endValue) {
        assert (mMediator != null)
                : "Can't call changeOpacity() before setMediator() which should happen during"
                        + " mediator init.";
        if (endValue == mFinalOpacity) {
            return;
        }
        mFinalOpacity = endValue;

        // When the browser positions the controls (Controls-in-Browser), there is no composited
        // background behind this view, so keep the backdrop opaque and only fade the contents, and
        // the progress bar, which is drawn on the backdrop outside the contents.
        boolean fadeContentsOnly = BrowserControlsUtils.isBrowserPositioningControls();
        View fadeTarget = this;
        if (fadeContentsOnly) {
            setAlpha(1f);
            fadeTarget = mContents;
            mProgressBar.setAlpha(startValue);
        }
        fadeTarget.setAlpha(startValue);

        View nonErrorLayoutContainer = mErrorLayout.getVisibility() == View.GONE ? mContents : null;
        Runnable onFinished =
                endValue == 1f
                        ? () -> mMediator.onFullOpacityReached(nonErrorLayoutContainer)
                        : mMediator::onZeroOpacityReached;

        if (mEnableAnimations) {
            // TODO: handle case where existing animation is incomplete and needs to be reversed
            destroyAnimator();
            mAnimator = ObjectAnimator.ofFloat(fadeTarget, View.ALPHA, endValue);
            if (fadeContentsOnly) {
                mAnimator.addUpdateListener(
                        animator -> mProgressBar.setAlpha((float) animator.getAnimatedValue()));
            }
            mAnimator.setDuration(FADE_DURATION_MS);
            mAnimator.setInterpolator(FADE_INTERPOLATOR);
            mAnimator.addListener(
                    new AnimatorListenerAdapter() {
                        @Override
                        public void onAnimationEnd(Animator animation) {
                            destroyAnimator();
                            onFinished.run();
                        }
                    });
            mAnimator.start();
        } else {
            fadeTarget.setAlpha(endValue);
            if (fadeContentsOnly) mProgressBar.setAlpha(endValue);
            onFinished.run();
        }
    }

    void enableAnimations(boolean enable) {
        mEnableAnimations = enable;
    }

    /**
     * Controls-in-Browser: shows the backdrop with the contents hidden, so the player's background
     * is visible while the bottom controls grow, before the contents fade in.
     */
    void showBackdropOnly() {
        setAlpha(1f);
        mContents.setAlpha(0f);
        mProgressBar.setAlpha(0f);
    }

    void setTitle(String title) {
        mTitle.setText(title);
    }

    void setRequestedPlaybackMode(PlaybackMode playbackMode) {
        mRequestedPlaybackMode = playbackMode;
        if (mRequestedPlaybackMode == PlaybackMode.OVERVIEW) {
            mLoadingMessage.setText(
                    mContext.getString(R.string.readaloud_mini_player_loading_ai_playback));
        } else {
            mLoadingMessage.setText(mContext.getString(getStandardLoadingStringRes()));
        }
    }

    void setPlaybackMode(PlaybackMode playbackMode) {
        mSubtitle.setText(
                playbackMode == PlaybackMode.OVERVIEW
                        ? mContext.getString(R.string.readaloud_chrome_now_playing_audio_overview)
                        : mContext.getString(R.string.readaloud_chrome_now_playing));
    }

    /**
     * Set progress bar progress.
     * @param progress Fraction of playback completed in range [0, 1]
     */
    void setProgress(float progress) {
        mProgressBar.setProgress((int) (progress * mProgressBar.getMax()), true);
    }

    /**
     * Set the yOffset of the mini player layout. If yOffset < 0, the view need to shift up from the
     * bottom. It is implemented by applying a bottom margin.
     */
    void setYOffset(int yOffset) {
        // When the browser positions the controls (Controls-in-Browser), the view follows the
        // stacker's offset (including positive values while sliding in/out) via translation, which
        // also avoids a layout pass per frame.
        if (BrowserControlsUtils.isBrowserPositioningControls()) {
            setTranslationY(yOffset);
            return;
        }

        if (mYOffset == yOffset) return;

        assert yOffset <= 0;

        Runnable marginChangeRunnable =
                () -> {
                    if (mYOffset == yOffset) return;
                    mYOffset = -yOffset;
                    MarginLayoutParams mlp = (MarginLayoutParams) getLayoutParams();
                    mlp.bottomMargin = mYOffset;
                    setLayoutParams(mlp);
                };

        // Changing the margin in the middle of layout is not likely to work properly; changing
        // layout-affecting properties mid-layout has undefined behavior. So defer the update until
        // the next frame.
        if (isInLayout()) {
            postOnAnimation(marginChangeRunnable);
        } else {
            marginChangeRunnable.run();
        }
    }

    void setInteractionHandler(InteractionHandler handler) {
        mInteractionHandler = handler;
        setOnClickListener(R.id.close_button, handler::onCloseClick);
        setOnClickListener(R.id.mini_player_container, handler::onMiniPlayerExpandClick);
        setOnClickListener(R.id.play_button, handler::onPlayPauseClick);
    }

    void setMediator(MiniPlayerMediator mediator) {
        mMediator = mediator;
    }

    void onPlaybackStateChanged(@PlaybackListener.State int state) {
        switch (state) {
                // UNKNOWN is currently the "reset" state and can be treated same as buffering.
            case PLAYBACK_CREATION:
            case BUFFERING:
            case UNKNOWN:
                showBufferingLayout();
                mProgressBar.setVisibility(View.GONE);
                break;

            case ERROR:
                showErrorLayout();
                mProgressBar.setVisibility(View.GONE);
                break;

            case PLAYING:
                if (mLastPlaybackState != PLAYING && mLastPlaybackState != PAUSED) {
                    showNormalLayout();
                    mProgressBar.setVisibility(View.VISIBLE);
                }

                mPlayPauseView.setImageResource(R.drawable.mini_pause_button);
                mPlayPauseView.setContentDescription(
                        getResources().getString(R.string.readaloud_pause));
                break;

            case STOPPED:
            case PAUSED:
                // Buffering/unknown and error states have their own views, show back the normal
                // layout if needed
                if (mLastPlaybackState != PLAYING
                        && mLastPlaybackState != PAUSED
                        && mLastPlaybackState != ERROR) {
                    showNormalLayout();
                    mProgressBar.setVisibility(View.VISIBLE);
                }
                mPlayPauseView.setImageResource(R.drawable.mini_play_button);
                mPlayPauseView.setContentDescription(
                        getResources().getString(R.string.readaloud_play));
                break;

            default:
                break;
        }
        mLastPlaybackState = state;
    }

    private void showBufferingLayout() {
        mBufferingLayout.setVisibility(View.VISIBLE);
        mNormalLayout.setVisibility(View.GONE);
        mErrorLayout.setVisibility(View.GONE);
        if (mRequestedPlaybackMode == PlaybackMode.OVERVIEW) {
            mLoadingMessage.setText(
                    mContext.getString(R.string.readaloud_mini_player_loading_ai_playback));
            mSpinner.setContentDescription(mContext.getString(R.string.readaloud_mini_player_spinner_overview_content_description));
        } else {
            mLoadingMessage.setText(mContext.getString(getStandardLoadingStringRes()));
            mSpinner.setContentDescription(mContext.getString(R.string.readaloud_mini_player_spinner_classic_content_description));
        }
    }

    private static @StringRes int getStandardLoadingStringRes() {
        return ReadAloudFeatures.isNativeEnabled()
                ? R.string.readaloud_playback_loading_page
                : R.string.readaloud_playback_loading;
    }

    private void showNormalLayout() {
        mNormalLayout.setVisibility(View.VISIBLE);
        mBufferingLayout.setVisibility(View.GONE);
        mErrorLayout.setVisibility(View.GONE);
    }

    private void showErrorLayout() {
        mErrorLayout.setVisibility(View.VISIBLE);
        mNormalLayout.setVisibility(View.GONE);
        mBufferingLayout.setVisibility(View.GONE);
    }

    private void setOnClickListener(int id, Runnable handler) {
        findViewById(id)
                .setOnClickListener(
                        (v) -> {
                            handler.run();
                        });
    }

    private void destroyAnimator() {
        if (mAnimator != null) {
            mAnimator.removeAllListeners();
            mAnimator.cancel();
            mAnimator = null;
        }
    }

    // SwipeGestureListener.SwipeHandler
    @Override
    public void onFling(
            @ScrollDirection int direction,
            MotionEvent current,
            float tx,
            float ty,
            float velocityX,
            float velocityY) {
        if (direction == SwipeGestureListener.ScrollDirection.UP && mInteractionHandler != null) {
            mInteractionHandler.onMiniPlayerExpandClick();
        }
    }

    @Nullable ObjectAnimator getAnimatorForTesting() {
        return mAnimator;
    }
}
