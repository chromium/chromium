// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.actor.ui;

import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;

import androidx.constraintlayout.widget.ConstraintLayout;
import androidx.test.filters.MediumTest;

import org.hamcrest.Matchers;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.MethodRule;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.MethodParamAnnotationRule;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.actor.R;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.ui.test.util.AutoResetBlankUiTestActivityRule;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.NightModeTestUtils;
import org.chromium.ui.test.util.RenderTestRule;

import java.io.IOException;

/** Render tests for the Actor indicator shown on Grid Tab Switcher tab thumbnails. */
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@Batch(Batch.PER_CLASS)
public class ActorGtsTabIndicatorRenderTest {
    private static final int THUMBNAIL_WIDTH_DP = 160;
    private static final int THUMBNAIL_HEIGHT_DP = 200;

    @Rule
    public final AutoResetBlankUiTestActivityRule mActivityTestRule =
            new AutoResetBlankUiTestActivityRule();

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setBugComponent(RenderTestRule.Component.UI_BROWSER_GLIC)
                    .setRevision(0)
                    .build();

    @Rule public final MethodRule mMethodParamAnnotationProcessor = new MethodParamAnnotationRule();

    private BlankUiTestActivity mActivity;

    @ParameterAnnotations.UseMethodParameterBefore(NightModeTestUtils.NightModeParams.class)
    public void setUpNightMode(boolean nightModeEnabled) {
        mActivityTestRule.setNightModeEnabled(nightModeEnabled);
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
    }

    @Before
    public void setUp() {
        mActivityTestRule.launchActivity(null);
        mActivity = mActivityTestRule.getActivity();
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    @ParameterAnnotations.UseMethodParameter(NightModeTestUtils.NightModeParams.class)
    public void testActiveTaskIndicator(boolean nightModeEnabled) throws IOException {
        ConstraintLayout container =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            float density = mActivity.getResources().getDisplayMetrics().density;
                            ConstraintLayout host = new ConstraintLayout(mActivity);
                            host.setBackgroundColor(
                                    SemanticColorUtils.getDefaultBgColor(mActivity));

                            // Mirrors the GTS card thumbnail that the indicator is constrained to.
                            View thumbnail = new View(mActivity);
                            thumbnail.setId(R.id.tab_thumbnail);
                            thumbnail.setBackgroundColor(
                                    SemanticColorUtils.getCardBackgroundColor(mActivity));
                            host.addView(
                                    thumbnail,
                                    new ConstraintLayout.LayoutParams(
                                            ViewGroup.LayoutParams.MATCH_PARENT,
                                            ViewGroup.LayoutParams.MATCH_PARENT));

                            LayoutInflater.from(mActivity)
                                    .inflate(R.layout.actor_gts_tab_indicator, host, true);
                            ImageView overlay = host.findViewById(R.id.actor_thumbnail_overlay);
                            overlay.setImageDrawable(
                                    InnerGlowDrawable.createGtsPreviewGlow(mActivity));
                            host.findViewById(R.id.actor_ui_container).setVisibility(View.VISIBLE);

                            mActivity.setContentView(
                                    host,
                                    new ViewGroup.LayoutParams(
                                            Math.round(THUMBNAIL_WIDTH_DP * density),
                                            Math.round(THUMBNAIL_HEIGHT_DP * density)));
                            return host;
                        });

        CriteriaHelper.pollUiThread(
                () -> {
                    View overlay = container.findViewById(R.id.actor_thumbnail_overlay);
                    Criteria.checkThat(overlay.getWidth(), Matchers.greaterThan(0));
                    Criteria.checkThat(overlay.getHeight(), Matchers.greaterThan(0));
                });

        mRenderTestRule.render(container, "actor_gts_tab_indicator");
    }
}
