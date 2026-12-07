// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.reader_mode;

import androidx.test.filters.MediumTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.reader_mode.TabDistillabilityProvider.DistillabilityObserver;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.net.test.EmbeddedTestServer;

import java.util.concurrent.TimeoutException;

/**
 * Tests that Readability eligibility checks report distillability through {@link
 * TabDistillabilityProvider} when it replaces the renderer distillability service.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@EnableFeatures("ReaderModeEligibilityDecider:use_optimization_guide/false")
public class ReaderModeEligibilityTest {
    private static final String ARTICLE_PAGE = "/chrome/test/data/reader_mode/simple_article.html";
    private static final String NON_ARTICLE_PAGE =
            "/chrome/test/data/reader_mode/undistillable_page.html";
    private static final String RESULT_HISTOGRAM = "DomDistiller.Android.Eligibility.Result";
    private static final String LATENCY_HISTOGRAM = "DomDistiller.Android.Eligibility.Latency";

    // Values of web_distiller::ReaderModeEligibility.
    private static final int RESULT_ELIGIBLE = 1;
    private static final int RESULT_NOT_ELIGIBLE_CONTENT_AND_LENGTH = 4;

    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Before
    public void setUp() {
        mActivityTestRule.startOnBlankPage();
    }

    @Test
    @Feature({"ReaderMode"})
    @MediumTest
    public void testArticleIsDistillable() throws TimeoutException {
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(RESULT_HISTOGRAM, RESULT_ELIGIBLE)
                        .expectAnyRecord(LATENCY_HISTOGRAM)
                        .build();

        Assert.assertTrue(loadAndWaitForLastResult(ARTICLE_PAGE));
        histograms.pollInstrumentationThreadUntilSatisfied();
    }

    @Test
    @Feature({"ReaderMode"})
    @MediumTest
    public void testNonArticleIsNotDistillable() throws TimeoutException {
        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(RESULT_HISTOGRAM, RESULT_NOT_ELIGIBLE_CONTENT_AND_LENGTH)
                        .expectAnyRecord(LATENCY_HISTOGRAM)
                        .build();

        Assert.assertFalse(loadAndWaitForLastResult(NON_ARTICLE_PAGE));
        histograms.pollInstrumentationThreadUntilSatisfied();
    }

    /**
     * Loads `path` and returns whether the last distillability result was distillable. Also checks
     * that the page got exactly one result, so the renderer distillability service is off.
     */
    private boolean loadAndWaitForLastResult(String path) throws TimeoutException {
        EmbeddedTestServer testServer = mActivityTestRule.getTestServer();
        String url = testServer.getURL(path);
        CallbackHelper lastResultHelper = new CallbackHelper();
        CallbackHelper anyResultHelper = new CallbackHelper();
        boolean[] isDistillableResult = new boolean[1];
        TabDistillabilityProvider distillabilityProvider =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> TabDistillabilityProvider.get(mActivityTestRule.getActivityTab()));
        Assert.assertNotNull(distillabilityProvider);
        DistillabilityObserver distillabilityObserver =
                (Tab tab, boolean isDistillable, boolean isLast, boolean isMobileOptimized) -> {
                    if (!url.equals(tab.getUrl().getSpec())) return;
                    anyResultHelper.notifyCalled();
                    if (isLast) {
                        isDistillableResult[0] = isDistillable;
                        lastResultHelper.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> distillabilityProvider.addObserver(distillabilityObserver));

        try {
            int callCount = lastResultHelper.getCallCount();
            mActivityTestRule.loadUrl(url);
            lastResultHelper.waitForCallback(callCount, /* numberOfCallsToWaitFor= */ 1);
            // The renderer service would also report at DOMContentLoaded and load, which have
            // both happened by the time loadUrl() returns.
            ThreadUtils.runOnUiThreadBlocking(() -> {});
            Assert.assertEquals(1, anyResultHelper.getCallCount());
            return isDistillableResult[0];
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> distillabilityProvider.removeObserver(distillabilityObserver));
        }
    }
}
