// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.variations.firstrun;

import android.text.TextUtils;
import android.util.Base64;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JniType;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * VariationsSeedBridge is a class which is used to pass variations first run seed that was fetched
 * before the actual Chrome first run to Chromium core. Class provides methods to store the seed
 * in SharedPreferences and to get the seed from there. To store raw seed data class serializes
 * byte[] to Base64 encoded string and decodes this string before passing to C++ side.
 */
@NullMarked
public class VariationsSeedBridge {
    private static final String TAG = "VariationsSeedBridge";

    protected static final String VARIATIONS_FIRST_RUN_SEED_BASE64 = "variations_seed_base64";
    protected static final String VARIATIONS_FIRST_RUN_SEED_SIGNATURE = "variations_seed_signature";
    protected static final String VARIATIONS_FIRST_RUN_SEED_COUNTRY = "variations_seed_country";
    protected static final String VARIATIONS_FIRST_RUN_SEED_GEO_LEVEL1 =
            "variations_seed_geo_level1";
    protected static final String VARIATIONS_FIRST_RUN_SEED_DATE = "variations_seed_date_ms";
    protected static final String VARIATIONS_FIRST_RUN_SEED_IS_GZIP_COMPRESSED =
            "variations_seed_is_gzip_compressed";

    // This pref is used to store information about successful seed storing on the C++ side, in
    // order to not fetch the seed again.
    protected static final String VARIATIONS_FIRST_RUN_SEED_NATIVE_STORED =
            "variations_seed_native_stored";

    protected static @Nullable String getVariationsFirstRunSeedPref(String prefName) {
        return ContextUtils.getAppSharedPreferences().getString(prefName, "");
    }

    /**
     * Stores variations seed data (raw data, seed signature, country code and geo level 1) in
     * SharedPreferences. CalledByNative attribute is used by unit tests code to set test data.
     */
    @CalledByNative
    public static void setVariationsFirstRunSeed(
            @JniType("std::string") byte @Nullable [] rawSeed,
            @JniType("std::string") @Nullable String signature,
            @JniType("std::string") @Nullable String country,
            @JniType("std::string") @Nullable String geoLevel1,
            long date,
            boolean isGzipCompressed) {
        ContextUtils.getAppSharedPreferences()
                .edit()
                .putString(
                        VARIATIONS_FIRST_RUN_SEED_BASE64,
                        Base64.encodeToString(rawSeed, Base64.NO_WRAP))
                .putString(VARIATIONS_FIRST_RUN_SEED_SIGNATURE, signature)
                .putString(VARIATIONS_FIRST_RUN_SEED_COUNTRY, country)
                .putString(VARIATIONS_FIRST_RUN_SEED_GEO_LEVEL1, geoLevel1)
                .putLong(VARIATIONS_FIRST_RUN_SEED_DATE, date)
                .putBoolean(VARIATIONS_FIRST_RUN_SEED_IS_GZIP_COMPRESSED, isGzipCompressed)
                .apply();
    }

    @CalledByNative
    private static void clearFirstRunPrefs() {
        ContextUtils.getAppSharedPreferences()
                .edit()
                .remove(VARIATIONS_FIRST_RUN_SEED_BASE64)
                .remove(VARIATIONS_FIRST_RUN_SEED_SIGNATURE)
                .remove(VARIATIONS_FIRST_RUN_SEED_COUNTRY)
                .remove(VARIATIONS_FIRST_RUN_SEED_GEO_LEVEL1)
                .remove(VARIATIONS_FIRST_RUN_SEED_DATE)
                .remove(VARIATIONS_FIRST_RUN_SEED_IS_GZIP_COMPRESSED)
                .apply();
    }

    /** Returns the status of the variations first run fetch: was it successful or not. */
    @CalledByNative
    public static boolean hasJavaPref() {
        return !TextUtils.isEmpty(
                ContextUtils.getAppSharedPreferences()
                        .getString(VARIATIONS_FIRST_RUN_SEED_BASE64, null));
    }

    /** Returns the status of the variations seed storing on the C++ side: was it successful or not. */
    @CalledByNative
    public static boolean hasNativePref() {
        return ContextUtils.getAppSharedPreferences()
                .getBoolean(VARIATIONS_FIRST_RUN_SEED_NATIVE_STORED, false);
    }

    @CalledByNative
    private static void markVariationsSeedAsStored() {
        ContextUtils.getAppSharedPreferences()
                .edit()
                .putBoolean(VARIATIONS_FIRST_RUN_SEED_NATIVE_STORED, true)
                .apply();
    }

    @CalledByNative
    @VisibleForTesting
    static @JniType("std::vector<uint8_t>") byte @Nullable [] getVariationsFirstRunSeedData() {
        String base64Seed = getVariationsFirstRunSeedPref(VARIATIONS_FIRST_RUN_SEED_BASE64);
        // Guard against null (Base64.decode() throws NullPointerException)
        // and skip decoding when the preference is empty.
        if (TextUtils.isEmpty(base64Seed)) {
            return null;
        }
        try {
            return Base64.decode(base64Seed, Base64.NO_WRAP);
        } catch (IllegalArgumentException e) {
            Log.w(TAG, "Failed to decode first-run variations seed.", e);
            return null;
        }
    }

    @CalledByNative
    private static @JniType("std::string") @Nullable String getVariationsFirstRunSeedSignature() {
        return getVariationsFirstRunSeedPref(VARIATIONS_FIRST_RUN_SEED_SIGNATURE);
    }

    @CalledByNative
    private static @JniType("std::string") @Nullable String getVariationsFirstRunSeedCountry() {
        return getVariationsFirstRunSeedPref(VARIATIONS_FIRST_RUN_SEED_COUNTRY);
    }

    @CalledByNative
    private static @JniType("std::string") @Nullable String getVariationsFirstRunSeedGeoLevel1() {
        return getVariationsFirstRunSeedPref(VARIATIONS_FIRST_RUN_SEED_GEO_LEVEL1);
    }

    @CalledByNative
    private static long getVariationsFirstRunSeedDate() {
        return ContextUtils.getAppSharedPreferences().getLong(VARIATIONS_FIRST_RUN_SEED_DATE, 0);
    }

    @CalledByNative
    private static boolean getVariationsFirstRunSeedIsGzipCompressed() {
        return ContextUtils.getAppSharedPreferences()
                .getBoolean(VARIATIONS_FIRST_RUN_SEED_IS_GZIP_COMPRESSED, false);
    }
}
