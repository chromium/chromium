// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.price_tracking;

import android.util.Base64;

import androidx.test.filters.MediumTest;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.CommandLine;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.commerce.ShoppingServiceFactory;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.commerce.PriceTracking.BuyableProduct;
import org.chromium.components.commerce.PriceTracking.PriceTrackingData;
import org.chromium.components.commerce.core.ShoppingService;
import org.chromium.components.optimization_guide.proto.CommonTypesProto.Any;
import org.chromium.components.optimization_guide.proto.HintsProto.Configuration;
import org.chromium.components.optimization_guide.proto.HintsProto.Hint;
import org.chromium.components.optimization_guide.proto.HintsProto.KeyRepresentation;
import org.chromium.components.optimization_guide.proto.HintsProto.Optimization;
import org.chromium.components.optimization_guide.proto.HintsProto.OptimizationType;
import org.chromium.components.optimization_guide.proto.HintsProto.PageHint;
import org.chromium.url.GURL;

/**
 * Instrumentation tests for {@link CurrentTabPriceTrackingStateSupplier}.
 *
 * <p>Verifies that destroying {@link ChromeTabbedActivity} while an in-flight {@link
 * ShoppingService} callback from {@link CurrentTabPriceTrackingStateSupplier} is still pending in
 * native does not retain the activity.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@DoNotBatch(reason = "Sets optimization guide hints override before native startup.")
public class CurrentTabPriceTrackingStateSupplierTest {
    private static final String TEST_PAGE_PATH = "/chrome/test/data/android/test.html";
    private static final String HINTS_PROTO_OVERRIDE_SWITCH = "optimization_guide_hints_override";
    private static final String PRICE_TRACKING_TYPE_URL =
            "type.googleapis.com/commerce.PriceTrackingData";

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private static String buildPriceTrackingHintsOverride(String host, String pagePattern) {
        BuyableProduct product =
                BuyableProduct.newBuilder()
                        .setTitle("Test Product")
                        .setProductClusterId(12345L)
                        .setCountryCode("US")
                        .build();
        PriceTrackingData priceTrackingData =
                PriceTrackingData.newBuilder().setBuyableProduct(product).build();
        Any metadata =
                Any.newBuilder()
                        .setTypeUrl(PRICE_TRACKING_TYPE_URL)
                        .setValue(priceTrackingData.toByteString())
                        .build();
        Optimization optimization =
                Optimization.newBuilder()
                        .setOptimizationType(OptimizationType.PRICE_TRACKING)
                        .setAnyMetadata(metadata)
                        .build();
        PageHint pageHint =
                PageHint.newBuilder()
                        .setPagePattern(pagePattern)
                        .addAllowlistedOptimizations(optimization)
                        .build();
        Hint hint =
                Hint.newBuilder()
                        .setKey(host)
                        .setKeyRepresentation(KeyRepresentation.HOST)
                        .addPageHints(pageHint)
                        .build();
        Configuration config = Configuration.newBuilder().addHints(hint).build();
        return Base64.encodeToString(config.toByteArray(), Base64.NO_WRAP);
    }

    @Test
    @MediumTest
    @EnableFeatures({"SubscriptionsApi"})
    public void testActivityDestroyedWithPendingIsSubscribedIsNotLeaked() {
        // In the default signed-out profile with SubscriptionsApi enabled,
        // SubscriptionsManager::HandleSync() returns without calling OnRequestCompletion()
        // (leaving has_request_running_ true), which keeps the subsequent isSubscribed()
        // callback queued in native across activity teardown.
        String productUrl = mActivityTestRule.getTestServer().getURL(TEST_PAGE_PATH);
        CommandLine.getInstance()
                .appendSwitchWithValue(
                        HINTS_PROTO_OVERRIDE_SWITCH,
                        buildPriceTrackingHintsOverride("127.0.0.1", TEST_PAGE_PATH.substring(1)));

        WebPageStation initialPage = mActivityTestRule.startOnBlankPage();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Profile profile =
                            initialPage
                                    .getActivity()
                                    .getProfileProviderSupplier()
                                    .get()
                                    .getOriginalProfile();
                    ShoppingServiceFactory.getForProfile(profile);
                });
        // HintsManager::OnHintCacheInitialized() emits this test-only local histogram once
        // command-line hint overrides are loaded into the cache.
        CriteriaHelper.pollUiThread(
                () ->
                        RecordHistogram.getHistogramTotalCountForTesting(
                                        "OptimizationGuide.HintsManager.HintCacheInitialized")
                                >= 1,
                "Expected OptimizationGuide HintCache to initialize with command-line overrides");

        WebPageStation page = initialPage.loadWebPageProgrammatically(productUrl);

        GURL productGurl = new GURL(productUrl);
        CriteriaHelper.pollUiThread(
                () -> {
                    Profile profile =
                            page.getActivity()
                                    .getProfileProviderSupplier()
                                    .get()
                                    .getOriginalProfile();
                    ShoppingService shoppingService = ShoppingServiceFactory.getForProfile(profile);
                    return shoppingService.getAvailableProductInfoForUrl(productGurl) != null;
                },
                "Expected ShoppingService to cache ProductInfo for the test page");
        // Flush UI thread tasks so CurrentTabPriceTrackingStateSupplier#onProductInfoRetrieved
        // invokes ShoppingService#isSubscribed before the activity is destroyed.
        // Activity leak detection is performed by the test runner's LeakCanary check when run with
        // --enable-leak-checks (enabled on CQ) during activity teardown.
        ThreadUtils.runOnUiThreadBlocking(() -> {});
    }
}
