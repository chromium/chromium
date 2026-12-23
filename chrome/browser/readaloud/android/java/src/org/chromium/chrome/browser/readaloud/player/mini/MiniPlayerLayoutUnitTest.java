// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.readaloud.player.mini;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.any;
import static org.mockito.Mockito.anyInt;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.verify;

import android.animation.ObjectAnimator;
import android.app.Activity;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.view.View;
import android.widget.ProgressBar;
import android.widget.TextView;

import androidx.appcompat.app.AppCompatActivity;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.readaloud.ReadAloudFeatures;
import org.chromium.chrome.browser.readaloud.player.InteractionHandler;
import org.chromium.chrome.browser.readaloud.player.R;
import org.chromium.chrome.modules.readaloud.PlaybackArgs.PlaybackMode;
import org.chromium.chrome.modules.readaloud.PlaybackListener;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;

/** Unit tests for {@link PlayerCoordinator}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowSystemClock.class})
public class MiniPlayerLayoutUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    private final Activity mActivity;
    private MiniPlayerLayout mLayout;

    @Mock private InteractionHandler mInteractionHandler;
    @Mock private MiniPlayerMediator mMediator;

    public MiniPlayerLayoutUnitTest() {
        mActivity = Robolectric.buildActivity(AppCompatActivity.class).setup().get();
        // Need to set theme before inflating layout.
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
    }

    @Before
    public void setUp() {
        mLayout =
                (MiniPlayerLayout)
                        mActivity
                                .getLayoutInflater()
                                .inflate(R.layout.readaloud_mini_player_layout, null);
        assertNotNull(mLayout);
        mLayout.setMediator(mMediator);
    }

    @Test
    public void testDefaultStateIsBuffering() {
        assertEquals(View.GONE, mLayout.findViewById(R.id.progress_bar).getVisibility());

        // Only the buffering layout is visible.
        assertEquals(View.VISIBLE, mLayout.findViewById(R.id.buffering_layout).getVisibility());
        assertEquals(View.GONE, mLayout.findViewById(R.id.normal_layout).getVisibility());
        assertEquals(View.GONE, mLayout.findViewById(R.id.error_layout).getVisibility());
    }

    @Test
    public void testBufferingWhenCreatingPlayback() {
      mLayout.onPlaybackStateChanged(PlaybackListener.State.PLAYBACK_CREATION);
      assertEquals(View.GONE, mLayout.findViewById(R.id.progress_bar).getVisibility());

      // Only the buffering layout is visible.
      assertEquals(View.VISIBLE, mLayout.findViewById(R.id.buffering_layout).getVisibility());
      assertEquals(View.GONE, mLayout.findViewById(R.id.normal_layout).getVisibility());
      assertEquals(View.GONE, mLayout.findViewById(R.id.error_layout).getVisibility());
    }

    @Test
    @DisableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testBufferingStrings() {
        mLayout.setRequestedPlaybackMode(PlaybackMode.OVERVIEW);
        mLayout.onPlaybackStateChanged(PlaybackListener.State.BUFFERING);

        assertEquals(View.VISIBLE, mLayout.findViewById(R.id.buffering_layout).getVisibility());
        assertEquals(
                mLayout.getContext().getString(R.string.readaloud_mini_player_loading_ai_playback),
                ((TextView) mLayout.findViewById(R.id.loading_message)).getText());

        mLayout.setRequestedPlaybackMode(PlaybackMode.CLASSIC);
        assertEquals(
                mLayout.getContext().getString(R.string.readaloud_playback_loading),
                ((TextView) mLayout.findViewById(R.id.loading_message)).getText());
    }

    @Test
    @EnableFeatures(ReadAloudFeatures.READ_ALOUD_NATIVE)
    public void testBufferingStrings_nativeEnabled() {
        mLayout.setRequestedPlaybackMode(PlaybackMode.OVERVIEW);
        mLayout.onPlaybackStateChanged(PlaybackListener.State.BUFFERING);

        assertEquals(View.VISIBLE, mLayout.findViewById(R.id.buffering_layout).getVisibility());
        assertEquals(
                mLayout.getContext().getString(R.string.readaloud_mini_player_loading_ai_playback),
                ((TextView) mLayout.findViewById(R.id.loading_message)).getText());

        mLayout.setRequestedPlaybackMode(PlaybackMode.CLASSIC);
        assertEquals(
                mLayout.getContext().getString(R.string.readaloud_playback_loading_page),
                ((TextView) mLayout.findViewById(R.id.loading_message)).getText());
    }

    @Test
    public void testPlayingState() {
        mLayout.onPlaybackStateChanged(PlaybackListener.State.PLAYING);

        assertEquals(View.VISIBLE, mLayout.findViewById(R.id.progress_bar).getVisibility());

        // Only the "normal" layout is visible.
        assertEquals(View.GONE, mLayout.findViewById(R.id.buffering_layout).getVisibility());
        assertEquals(View.VISIBLE, mLayout.findViewById(R.id.normal_layout).getVisibility());
        assertEquals(View.GONE, mLayout.findViewById(R.id.error_layout).getVisibility());

        // Can't directly test the play button drawable so instead check the a11y string.
        assertEquals("Pause", mLayout.findViewById(R.id.play_button).getContentDescription());
    }

    @Test
    public void testPausedState() {
        mLayout.onPlaybackStateChanged(PlaybackListener.State.PAUSED);

        assertEquals(View.VISIBLE, mLayout.findViewById(R.id.progress_bar).getVisibility());

        // Only the "normal" layout is visible.
        assertEquals(View.GONE, mLayout.findViewById(R.id.buffering_layout).getVisibility());
        assertEquals(View.VISIBLE, mLayout.findViewById(R.id.normal_layout).getVisibility());
        assertEquals(View.GONE, mLayout.findViewById(R.id.error_layout).getVisibility());

        // Can't directly test the play button drawable so instead check the a11y string.
        assertEquals("Play", mLayout.findViewById(R.id.play_button).getContentDescription());
    }

    @Test
    public void testStoppedState() {
        mLayout.onPlaybackStateChanged(PlaybackListener.State.STOPPED);

        assertEquals(View.VISIBLE, mLayout.findViewById(R.id.progress_bar).getVisibility());

        // Only the "normal" layout is visible.
        assertEquals(View.GONE, mLayout.findViewById(R.id.buffering_layout).getVisibility());
        assertEquals(View.VISIBLE, mLayout.findViewById(R.id.normal_layout).getVisibility());
        assertEquals(View.GONE, mLayout.findViewById(R.id.error_layout).getVisibility());

        // Can't directly test the play button drawable so instead check the a11y string.
        assertEquals("Play", mLayout.findViewById(R.id.play_button).getContentDescription());
    }

    @Test
    public void testErrorState() {
        mLayout.onPlaybackStateChanged(PlaybackListener.State.ERROR);

        assertEquals(View.GONE, mLayout.findViewById(R.id.progress_bar).getVisibility());

        // Only the error layout is visible.
        assertEquals(View.GONE, mLayout.findViewById(R.id.buffering_layout).getVisibility());
        assertEquals(View.GONE, mLayout.findViewById(R.id.normal_layout).getVisibility());
        assertEquals(View.VISIBLE, mLayout.findViewById(R.id.error_layout).getVisibility());
    }

    @Test
    public void testSetTitle() {
        mLayout.onPlaybackStateChanged(PlaybackListener.State.PLAYING);
        mLayout.setTitle("Title");
        assertEquals("Title", ((TextView) mLayout.findViewById(R.id.title)).getText());
    }

    @Test
    public void testSetSubtitle() {
        mLayout.onPlaybackStateChanged(PlaybackListener.State.PLAYING);
        mLayout.setPlaybackMode(PlaybackMode.OVERVIEW);
        assertEquals(
                "AI playback", ((TextView) mLayout.findViewById(R.id.subtitle)).getText());
    }

    @Test
    public void testSetProgress() {
        mLayout.onPlaybackStateChanged(PlaybackListener.State.PLAYING);
        mLayout.setProgress(0.5f);
        // Progress values range from 0 to 1000.
        assertEquals(500, ((ProgressBar) mLayout.findViewById(R.id.progress_bar)).getProgress());
    }

    @Test
    public void testCloseButtonClick() {
        mLayout.setInteractionHandler(mInteractionHandler);
        mLayout.onPlaybackStateChanged(PlaybackListener.State.PLAYING);

        assertTrue(mLayout.findViewById(R.id.close_button).performClick());
        verify(mInteractionHandler).onCloseClick();
    }

    @Test
    public void testExpandClick() {
        mLayout.setInteractionHandler(mInteractionHandler);
        mLayout.onPlaybackStateChanged(PlaybackListener.State.PLAYING);

        assertTrue(mLayout.findViewById(R.id.mini_player_container).performClick());
        verify(mInteractionHandler).onMiniPlayerExpandClick();
    }

    @Test
    public void testPlayButtonClick() {
        mLayout.setInteractionHandler(mInteractionHandler);
        mLayout.onPlaybackStateChanged(PlaybackListener.State.PLAYING);

        assertTrue(mLayout.findViewById(R.id.play_button).performClick());
        verify(mInteractionHandler).onPlayPauseClick();
    }

    @Test
    public void testFadeInWithoutAnimation() {
        assertEquals(0f, mLayout.getAlpha(), /* delta= */ 0f);

        mLayout.enableAnimations(false);
        mLayout.changeOpacity(0f, 1f);

        assertNull(mLayout.getAnimatorForTesting());
        assertEquals(1f, mLayout.getAlpha(), /* delta= */ 0f);
        verify(mMediator).onFullOpacityReached(any(View.class));
    }

    @Test
    public void testFadeInWithAnimation() {
        assertEquals(0f, mLayout.getAlpha(), /* delta= */ 0f);

        mLayout.enableAnimations(true);
        mLayout.changeOpacity(0f, 1f);

        ObjectAnimator animator = mLayout.getAnimatorForTesting();
        assertNotNull(animator);
        assertEquals(300L, animator.getDuration());

        animator.end();
        assertEquals(1f, mLayout.getAlpha(), /* delta= */ 0f);
        verify(mMediator).onFullOpacityReached(any(View.class));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testFade_controlsInBrowser_fadesProgressBarWithContents() {
        View contents = mLayout.findViewById(R.id.mini_player_container);
        View progressBar = mLayout.findViewById(R.id.progress_bar);
        mLayout.enableAnimations(false);

        // The backdrop shows while the bottom controls grow, without the contents or the progress
        // bar, which is drawn on the backdrop outside the contents.
        mLayout.showBackdropOnly();
        assertEquals(1f, mLayout.getAlpha(), /* delta= */ 0f);
        assertEquals(0f, contents.getAlpha(), /* delta= */ 0f);
        assertEquals(0f, progressBar.getAlpha(), /* delta= */ 0f);

        // The progress bar fades in and out with the contents, while the backdrop stays opaque.
        mLayout.changeOpacity(0f, 1f);
        assertEquals(1f, mLayout.getAlpha(), /* delta= */ 0f);
        assertEquals(1f, contents.getAlpha(), /* delta= */ 0f);
        assertEquals(1f, progressBar.getAlpha(), /* delta= */ 0f);

        mLayout.enableAnimations(true);
        mLayout.changeOpacity(1f, 0f);
        ObjectAnimator animator = mLayout.getAnimatorForTesting();
        assertNotNull(animator);
        animator.setCurrentFraction(0.5f);
        assertEquals(contents.getAlpha(), progressBar.getAlpha(), /* delta= */ 0f);
        animator.end();
        assertEquals(1f, mLayout.getAlpha(), /* delta= */ 0f);
        assertEquals(0f, contents.getAlpha(), /* delta= */ 0f);
        assertEquals(0f, progressBar.getAlpha(), /* delta= */ 0f);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testFadeOutWithoutAnimation() {
        // Fade in first.
        mLayout.enableAnimations(false);
        mLayout.changeOpacity(0f, 1f);

        // Ensure we're starting with full opacity.
        assertEquals(1f, mLayout.getAlpha(), /* delta= */ 0f);

        // Fade out.
        mLayout.changeOpacity(1f, 0f);

        assertNull(mLayout.getAnimatorForTesting());
        assertEquals(0f, mLayout.getAlpha(), /* delta= */ 0f);
        verify(mMediator).onZeroOpacityReached();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.CONTROLS_IN_BROWSER)
    public void testFadeOutWithAnimation() {
        // Fade in first.
        mLayout.enableAnimations(false);
        mLayout.changeOpacity(0f, 1f);

        // Ensure we're starting with full opacity.
        assertEquals(1f, mLayout.getAlpha(), /* delta= */ 0f);

        // Fade out.
        mLayout.enableAnimations(true);
        mLayout.changeOpacity(1f, 0f);

        ObjectAnimator animator = mLayout.getAnimatorForTesting();
        assertNotNull(animator);
        assertEquals(300L, animator.getDuration());

        animator.end();
        assertEquals(0f, mLayout.getAlpha(), /* delta= */ 0f);
        verify(mMediator).onZeroOpacityReached();
    }

    @Test
    public void testAlreadyFadedInAndOut() {
        mLayout.enableAnimations(false);

        // 0 -> 1
        mLayout.changeOpacity(0f, 1f);
        verify(mMediator).onFullOpacityReached(any(View.class));
        reset(mMediator);

        // 0 -> 1 again has no effect.
        mLayout.changeOpacity(0f, 1f);
        verify(mMediator, never()).onFullOpacityReached(any(View.class));

        // 1 -> 0
        mLayout.changeOpacity(1f, 0f);
        verify(mMediator).onZeroOpacityReached();
        reset(mMediator);

        // 1 -> 0 again has no effect.
        mLayout.changeOpacity(1f, 0f);
        verify(mMediator, never()).onZeroOpacityReached();
    }

    @Test
    public void testDestroyCancelsAnimation() {
        mLayout.enableAnimations(true);
        mLayout.changeOpacity(0f, 1f);
        assertNotNull(mLayout.getAnimatorForTesting());

        mLayout.destroy();
        assertNull(mLayout.getAnimatorForTesting());
    }

    @Test
    public void testOnLayoutZeroHeight() {
        mLayout.onLayout(true, 0, 0, 0, 0);
        verify(mMediator, never()).onHeightKnown(anyInt());
    }

    @Test
    public void testOnLayoutGetsHeight() {
        View backdrop = mLayout.findViewById(R.id.backdrop);
        backdrop.measure(
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(187, View.MeasureSpec.EXACTLY));

        mLayout.onLayout(true, 0, 0, 0, 0);
        assertEquals(187, backdrop.getHeight());

        verify(mMediator).onHeightKnown(eq(187));
    }

    @Test
    @Config(qualifiers = "night")
    public void testDarkModeBackgroundColor() {
        View backdrop = mLayout.findViewById(R.id.backdrop);
        backdrop.setBackgroundColor(Color.TRANSPARENT);
        mLayout.onFinishInflate();
        int bg = SemanticColorUtils.getDefaultBgColor(mActivity);
        assertEquals(bg, ((ColorDrawable) backdrop.getBackground()).getColor());
        verify(mMediator).onBackgroundColorUpdated(eq(bg));
    }
}
