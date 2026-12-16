// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.payments;

import androidx.test.filters.MediumTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.autofill.AutofillTestHelper;
import org.chromium.chrome.browser.payments.PaymentRequestTestRule.AppSpeed;
import org.chromium.chrome.browser.payments.PaymentRequestTestRule.TestPay;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.components.autofill.AutofillProfile;
import org.chromium.components.payments.PaymentAppFactoryDelegate;
import org.chromium.components.payments.PaymentAppFactoryInterface;
import org.chromium.components.payments.PaymentAppService;

import java.util.concurrent.TimeoutException;

/** A payment integration test that sorting payment apps by frecency. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class PaymentRequestPaymentAppsSortingTest {
    public final AutoResetCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    public final PaymentRequestTestRule mPaymentRequestTestRule =
            new PaymentRequestTestRule(
                    mCtaTestRule, "payment_request_alicepay_bobpay_charliepay_test.html");

    @Rule
    public final RuleChain mRuleChain =
            RuleChain.outerRule(mCtaTestRule).around(mPaymentRequestTestRule);

    private Profile mProfile;

    @Before
    public void setUp() throws TimeoutException, InterruptedException {
        mPaymentRequestTestRule.startOnTestPage();
        mProfile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mCtaTestRule.getProfile(/* incognito= */ false));
        AutofillTestHelper helper = new AutofillTestHelper();
        String billingAddressId =
                helper.setProfile(
                        AutofillProfile.builder()
                                .setFullName("Jon Doe")
                                .setCompanyName("Google")
                                .setStreetAddress("340 Main St")
                                .setRegion("CA")
                                .setLocality("Los Angeles")
                                .setPostalCode("90291")
                                .setCountryCode("US")
                                .setPhoneNumber("310-310-6000")
                                .setEmailAddress("jon.doe@gmail.com")
                                .setLanguageCode("en-US")
                                .build());
    }

    // PaymentPreferencesUtil uses the profile's PrefService, which must be used on the UI thread.
    private int getUseCount(String paymentAppId) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> PaymentPreferencesUtil.getPaymentAppUseCount(mProfile, paymentAppId));
    }

    private long getUseDate(String paymentAppId) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> PaymentPreferencesUtil.getPaymentAppLastUseDate(mProfile, paymentAppId));
    }

    private void setUseCount(String paymentAppId, int count) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        PaymentPreferencesUtil.setPaymentAppUseCountForTest(
                                mProfile, paymentAppId, count));
    }

    private void setUseDate(String paymentAppId, long date) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        PaymentPreferencesUtil.setPaymentAppLastUseDate(
                                mProfile, paymentAppId, date));
    }

    @Test
    @MediumTest
    @Feature({"Payments"})
    public void testPaymentAppsSortingByFrecency() throws TimeoutException {
        // Install a payment app with Bob Pay and Alice Pay, and another payment app with Charlie
        // Pay.
        TestPay appA = new TestPay("https://alicepay.test", AppSpeed.FAST_APP);
        TestPay appB = new TestPay("https://bobpay.test", AppSpeed.FAST_APP);
        TestPay appC = new TestPay("https://charliepay.test", AppSpeed.FAST_APP);
        PaymentAppService.getInstance()
                .addUniqueFactory(
                        new PaymentAppFactoryInterface() {
                            @Override
                            public void create(PaymentAppFactoryDelegate delegate) {
                                delegate.onCanMakePaymentCalculated(true);
                                delegate.onPaymentAppCreated(appA);
                                delegate.onPaymentAppCreated(appB);
                                delegate.onPaymentAppCreated(appC);
                                delegate.onDoneCreatingPaymentApps(/* factory= */ this);
                            }
                        },
                        "testFactoryId");
        String alicePayId = appA.getIdentifier();
        String bobPayId = appB.getIdentifier();
        String charliePayId = appC.getIdentifier();

        // The initial records for all payment methods are zeroes.
        Assert.assertEquals(0, getUseCount(alicePayId));
        Assert.assertEquals(0, getUseCount(bobPayId));
        Assert.assertEquals(0, getUseCount(charliePayId));
        Assert.assertEquals(0, getUseDate(alicePayId));
        Assert.assertEquals(0, getUseDate(bobPayId));
        Assert.assertEquals(0, getUseDate(charliePayId));

        // Sets Alice Pay use count and use date to 5. Sets Bob Pay use count and use date to 10.
        // Sets Charlie Pay use count and use date to 15.
        setUseCount(alicePayId, 5);
        setUseDate(alicePayId, 5);
        setUseCount(bobPayId, 10);
        setUseDate(bobPayId, 10);
        setUseCount(charliePayId, 15);
        setUseDate(charliePayId, 15);

        mPaymentRequestTestRule.triggerUiAndWait("buy", mPaymentRequestTestRule.getReadyToPay());
        mPaymentRequestTestRule.clickInPaymentMethodAndWait(
                R.id.payments_section, mPaymentRequestTestRule.getReadyForInput());

        // Checks Charlie Pay is listed at the first position.
        Assert.assertEquals(3, mPaymentRequestTestRule.getNumberOfPaymentApps());
        Assert.assertEquals(
                "https://charliepay.test", mPaymentRequestTestRule.getPaymentAppLabel(0));
        Assert.assertEquals("https://bobpay.test", mPaymentRequestTestRule.getPaymentAppLabel(1));
        Assert.assertEquals("https://alicepay.test", mPaymentRequestTestRule.getPaymentAppLabel(2));

        // Cancel the Payment Request.
        mPaymentRequestTestRule.clickAndWait(
                R.id.button_secondary, mPaymentRequestTestRule.getDismissed());

        // Checks the records for all payment apps haven't been changed.
        Assert.assertEquals(5, getUseCount(alicePayId));
        Assert.assertEquals(10, getUseCount(bobPayId));
        Assert.assertEquals(15, getUseCount(charliePayId));
        Assert.assertEquals(5, getUseDate(alicePayId));
        Assert.assertEquals(10, getUseDate(bobPayId));
        Assert.assertEquals(15, getUseDate(charliePayId));

        // Sets Alice Pay use count and use date to 20.
        setUseCount(alicePayId, 20);
        setUseDate(alicePayId, 20);

        mPaymentRequestTestRule.triggerUiAndWait("buy", mPaymentRequestTestRule.getReadyToPay());
        mPaymentRequestTestRule.clickInPaymentMethodAndWait(
                R.id.payments_section, mPaymentRequestTestRule.getReadyForInput());

        // Checks Alice Pay is listed at the first position. Checks Bob Pay is listed at the second
        // position together with Alice Pay since they come from the same app.
        Assert.assertEquals(3, mPaymentRequestTestRule.getNumberOfPaymentApps());
        Assert.assertEquals("https://alicepay.test", mPaymentRequestTestRule.getPaymentAppLabel(0));
        Assert.assertEquals(
                "https://charliepay.test", mPaymentRequestTestRule.getPaymentAppLabel(1));
        Assert.assertEquals("https://bobpay.test", mPaymentRequestTestRule.getPaymentAppLabel(2));

        mPaymentRequestTestRule.clickAndWait(
                R.id.button_primary, mPaymentRequestTestRule.getDismissed());
        // Checks Alice Pay is selected as the default payment method.
        mPaymentRequestTestRule.expectResultContains(
                new String[] {"https://alicepay.test", "\"transaction\"", "1337"});

        // Checks Alice Pay use count is increased by one after completing a payment request with
        // it.
        Assert.assertEquals(21, getUseCount(alicePayId));
        Assert.assertEquals(10, getUseCount(bobPayId));
        Assert.assertEquals(15, getUseCount(charliePayId));
        Assert.assertTrue(getUseDate(alicePayId) > 20);
        Assert.assertEquals(10, getUseDate(bobPayId));
        Assert.assertEquals(15, getUseDate(charliePayId));
    }
}
