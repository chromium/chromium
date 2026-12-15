// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_bottom_sheet;

import static org.junit.Assert.assertEquals;

import android.graphics.Color;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import androidx.test.filters.MediumTest;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.MethodRule;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.params.MethodParamAnnotationRule;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.NightModeTestUtils;
import org.chromium.ui.test.util.RenderTestRule;

import java.io.IOException;

/** Render tests for {@link LegacyResizingPlaceholderCoordinator}. */
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@Batch(Batch.PER_CLASS)
public class LegacyResizingPlaceholderRenderTest {
    // Matches kColorGlicBackground in light mode.
    private static final int LIGHT_BACKGROUND_COLOR = Color.rgb(0xFD, 0xFC, 0xFC);
    private static final int PLACEHOLDER_HEIGHT_DP = 600;

    @Rule
    public final BaseActivityTestRule<BlankUiTestActivity> mActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setBugComponent(RenderTestRule.Component.UI_BROWSER_GLIC)
                    .setRevision(0)
                    .build();

    @Rule public final MethodRule mMethodParamAnnotationProcessor = new MethodParamAnnotationRule();

    private BlankUiTestActivity mActivity;
    private FrameLayout mParentView;
    private LegacyResizingPlaceholderCoordinator mCoordinator;

    @ParameterAnnotations.UseMethodParameterBefore(NightModeTestUtils.NightModeParams.class)
    public void setUpNightMode(boolean nightModeEnabled) {
        NightModeTestUtils.setUpNightModeForBlankUiTestActivity(nightModeEnabled);
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
    }

    @Before
    public void setUp() {
        mActivityTestRule.launchActivity(null);
        mActivity = mActivityTestRule.getActivity();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mParentView = new FrameLayout(mActivity);
                    mActivity.setContentView(mParentView);
                });
    }

    @After
    public void tearDown() {
        if (mCoordinator != null) {
            ThreadUtils.runOnUiThreadBlocking(() -> mCoordinator.destroy());
        }
        NightModeTestUtils.tearDownNightModeForBlankUiTestActivity();
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @ParameterAnnotations.UseMethodParameter(NightModeTestUtils.NightModeParams.class)
    public void testRender_ResizingView(boolean nightModeEnabled) throws IOException {
        int heightPx = ViewUtils.dpToPx(mActivity, PLACEHOLDER_HEIGHT_DP);
        View view =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            mCoordinator =
                                    new LegacyResizingPlaceholderCoordinator(
                                            mActivity,
                                            nightModeEnabled
                                                    ? Color.BLACK
                                                    : LIGHT_BACKGROUND_COLOR);
                            View placeholder = mCoordinator.getView();
                            placeholder.setVisibility(View.VISIBLE);
                            mParentView.addView(
                                    placeholder,
                                    new FrameLayout.LayoutParams(
                                            ViewGroup.LayoutParams.MATCH_PARENT, heightPx));
                            return placeholder;
                        });

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(view.getWidth(), Matchers.greaterThan(0));
                    Criteria.checkThat(view.getHeight(), Matchers.is(heightPx));
                });

        // The content alpha depends on its measured height, so update it after layout.
        ThreadUtils.runOnUiThreadBlocking(() -> mCoordinator.updateVisibleHeight(heightPx));
        assertEquals(
                1.0f,
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mCoordinator.getResizingContentForTesting().getAlpha()),
                0.0f);

        mRenderTestRule.render(view, "tab_bottom_sheet_resizing_view");
    }
}
