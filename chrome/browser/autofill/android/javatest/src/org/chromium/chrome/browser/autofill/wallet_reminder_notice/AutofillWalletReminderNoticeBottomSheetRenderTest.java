// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.wallet_reminder_notice;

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

import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.night_mode.ChromeNightModeTestUtils;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.BottomSheetFacility;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.autofill.payments.LegalMessageLine;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.ui.test.util.RenderTestRule.Component;

import java.io.IOException;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/**
 * Render tests for {@link AutofillWalletReminderNoticeBottomSheetView}, checking the Wallet
 * Reminder Notice bottom sheet against gold standards.
 */
@DoNotBatch(reason = "The tests can't be batched because they run for different set-ups.")
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
public class AutofillWalletReminderNoticeBottomSheetRenderTest {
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
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(3)
                    .setBugComponent(Component.UI_BROWSER_AUTOFILL)
                    .build();

    private final boolean mUseRtlLayout;

    private BottomSheetController mBottomSheetController;
    private AutofillWalletReminderNoticeBottomSheetCoordinator mCoordinator;
    private WebPageStation mPage;

    public AutofillWalletReminderNoticeBottomSheetRenderTest(
            boolean nightModeEnabled, boolean useRtlLayout) {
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
                            new AutofillWalletReminderNoticeBottomSheetCoordinator(
                                    mActivityTestRule.getActivity(),
                                    mBottomSheetController,
                                    createTestLegalMessageLines());
                });
    }

    @After
    public void tearDown() {
        setRtlForTesting(false);
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testShowsWalletReminderNotice() throws IOException {
        BottomSheetFacility<WebPageStation> bottomSheet =
                mPage.runOnUiThreadTo(() -> mCoordinator.requestShowContent())
                        .enterFacility(new BottomSheetFacility<>());

        View bottomSheetView = bottomSheet.bottomSheetViewElement.value();
        mRenderTestRule.render(
                bottomSheetView, "autofill_wallet_reminder_notice_bottom_sheet_content");
    }

    private static List<LegalMessageLine> createTestLegalMessageLines() {
        LegalMessageLine line1 =
                new LegalMessageLine(
                        "Payment methods, loyalty cards, and other passes that you add in Chrome"
                                + " are saved in Google Wallet.");
        String line2Text =
                "Depending on your Wallet settings, some of this info can be used to"
                        + " personalize experiences, as well as improve services through"
                        + " analytics and measurement. Learn more about how your saved info is"
                        + " used";
        LegalMessageLine line2 =
                new LegalMessageLine(
                        line2Text,
                        List.of(
                                createLink(
                                        line2Text,
                                        "Wallet settings",
                                        "https://wallet.google.com/settings"),
                                createLink(
                                        line2Text,
                                        "Learn more about how your saved info is used",
                                        "https://support.google.com/wallet")));
        return List.of(line1, line2);
    }

    private static LegalMessageLine.Link createLink(String fullText, String linkText, String url) {
        int start = fullText.indexOf(linkText);
        assert start != -1 : "Link text not found in full text";
        return new LegalMessageLine.Link(start, start + linkText.length(), url);
    }
}
