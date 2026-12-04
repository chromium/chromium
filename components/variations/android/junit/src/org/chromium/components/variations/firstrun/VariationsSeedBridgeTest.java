// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.variations.firstrun;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertNull;

import android.content.SharedPreferences;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;

import java.nio.charset.StandardCharsets;

/** Unit tests for {@link VariationsSeedBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class VariationsSeedBridgeTest {
    private SharedPreferences mPrefs;

    @Before
    public void setUp() {
        mPrefs = ContextUtils.getAppSharedPreferences();
    }

    @Test
    public void testGetVariationsFirstRunSeedData_validSeed() {
        byte[] rawSeed = "test_seed_bytes".getBytes(StandardCharsets.UTF_8);
        VariationsSeedBridge.setVariationsFirstRunSeed(
                rawSeed, "signature", "US", "us-ca", 12345L, /* isGzipCompressed= */ true);

        assertArrayEquals(rawSeed, VariationsSeedBridge.getVariationsFirstRunSeedData());
    }

    @Test
    public void testGetVariationsFirstRunSeedData_missingOrEmptyPref() {
        assertNull(VariationsSeedBridge.getVariationsFirstRunSeedData());

        mPrefs.edit().putString(VariationsSeedBridge.VARIATIONS_FIRST_RUN_SEED_BASE64, "").apply();
        assertNull(VariationsSeedBridge.getVariationsFirstRunSeedData());
    }

    @Test
    public void testGetVariationsFirstRunSeedData_malformedBase64() {
        // Android's Base64 decoder skips non-alphabet characters, so test invalid padding and
        // truncated lengths that reliably trigger IllegalArgumentException.
        for (String malformed : new String[] {"===invalid===", "ab=c", "a"}) {
            mPrefs.edit()
                    .putString(VariationsSeedBridge.VARIATIONS_FIRST_RUN_SEED_BASE64, malformed)
                    .apply();
            assertNull(VariationsSeedBridge.getVariationsFirstRunSeedData());
        }
    }
}
