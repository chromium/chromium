// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.touch_to_fill.password_generation;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.base.test.util.ApplicationTestUtils.finishActivity;
import static org.chromium.chrome.browser.night_mode.ChromeNightModeTestUtils.tearDownNightModeAfterChromeActivityDestroyed;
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

import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.night_mode.ChromeNightModeTestUtils;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.BottomSheetFacility;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.prefs.PrefService;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.test.util.RenderTestRule.Component;

import java.io.IOException;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/**
 * These tests render screenshots of touch to fill for credit cards sheet and compare them to a gold
 * standard.
 */
@RunWith(ParameterizedRunner.class)
@Batch(Batch.PER_CLASS)
public class TouchToFillPasswordGenerationRenderTest {
    @ParameterAnnotations.ClassParameter
    private static final List<ParameterSet> sClassParams =
            Arrays.asList(
                    new ParameterSet().value(false, false).name("Default"),
                    new ParameterSet().value(false, true).name("RTL"),
                    new ParameterSet().value(true, false).name("NightMode"));

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(1)
                    .setBugComponent(Component.UI_BROWSER_AUTOFILL)
                    .build();

    @Mock private TouchToFillPasswordGenerationCoordinator.Delegate mDelegateMock;
    @Mock private PrefService mPrefService;

    private final boolean mUseRtlLayout;
    private Configuration mOriginalConfiguration;
    private WebPageStation mPage;
    private BottomSheetController mBottomSheetController;
    private TouchToFillPasswordGenerationCoordinator mCoordinator;
    private static final String sGeneratedPassword = "Strong generated password";
    private static final String sTestEmailAddress = "test@email.com";

    public TouchToFillPasswordGenerationRenderTest(boolean nightModeEnabled, boolean useRtlLayout) {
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
                        mOriginalConfiguration =
                                new Configuration(activity.getResources().getConfiguration());
                        Configuration config = new Configuration(mOriginalConfiguration);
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
                            new TouchToFillPasswordGenerationCoordinator(
                                    mActivityTestRule.getWebContents(),
                                    mPrefService,
                                    mBottomSheetController,
                                    KeyboardVisibilityDelegate.getInstance(),
                                    mDelegateMock);
                });
    }

    @After
    public void tearDown() {
        if (mOriginalConfiguration != null) {
            runOnUiThreadBlocking(
                    () -> {
                        var activity = mActivityTestRule.getActivity();
                        if (activity != null) {
                            activity.getResources()
                                    .updateConfiguration(
                                            mOriginalConfiguration,
                                            activity.getResources().getDisplayMetrics());
                        }
                        mOriginalConfiguration = null;
                    });
        }
        setRtlForTesting(false);
        try {
            finishActivity(mActivityTestRule.getActivity());
        } catch (Exception e) {
            // Activity was already closed (e.g. due to last test tearing down the suite).
        }
        runOnUiThreadBlocking(() -> tearDownNightModeAfterChromeActivityDestroyed());
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowsOneCard() throws IOException {
        BottomSheetFacility<WebPageStation> bottomSheet =
                mPage.runOnUiThreadTo(
                                () ->
                                        mCoordinator.show(
                                                sGeneratedPassword,
                                                sTestEmailAddress,
                                                mPage.getActivity()))
                        .enterFacility(new BottomSheetFacility<>());

        mRenderTestRule.render(
                bottomSheet.bottomSheetViewElement.value(),
                "touch_to_fill_password_generation_bottom_sheet");
    }
}
