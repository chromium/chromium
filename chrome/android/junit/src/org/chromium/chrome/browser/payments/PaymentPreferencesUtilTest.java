// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.payments;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Unit tests for {@link PaymentPreferencesUtil}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PaymentPreferencesUtilTest {
    @Test
    public void testPaymentCompleteOnce_IncognitoUsesOriginalProfilePrefs() {
        TestProfile profile = TestProfile.createRegular("Default");
        TestProfile incognito = profile.getOrCreatePrimaryOtrProfile();
        // In this test, only the original profile has a PrefService, so reading or writing the
        // incognito profile's prefs would fail.
        PrefService prefService = PrefService.createForTesting();
        UserPrefs.setPrefServiceForTesting(profile, prefService);

        assertFalse(PaymentPreferencesUtil.isPaymentCompleteOnce(incognito));

        PaymentPreferencesUtil.setPaymentCompleteOnce(incognito);

        assertTrue(prefService.getBoolean(Pref.PAYMENTS_FIRST_TRANSACTION_COMPLETED));
        assertTrue(PaymentPreferencesUtil.isPaymentCompleteOnce(profile));
        assertTrue(PaymentPreferencesUtil.isPaymentCompleteOnce(incognito));
    }

    @Test
    public void testPaymentCompleteOnce_PerProfile() {
        TestProfile profile = TestProfile.createRegular("Default");
        TestProfile secondProfile = TestProfile.createRegular("Profile 1");
        UserPrefs.setPrefServiceForTesting(profile, PrefService.createForTesting());
        UserPrefs.setPrefServiceForTesting(secondProfile, PrefService.createForTesting());

        PaymentPreferencesUtil.setPaymentCompleteOnce(profile);

        assertTrue(PaymentPreferencesUtil.isPaymentCompleteOnce(profile));
        assertFalse(PaymentPreferencesUtil.isPaymentCompleteOnce(secondProfile));
    }
}
