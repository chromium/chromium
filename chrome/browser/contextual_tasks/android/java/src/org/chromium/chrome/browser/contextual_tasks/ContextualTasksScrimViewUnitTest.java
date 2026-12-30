// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.contextual_tasks;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.animation.ValueAnimator;
import android.content.Context;
import android.content.res.Configuration;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.GraphicsMode;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link ContextualTasksScrimView} and its component provider. */
@RunWith(BaseRobolectricTestRunner.class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class ContextualTasksScrimViewUnitTest {
    private static final float EPSILON = 0.001f;
    private static final int TEST_BG_COLOR = 0xFF22242B;
    private static final int TEST_CARD_COLOR = 0xFF333438;
    private static final String TEST_ERROR_TITLE = "Protected page";
    private static final String TEST_ERROR_DESC = "This page cannot be shared.";

    private Context mContext;
    private float mOriginalDurationScale;

    @Before
    public void setUp() {
        mOriginalDurationScale = ValueAnimator.getDurationScale();
        ValueAnimator.setDurationScale(1.0f);
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
    }

    @After
    public void tearDown() {
        ValueAnimator.setDurationScale(mOriginalDurationScale);
    }

    @Test
    public void testCreate_AppliesColorsTextAndDefaultGhostLoaderState() {
        ContextualTasksScrimView view =
                ContextualTasksScrimView.create(
                        mContext,
                        TEST_BG_COLOR,
                        TEST_CARD_COLOR,
                        TEST_ERROR_TITLE,
                        TEST_ERROR_DESC);

        assertEquals(TEST_BG_COLOR, ((ColorDrawable) view.getBackground()).getColor());
        assertEquals(12, view.getCardsForTesting().size());
        for (View card : view.getCardsForTesting()) {
            assertEquals(
                    TEST_CARD_COLOR,
                    ((GradientDrawable) card.getBackground()).getColor().getDefaultColor());
        }
        assertEquals(
                View.VISIBLE,
                view.findViewById(R.id.contextual_tasks_scrim_ghost_loader).getVisibility());
        assertEquals(
                View.GONE,
                view.findViewById(R.id.contextual_tasks_scrim_error_page).getVisibility());
        assertEquals(
                TEST_ERROR_TITLE,
                ((TextView) view.findViewById(R.id.contextual_tasks_scrim_error_title)).getText());
        assertEquals(
                TEST_ERROR_DESC,
                ((TextView) view.findViewById(R.id.contextual_tasks_scrim_error_description))
                        .getText());
        assertEquals(
                ContextualTasksScrimView.ERROR_ICON_COLOR_LIGHT,
                ((ImageView) view.findViewById(R.id.contextual_tasks_scrim_error_icon))
                        .getImageTintList()
                        .getDefaultColor());
        assertEquals(
                ContextualTasksScrimView.ERROR_TITLE_COLOR_LIGHT,
                ((TextView) view.findViewById(R.id.contextual_tasks_scrim_error_title))
                        .getCurrentTextColor());
        assertEquals(
                ContextualTasksScrimView.ERROR_DESCRIPTION_COLOR_LIGHT,
                ((TextView) view.findViewById(R.id.contextual_tasks_scrim_error_description))
                        .getCurrentTextColor());
        assertFalse(view.isShowingErrorPageForTesting());
        assertFalse(view.isAnimatingForTesting());
    }

    @Test
    public void testVisibilityAndErrorMode_TogglesAnimation() {
        ContextualTasksScrimView view =
                ContextualTasksScrimView.create(
                        mContext,
                        TEST_BG_COLOR,
                        TEST_CARD_COLOR,
                        TEST_ERROR_TITLE,
                        TEST_ERROR_DESC);

        view.onVisibilityAggregated(true);
        assertTrue(view.isAnimatingForTesting());

        // Switching to the error page stops the pulse animation, resets card alpha, and reveals
        // the error container.
        for (View card : view.getCardsForTesting()) {
            card.setAlpha(ContextualTasksScrimView.LOW_OPACITY);
        }
        view.setShowErrorPage(true);
        assertTrue(view.isShowingErrorPageForTesting());
        assertFalse(view.isAnimatingForTesting());
        assertEquals(
                View.GONE,
                view.findViewById(R.id.contextual_tasks_scrim_ghost_loader).getVisibility());
        assertEquals(
                View.VISIBLE,
                view.findViewById(R.id.contextual_tasks_scrim_error_page).getVisibility());
        for (View card : view.getCardsForTesting()) {
            assertEquals(ContextualTasksScrimView.HIGH_OPACITY, card.getAlpha(), EPSILON);
        }

        // Switching back while still visible resumes the pulse animation.
        view.setShowErrorPage(false);
        assertFalse(view.isShowingErrorPageForTesting());
        assertTrue(view.isAnimatingForTesting());

        // Hiding/detaching stops the animation and resets card alpha.
        for (View card : view.getCardsForTesting()) {
            card.setAlpha(ContextualTasksScrimView.LOW_OPACITY);
        }
        view.onVisibilityAggregated(false);
        assertFalse(view.isAnimatingForTesting());
        for (View card : view.getCardsForTesting()) {
            assertEquals(ContextualTasksScrimView.HIGH_OPACITY, card.getAlpha(), EPSILON);
        }
    }

    @Test
    public void testAnimatorsDisabled_DoesNotAnimate() {
        ValueAnimator.setDurationScale(0.0f);
        ContextualTasksScrimView view =
                ContextualTasksScrimView.create(
                        mContext,
                        TEST_BG_COLOR,
                        TEST_CARD_COLOR,
                        TEST_ERROR_TITLE,
                        TEST_ERROR_DESC);

        view.onVisibilityAggregated(true);
        assertFalse(view.isAnimatingForTesting());
    }

    @Test
    public void testProvider_SyncsModeAcrossCreationWindowMoveAndDestroy() {
        ContextualTasksSidePanelComponentProvider provider =
                new ContextualTasksSidePanelComponentProvider(TEST_ERROR_TITLE, TEST_ERROR_DESC);

        // Mode set before creation is applied when the scrim view is lazily inflated.
        provider.setShowErrorPage(true);
        ContextualTasksScrimView first =
                (ContextualTasksScrimView)
                        provider.createScrimView(mContext, TEST_BG_COLOR, TEST_CARD_COLOR);
        assertNotNull(first);
        assertTrue(first.isShowingErrorPageForTesting());

        // Updates while attached propagate to the current scrim view.
        provider.setShowErrorPage(false);
        assertFalse(first.isShowingErrorPageForTesting());

        // A subsequent creation (e.g. window move) returns a fresh view with the latest mode.
        provider.setShowErrorPage(true);
        ContextualTasksScrimView second =
                (ContextualTasksScrimView)
                        provider.createScrimView(mContext, TEST_BG_COLOR, TEST_CARD_COLOR);
        assertNotNull(second);
        assertNotSame(first, second);
        assertTrue(second.isShowingErrorPageForTesting());

        // Destroy prevents creating further views and ignores later updates.
        provider.destroy();
        assertNull(provider.createScrimView(mContext, TEST_BG_COLOR, TEST_CARD_COLOR));
        provider.setShowErrorPage(false);
        assertTrue(second.isShowingErrorPageForTesting());
    }

    @Test
    public void testProvider_UsesDesktopScrimColorsInLightAndDarkMode() {
        ContextualTasksSidePanelComponentProvider provider =
                new ContextualTasksSidePanelComponentProvider(TEST_ERROR_TITLE, TEST_ERROR_DESC);

        Context lightContext = createThemedContext(Configuration.UI_MODE_NIGHT_NO);
        ContextualTasksScrimView lightView =
                (ContextualTasksScrimView) provider.createScrimView(lightContext, 0, 0);
        assertNotNull(lightView);
        assertEquals(
                ContextualTasksScrimView.BACKGROUND_COLOR_LIGHT,
                ((ColorDrawable) lightView.getBackground()).getColor());
        assertEquals(
                ContextualTasksScrimView.CARD_COLOR_LIGHT,
                ((GradientDrawable) lightView.getCardsForTesting().get(0).getBackground())
                        .getColor()
                        .getDefaultColor());

        Context darkContext = createThemedContext(Configuration.UI_MODE_NIGHT_YES);
        ContextualTasksScrimView darkView =
                (ContextualTasksScrimView) provider.createScrimView(darkContext, 0, 0);
        assertNotNull(darkView);
        assertEquals(
                ContextualTasksScrimView.BACKGROUND_COLOR_DARK,
                ((ColorDrawable) darkView.getBackground()).getColor());
        assertEquals(
                ContextualTasksScrimView.CARD_COLOR_DARK,
                ((GradientDrawable) darkView.getCardsForTesting().get(0).getBackground())
                        .getColor()
                        .getDefaultColor());
        assertEquals(
                ContextualTasksScrimView.ERROR_ICON_COLOR_DARK,
                ((ImageView) darkView.findViewById(R.id.contextual_tasks_scrim_error_icon))
                        .getImageTintList()
                        .getDefaultColor());
        assertEquals(
                ContextualTasksScrimView.ERROR_TITLE_COLOR_DARK,
                ((TextView) darkView.findViewById(R.id.contextual_tasks_scrim_error_title))
                        .getCurrentTextColor());
        assertEquals(
                ContextualTasksScrimView.ERROR_DESCRIPTION_COLOR_DARK,
                ((TextView) darkView.findViewById(R.id.contextual_tasks_scrim_error_description))
                        .getCurrentTextColor());
    }

    private Context createThemedContext(int nightMode) {
        Configuration config = new Configuration(mContext.getResources().getConfiguration());
        config.uiMode = (config.uiMode & ~Configuration.UI_MODE_NIGHT_MASK) | nightMode;
        return new ContextThemeWrapper(
                mContext.createConfigurationContext(config), R.style.Theme_BrowserUI_DayNight);
    }
}
