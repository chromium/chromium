// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.touch_to_fill.autofill;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.ui.base.LocalizationUtils.setRtlForTesting;

import android.content.res.Configuration;
import android.view.View;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.night_mode.ChromeNightModeTestUtils;
import org.chromium.chrome.browser.touch_to_fill.common.BottomSheetFocusHelper;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.BottomSheetFacility;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.ui.test.util.RenderTestRule.Component;

import java.io.IOException;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/**
 * Render tests for {@link TouchToFillAutofillView}, checking the Personal Context Notice bottom
 * sheet against gold standards.
 */
@DoNotBatch(reason = "The tests can't be batched because they run for different set-ups.")
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
public class TouchToFillAutofillRenderTest {
    @ParameterAnnotations.ClassParameter
    private static final List<ParameterSet> sClassParams =
            Arrays.asList(
                    new ParameterSet().value(false, false).name("Default"),
                    new ParameterSet().value(false, true).name("RTL"),
                    new ParameterSet().value(true, false).name("NightMode"));

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(5)
                    .setDescription("Convert fre_product_logo PNGs to VectorDrawable")
                    .setBugComponent(Component.UI_BROWSER_AUTOFILL)
                    .build();

    @Mock private TouchToFillAutofillComponent.Delegate mDelegateMock;
    @Mock private BottomSheetFocusHelper mBottomSheetFocusHelper;

    private final boolean mUseRtlLayout;

    private BottomSheetController mBottomSheetController;
    private TouchToFillAutofillCoordinator mCoordinator;
    private WebPageStation mPage;

    public TouchToFillAutofillRenderTest(boolean nightModeEnabled, boolean useRtlLayout) {
        mUseRtlLayout = useRtlLayout;
        setRtlForTesting(useRtlLayout);
        ChromeNightModeTestUtils.setUpNightModeForChromeActivity(nightModeEnabled);
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
        mRenderTestRule.setVariantPrefix(useRtlLayout ? "RTL" : "LTR");
    }

    @Before
    public void setUp() throws InterruptedException {
        mPage = mActivityTestRule.startOnBlankPage();
        mActivityTestRule.waitForActivityCompletelyLoaded();
        if (mUseRtlLayout) {
            runOnUiThreadBlocking(
                    () -> {
                        var activity = mPage.getActivity();
                        Configuration config =
                                new Configuration(activity.getResources().getConfiguration());
                        config.setLayoutDirection(Locale.forLanguageTag("ar"));
                        activity.getResources()
                                .updateConfiguration(
                                        config, activity.getResources().getDisplayMetrics());
                        activity.getWindow()
                                .getDecorView()
                                .setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
                    });
        }
        mBottomSheetController =
                mActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getBottomSheetController();
        runOnUiThreadBlocking(
                () -> {
                    mCoordinator =
                            new TouchToFillAutofillCoordinator(
                                    mActivityTestRule.getActivity(),
                                    mBottomSheetController,
                                    mDelegateMock,
                                    mBottomSheetFocusHelper);
                });
    }

    @After
    public void tearDown() {
        runOnUiThreadBlocking(() -> mCoordinator.hide());
        setRtlForTesting(false);
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowsPersonalContextNotice() throws IOException {
        BottomSheetFacility<WebPageStation> bottomSheet =
                mPage.runOnUiThreadTo(() -> mCoordinator.showPersonalContextNotice())
                        .enterFacility(new BottomSheetFacility<>());

        View bottomSheetView = bottomSheet.bottomSheetViewElement.value();
        mRenderTestRule.render(bottomSheetView, "touch_to_fill_autofill_personal_context_notice");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowsPrivateInferenceNotice() throws IOException {
        BottomSheetFacility<WebPageStation> bottomSheet =
                mPage.runOnUiThreadTo(() -> mCoordinator.showPrivateInferenceNotice())
                        .enterFacility(new BottomSheetFacility<>());

        View bottomSheetView = bottomSheet.bottomSheetViewElement.value();
        mRenderTestRule.render(bottomSheetView, "touch_to_fill_autofill_private_inference_notice");
    }
}
