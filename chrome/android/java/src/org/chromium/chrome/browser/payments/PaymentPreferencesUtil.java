// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.payments;

import androidx.annotation.MainThread;

import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Place to define and control payment preferences. */
@NullMarked
public class PaymentPreferencesUtil {
    // Avoid instantiation by accident.
    private PaymentPreferencesUtil() {}

    /**
     * Checks whehter the payment request has been successfully completed once.
     *
     * @param profile The profile whose preferences are used. Off-the-record profiles use the
     *     preferences of their original profile.
     * @return True If payment request has been successfully completed once.
     */
    @MainThread
    public static boolean isPaymentCompleteOnce(Profile profile) {
        ThreadUtils.assertOnUiThread();
        return getPrefs(profile).getBoolean(Pref.PAYMENTS_FIRST_TRANSACTION_COMPLETED);
    }

    /**
     * Sets the payment request has been successfully completed once.
     *
     * @param profile The profile whose preferences are used. Off-the-record profiles use the
     *     preferences of their original profile.
     */
    @MainThread
    public static void setPaymentCompleteOnce(Profile profile) {
        ThreadUtils.assertOnUiThread();
        getPrefs(profile).setBoolean(Pref.PAYMENTS_FIRST_TRANSACTION_COMPLETED, true);
    }

    /**
     * Gets use count of the payment app.
     *
     * @param profile The profile whose preferences are used.
     * @param id The app identifier.
     * @return The use count.
     */
    @MainThread
    public static int getPaymentAppUseCount(Profile profile, String id) {
        ThreadUtils.assertOnUiThread();
        return getPrefs(profile).getDictionaryInteger(Pref.PAYMENTS_APP_USE_COUNTS, id);
    }

    /**
     * Increase use count of the payment app by one.
     *
     * @param profile The profile whose preferences are used.
     * @param id The app identifier.
     */
    @MainThread
    public static void increasePaymentAppUseCount(Profile profile, String id) {
        ThreadUtils.assertOnUiThread();
        PrefService prefs = getPrefs(profile);
        prefs.setDictionaryInteger(
                Pref.PAYMENTS_APP_USE_COUNTS,
                id,
                prefs.getDictionaryInteger(Pref.PAYMENTS_APP_USE_COUNTS, id) + 1);
    }

    /**
     * A convenient method to set use count of the payment app to a specific value for test.
     *
     * @param profile The profile whose preferences are used.
     * @param id The app identifier.
     * @param count The count value.
     */
    @MainThread
    public static void setPaymentAppUseCountForTest(Profile profile, String id, int count) {
        ThreadUtils.assertOnUiThread();
        getPrefs(profile).setDictionaryInteger(Pref.PAYMENTS_APP_USE_COUNTS, id, count);
    }

    /**
     * Gets last use date of the payment app.
     *
     * @param profile The profile whose preferences are used.
     * @param id The app identifier.
     * @return The time difference between the last use date and 'midnight, January 1, 1970 UTC' in
     *     milliseconds.
     */
    @MainThread
    public static long getPaymentAppLastUseDate(Profile profile, String id) {
        ThreadUtils.assertOnUiThread();
        return getPrefs(profile).getDictionaryLong(Pref.PAYMENTS_APP_USE_DATES, id);
    }

    /**
     * Sets last use date of the payment app.
     *
     * @param profile The profile whose preferences are used.
     * @param id The app identifier.
     * @param date The time difference between the last use date and 'midnight, January 1, 1970 UTC'
     *     in milliseconds.
     */
    @MainThread
    public static void setPaymentAppLastUseDate(Profile profile, String id, long date) {
        ThreadUtils.assertOnUiThread();
        getPrefs(profile).setDictionaryLong(Pref.PAYMENTS_APP_USE_DATES, id, date);
    }

    /** Off-the-record profiles use the prefs of their original profile. */
    private static PrefService getPrefs(Profile profile) {
        return UserPrefs.get(profile.getOriginalProfile());
    }
}
