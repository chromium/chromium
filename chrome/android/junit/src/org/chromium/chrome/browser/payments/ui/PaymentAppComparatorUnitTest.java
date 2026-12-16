// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.payments.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.payments.PaymentPreferencesUtil;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.components.payments.PaymentApp;
import org.chromium.components.payments.PaymentRequestParams;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.Collections;
import java.util.Set;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link PaymentAppComparator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PaymentAppComparatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    // Unstubbed, so getPaymentOptions() returns null and PaymentAppComparator skips the shipping
    // and contact rules.
    @Mock private PaymentRequestParams mParams;

    private TestProfile mProfile;

    @Before
    public void setUp() {
        mProfile = TestProfile.createRegular("Default");
        UserPrefs.setPrefServiceForTesting(mProfile, PrefService.createForTesting());
    }

    private static PaymentApp createPaymentApp(String id) {
        return new PaymentApp(id, /* label= */ id, /* sublabel= */ null, /* icon= */ null) {
            @Override
            public Set<String> getInstrumentMethodNames() {
                return Collections.emptySet();
            }

            @Override
            public void dismissInstrument() {}
        };
    }

    // Ranking score is -ln(whole_days_since_last_use + 2) / ln(use_count + 2); higher (closer to 0)
    // ranks first.
    @Test
    public void testCompare_SameUseCountDifferentLastUseDate() {
        long now = System.currentTimeMillis();
        PaymentApp recentApp = createPaymentApp("recent_app");
        PaymentApp olderApp = createPaymentApp("older_app");

        // Score: -ln(1 + 2) / ln(5 + 2) = -ln(3) / ln(7) ≈ -0.56
        PaymentPreferencesUtil.setPaymentAppUseCountForTest(mProfile, "recent_app", 5);
        PaymentPreferencesUtil.setPaymentAppLastUseDate(
                mProfile, "recent_app", now - TimeUnit.DAYS.toMillis(1));

        // Score: -ln(10 + 2) / ln(5 + 2) = -ln(12) / ln(7) ≈ -1.28
        PaymentPreferencesUtil.setPaymentAppUseCountForTest(mProfile, "older_app", 5);
        PaymentPreferencesUtil.setPaymentAppLastUseDate(
                mProfile, "older_app", now - TimeUnit.DAYS.toMillis(10));

        PaymentAppComparator comparator = new PaymentAppComparator(mProfile, mParams);

        assertTrue(comparator.compare(recentApp, olderApp) < 0);
        assertTrue(comparator.compare(olderApp, recentApp) > 0);
    }

    @Test
    public void testCompare_MuchMoreRecentOutweighsSlightlyHigherUseCount() {
        long now = System.currentTimeMillis();
        PaymentApp appA = createPaymentApp("app_a");
        PaymentApp appB = createPaymentApp("app_b");

        // Score: -ln(1 + 2) / ln(2 + 2) = -ln(3) / ln(4) ≈ -0.79
        PaymentPreferencesUtil.setPaymentAppUseCountForTest(mProfile, "app_a", 2);
        PaymentPreferencesUtil.setPaymentAppLastUseDate(
                mProfile, "app_a", now - TimeUnit.DAYS.toMillis(1));

        // Score: -ln(30 + 2) / ln(3 + 2) = -ln(32) / ln(5) ≈ -2.15
        PaymentPreferencesUtil.setPaymentAppUseCountForTest(mProfile, "app_b", 3);
        PaymentPreferencesUtil.setPaymentAppLastUseDate(
                mProfile, "app_b", now - TimeUnit.DAYS.toMillis(30));

        PaymentAppComparator comparator = new PaymentAppComparator(mProfile, mParams);

        assertTrue(comparator.compare(appA, appB) < 0);
        assertTrue(comparator.compare(appB, appA) > 0);
    }

    @Test
    public void testCompare_MuchHigherUseCountOutweighsSlightlyMoreRecent() {
        long now = System.currentTimeMillis();
        PaymentApp appA = createPaymentApp("app_a");
        PaymentApp appB = createPaymentApp("app_b");

        // Score: -ln(2 + 2) / ln(10 + 2) = -ln(4) / ln(12) ≈ -0.56
        PaymentPreferencesUtil.setPaymentAppUseCountForTest(mProfile, "app_a", 10);
        PaymentPreferencesUtil.setPaymentAppLastUseDate(
                mProfile, "app_a", now - TimeUnit.DAYS.toMillis(2));

        // Score: -ln(1 + 2) / ln(1 + 2) = -ln(3) / ln(3) = -1.00
        PaymentPreferencesUtil.setPaymentAppUseCountForTest(mProfile, "app_b", 1);
        PaymentPreferencesUtil.setPaymentAppLastUseDate(
                mProfile, "app_b", now - TimeUnit.DAYS.toMillis(1));

        PaymentAppComparator comparator = new PaymentAppComparator(mProfile, mParams);

        assertTrue(comparator.compare(appA, appB) < 0);
        assertTrue(comparator.compare(appB, appA) > 0);
    }

    @Test
    public void testUsageHistoryIsPerProfile() {
        long now = System.currentTimeMillis();
        TestProfile secondProfile = TestProfile.createRegular("Profile 1");
        UserPrefs.setPrefServiceForTesting(secondProfile, PrefService.createForTesting());
        PaymentApp appA = createPaymentApp("app_a");
        PaymentApp appB = createPaymentApp("app_b");

        // app_a is the most used app in the Default profile and app_b in the second profile.
        PaymentPreferencesUtil.setPaymentAppUseCountForTest(mProfile, "app_a", 10);
        PaymentPreferencesUtil.setPaymentAppLastUseDate(mProfile, "app_a", now);
        PaymentPreferencesUtil.setPaymentAppUseCountForTest(secondProfile, "app_b", 10);
        PaymentPreferencesUtil.setPaymentAppLastUseDate(secondProfile, "app_b", now);

        assertEquals(0, PaymentPreferencesUtil.getPaymentAppUseCount(secondProfile, "app_a"));
        assertEquals(0, PaymentPreferencesUtil.getPaymentAppUseCount(mProfile, "app_b"));
        assertTrue(new PaymentAppComparator(mProfile, mParams).compare(appA, appB) < 0);
        assertTrue(new PaymentAppComparator(secondProfile, mParams).compare(appA, appB) > 0);
    }

    @Test
    public void testIncognitoSharesUsageHistoryWithOriginalProfile() {
        TestProfile incognito = mProfile.getOrCreatePrimaryOtrProfile();
        PaymentApp appA = createPaymentApp("app_a");
        PaymentApp appB = createPaymentApp("app_b");

        // Usage recorded in incognito ranks app_b first in the original profile too.
        PaymentPreferencesUtil.setPaymentAppUseCountForTest(incognito, "app_b", 10);
        PaymentPreferencesUtil.setPaymentAppLastUseDate(
                incognito, "app_b", System.currentTimeMillis());

        assertTrue(new PaymentAppComparator(mProfile, mParams).compare(appA, appB) > 0);
        assertTrue(new PaymentAppComparator(incognito, mParams).compare(appA, appB) > 0);
    }
}
