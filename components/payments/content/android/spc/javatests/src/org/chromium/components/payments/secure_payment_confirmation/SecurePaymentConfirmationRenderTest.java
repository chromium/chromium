// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.payments.secure_payment_confirmation;

import static com.google.common.truth.Truth.assertThat;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.base.test.util.ApplicationTestUtils.finishActivity;
import static org.chromium.ui.base.LocalizationUtils.setRtlForTesting;

import static java.util.Collections.emptyList;

import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Bitmap.Config;
import android.graphics.Color;
import android.view.View;

import androidx.test.filters.LargeTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.chrome.browser.night_mode.ChromeNightModeTestUtils;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.BottomSheetFacility;
import org.chromium.components.payments.PaymentApp.PaymentEntityLogo;
import org.chromium.ui.test.util.RenderTestRule;
import org.chromium.ui.test.util.RenderTestRule.Component;

import java.io.IOException;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.Objects;

@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@Batch(Batch.PER_CLASS)
// Covers the legacy bottom sheet. With Adaptive UI, desktop shows SPC in a dialog.
// SecurePaymentConfirmationAdaptiveUiRenderTest renders the Adaptive UI sheet and dialog, and
// SecurePaymentConfirmationDesktopDialogTest tests the desktop dialog.
@DisableFeatures("AndroidAdaptiveUiTransitions")
public class SecurePaymentConfirmationRenderTest {
    @ParameterAnnotations.ClassParameter
    private static final List<ParameterSet> sClassParams =
            Arrays.asList(
                    new ParameterSet()
                            .value(
                                    /* darkModeEnabled */ false, /* useRtlLayout */
                                    false, /* informOnly */
                                    false, /* variantPrefix */
                                    "")
                            .name("LightMode"),
                    new ParameterSet()
                            .value(
                                    /* darkModeEnabled */ false, /* useRtlLayout */
                                    true, /* informOnly */
                                    false, /* variantPrefix */
                                    "RTL")
                            .name("RTL"),
                    new ParameterSet()
                            .value(
                                    /* darkModeEnabled */ true, /* useRtlLayout */
                                    false, /* informOnly */
                                    false, /* variantPrefix */
                                    "")
                            .name("DarkMode"),
                    new ParameterSet()
                            .value(
                                    /* darkModeEnabled */ false, /* useRtlLayout */
                                    false, /* informOnly */
                                    true, /* variantPrefix */
                                    "InformOnly")
                            .name("InformOnlyLightMode"),
                    new ParameterSet()
                            .value(
                                    /* darkModeEnabled */ false, /* useRtlLayout */
                                    true, /* informOnly */
                                    true, /* variantPrefix */
                                    "InformOnlyRTL")
                            .name("InformOnlyRTLLightMode"),
                    new ParameterSet()
                            .value(
                                    /* darkModeEnabled */ true, /* useRtlLayout */
                                    false, /* informOnly */
                                    true, /* variantPrefix */
                                    "InformOnly")
                            .name("InformOnlyDarkMode"));

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule
    public final RenderTestRule mRenderTestRule =
            RenderTestRule.Builder.withPublicCorpus()
                    .setRevision(4)
                    .setDescription("Increased mobile bottom sheet handlebar top padding by 4dp")
                    .setBugComponent(Component.BLINK_PAYMENTS)
                    .build();

    static class TestPaymentEntityLogo implements PaymentEntityLogo {
        private final Bitmap mIcon;
        private final String mLabel;

        TestPaymentEntityLogo(Bitmap icon, String label) {
            mIcon = icon;
            mLabel = label;
        }

        @Override
        public String getLabel() {
            return mLabel;
        }

        @Override
        public Bitmap getIcon() {
            return mIcon;
        }
    }

    private WebPageStation mPage;
    private Configuration mOriginalConfiguration;
    private final boolean mInformOnly;
    private final boolean mUseRtlLayout;

    public SecurePaymentConfirmationRenderTest(
            boolean darkModeEnabled,
            boolean useRtlLayout,
            boolean informOnly,
            String variantPrefix) {
        ChromeNightModeTestUtils.setUpNightModeForChromeActivity(darkModeEnabled);
        mInformOnly = informOnly;
        mUseRtlLayout = useRtlLayout;

        mRenderTestRule.setNightModeEnabled(darkModeEnabled);
        mRenderTestRule.setVariantPrefix(variantPrefix);
    }

    @Before
    public void setUp() throws InterruptedException {
        setRtlForTesting(mUseRtlLayout);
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
    }

    @After
    public void tearDown() {
        if (mOriginalConfiguration != null) {
            runOnUiThreadBlocking(
                    () -> {
                        var activity = mActivityTestRule.getActivity();
                        activity.getResources()
                                .updateConfiguration(
                                        mOriginalConfiguration,
                                        activity.getResources().getDisplayMetrics());
                        mOriginalConfiguration = null;
                    });
        }
        setRtlForTesting(false);
        try {
            finishActivity(mActivityTestRule.getActivity());
        } catch (Exception e) {
            // Activity was already closed (e.g. due to last test tearing down the suite).
        }
        ChromeNightModeTestUtils.tearDownNightModeAfterChromeActivityDestroyed();
    }

    @Test
    @LargeTest
    @Feature({"RenderTest"})
    public void testShow() throws IOException {
        BottomSheetFacility<WebPageStation> sheet =
                openSheet(
                        () -> {
                            createController(
                                            /* showOptOut= */ false,
                                            /* primaryLabelsOnly= */ false,
                                            /* numberOfPaymentEntitiesLogos= */ 2)
                                    .show();
                        });

        mRenderTestRule.render(sheet.bottomSheetViewElement.value(), "default");
    }

    @Test
    @LargeTest
    @Feature({"RenderTest"})
    public void testShowOnePaymentEntityLogos() throws IOException {
        BottomSheetFacility<WebPageStation> sheet =
                openSheet(
                        () -> {
                            createController(
                                            /* showOptOut= */ false,
                                            /* primaryLabelsOnly= */ false,
                                            /* numberOfPaymentEntitiesLogos= */ 1)
                                    .show();
                        });

        mRenderTestRule.render(sheet.bottomSheetViewElement.value(), "one_payment_entity_logo");
    }

    @Test
    @LargeTest
    @Feature({"RenderTest"})
    public void testShowZeroPaymentEntityLogos() throws IOException {
        BottomSheetFacility<WebPageStation> sheet =
                openSheet(
                        () -> {
                            createController(
                                            /* showOptOut= */ false,
                                            /* primaryLabelsOnly= */ false,
                                            /* numberOfPaymentEntitiesLogos= */ 0)
                                    .show();
                        });

        mRenderTestRule.render(sheet.bottomSheetViewElement.value(), "zero_payment_entities_logos");
    }

    @Test
    @LargeTest
    @Feature({"RenderTest"})
    public void testShowOptOut() throws IOException {
        BottomSheetFacility<WebPageStation> sheet =
                openSheet(
                        () -> {
                            createController(
                                            /* showOptOut= */ true,
                                            /* primaryLabelsOnly= */ false,
                                            /* numberOfPaymentEntitiesLogos= */ 2)
                                    .show();
                        });

        mRenderTestRule.render(sheet.bottomSheetViewElement.value(), "opt_out");
    }

    @Test
    @LargeTest
    @Feature({"RenderTest"})
    public void testShowInformOnlyPrimaryLabelsOnly() throws IOException {
        BottomSheetFacility<WebPageStation> sheet =
                openSheet(
                        () -> {
                            createController(
                                            /* showOptOut= */ false,
                                            /* primaryLabelsOnly= */ true,
                                            /* numberOfPaymentEntitiesLogos= */ 2)
                                    .show();
                        });

        mRenderTestRule.render(sheet.bottomSheetViewElement.value(), "primary_labels_only");
    }

    /** Runs {@code trigger} on the UI thread and waits for the bottom sheet to settle open. */
    private BottomSheetFacility<WebPageStation> openSheet(Runnable trigger) {
        return mPage.runOnUiThreadTo(trigger).enterFacility(new BottomSheetFacility<>());
    }

    private SecurePaymentConfirmationController createController(
            boolean showOptOut, boolean primaryLabelsOnly, int numberOfPaymentEntitiesLogos) {
        int[] greenBitmapArray = new int[100];
        Arrays.fill(greenBitmapArray, Color.GREEN);
        int[] blueBitmapArray = new int[100];
        Arrays.fill(blueBitmapArray, Color.BLUE);

        assertThat(numberOfPaymentEntitiesLogos).isAtLeast(0);
        assertThat(numberOfPaymentEntitiesLogos).isLessThan(3);

        List<PaymentEntityLogo> paymentEntityLogos =
                switch (numberOfPaymentEntitiesLogos) {
                    case 1 ->
                            List.of(
                                    new TestPaymentEntityLogo(
                                            Bitmap.createBitmap(
                                                    greenBitmapArray,
                                                    /* width= */ 20,
                                                    /* height= */ 5,
                                                    Config.ARGB_8888),
                                            "logo label"));
                    case 2 ->
                            List.of(
                                    new TestPaymentEntityLogo(
                                            Bitmap.createBitmap(
                                                    greenBitmapArray,
                                                    /* width= */ 20,
                                                    /* height= */ 5,
                                                    Config.ARGB_8888),
                                            "first logo label"),
                                    new TestPaymentEntityLogo(
                                            Bitmap.createBitmap(
                                                    blueBitmapArray,
                                                    /* width= */ 20,
                                                    /* height= */ 5,
                                                    Config.ARGB_8888),
                                            "second logo label"));
                    default -> emptyList();
                };

        return SecurePaymentConfirmationTestUtils.createController(
                Objects.requireNonNull(mActivityTestRule.getActivity().getWindowAndroid()),
                paymentEntityLogos,
                primaryLabelsOnly,
                showOptOut,
                mInformOnly,
                /* responseCallback= */ result -> {});
    }
}
