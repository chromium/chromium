// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_bottom_sheet;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;

import android.graphics.Color;
import android.view.View;
import android.widget.FrameLayout;

import androidx.test.filters.MediumTest;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.MethodRule;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.params.MethodParamAnnotationRule;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseMethodParameterBefore;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.context_sharing.R;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.NightModeTestUtils;
import org.chromium.ui.test.util.NightModeTestUtils.NightModeParams;
import org.chromium.ui.test.util.RenderTestRule;

import java.io.IOException;

/** Render tests for {@link TabBottomSheetSkeletonView}. */
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@Batch(Batch.PER_CLASS)
public class TabBottomSheetSkeletonRenderTest {
    // Glic passes kColorGlicBackground and kColorGlicPlaceholderElem from
    // chrome_color_mixer.cc as the skeleton colors.
    private static final int LIGHT_BACKGROUND_COLOR = Color.rgb(0xFD, 0xFC, 0xFC);
    private static final int DARK_BACKGROUND_COLOR = Color.BLACK;
    private static final int LIGHT_PLACEHOLDER_ELEM_COLOR = Color.rgb(0xEF, 0xF3, 0xFA);
    private static final int DARK_PLACEHOLDER_ELEM_COLOR = Color.rgb(0x33, 0x34, 0x38);
    private static final int SKELETON_HEIGHT_DP = 600;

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
    private TabBottomSheetSkeletonCoordinator mCoordinator;
    private View mSkeletonView;
    private int mSkeletonHeightPx;
    private boolean mNightModeEnabled;

    @UseMethodParameterBefore(NightModeParams.class)
    public void setUpNightMode(boolean nightModeEnabled) {
        mNightModeEnabled = nightModeEnabled;
        NightModeTestUtils.setUpNightModeForBlankUiTestActivity(nightModeEnabled);
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
    }

    @Before
    public void setUp() {
        mActivityTestRule.launchActivity(null);
        mActivity = mActivityTestRule.getActivity();
        mSkeletonHeightPx = ViewUtils.dpToPx(mActivity, SKELETON_HEIGHT_DP);
        mSkeletonView =
                runOnUiThreadBlocking(
                        () -> {
                            FrameLayout parentView = new FrameLayout(mActivity);
                            mActivity.setContentView(parentView);
                            mCoordinator =
                                    new TabBottomSheetSkeletonCoordinator(
                                            mActivity,
                                            mNightModeEnabled
                                                    ? DARK_BACKGROUND_COLOR
                                                    : LIGHT_BACKGROUND_COLOR,
                                            mNightModeEnabled
                                                    ? DARK_PLACEHOLDER_ELEM_COLOR
                                                    : LIGHT_PLACEHOLDER_ELEM_COLOR,
                                            R.drawable.ic_spark_4c_16dp);
                            // Keep the wave animation off so the element alphas are stable.
                            mCoordinator.setIsResizing(false);
                            View skeletonView = mCoordinator.getView();
                            skeletonView.setVisibility(View.VISIBLE);
                            parentView.addView(
                                    skeletonView,
                                    new FrameLayout.LayoutParams(
                                            FrameLayout.LayoutParams.MATCH_PARENT,
                                            mSkeletonHeightPx));
                            return skeletonView;
                        });
    }

    @After
    public void tearDown() {
        if (mCoordinator != null) {
            runOnUiThreadBlocking(mCoordinator::destroy);
        }
        NightModeTestUtils.tearDownNightModeForBlankUiTestActivity();
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @UseMethodParameter(NightModeParams.class)
    public void testSkeletonView(boolean nightModeEnabled) throws IOException {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(mSkeletonView.getWidth(), Matchers.greaterThan(0));
                    Criteria.checkThat(mSkeletonView.getHeight(), Matchers.greaterThan(0));
                });
        // Proximity alphas depend on the laid out header and bar positions.
        runOnUiThreadBlocking(() -> mCoordinator.updateVisibleHeight(mSkeletonHeightPx));

        mRenderTestRule.render(mSkeletonView, "tab_bottom_sheet_skeleton_view");
    }
}
