// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.test.services;

import static org.chromium.android_webview.test.OnlyRunIn.ProcessMode.EITHER_PROCESS;

import android.content.Context;
import android.content.SharedPreferences;

import androidx.test.filters.SmallTest;

import org.junit.Assert;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.android_webview.services.AwEntropyState;
import org.chromium.android_webview.test.AwJUnit4ClassRunner;
import org.chromium.android_webview.test.OnlyRunIn;
import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;

/** Test webview entropy state is correctly preserved */
@RunWith(AwJUnit4ClassRunner.class)
@OnlyRunIn(EITHER_PROCESS)
@Batch(Batch.UNIT_TESTS)
public class AwEntropyStateTest {

    @Test
    @SmallTest
    public void testGenerateAndPersistLowEntropy() {
        // Should be -1 initially
        AwEntropyState.clearPreferencesForTesting();
        Assert.assertEquals(-1, AwEntropyState.getLowEntropySource());

        // Generate
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AwEntropyState.ensureLowEntropySourceInitialized();
                });

        // Should be generated now (not -1)
        int generated = AwEntropyState.getLowEntropySource();
        Assert.assertNotEquals(-1, generated);
    }

    @Test
    @SmallTest
    public void testGenerateAndPersistLimitedEntropy() {
        AwEntropyState.clearPreferencesForTesting();
        Assert.assertNull(AwEntropyState.getLimitedEntropyRandomizationSource());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AwEntropyState.ensureLimitedEntropyRandomizationSourceInitialized();
                });

        String generated = AwEntropyState.getLimitedEntropyRandomizationSource();
        Assert.assertNotNull(generated);
    }

    // Test that a legacy limited entropy randomization source is deleted and replaced by a new
    // value.
    @Test
    @SmallTest
    public void testLegacyLimitedEntropyIsReplaced() {
        AwEntropyState.clearPreferencesForTesting();
        String legacyValue = "0123456789ABCDEF0123456789ABCDEF";
        SharedPreferences prefs =
                ContextUtils.getApplicationContext()
                        .getSharedPreferences(AwEntropyState.PREFS_FILE_NAME, Context.MODE_PRIVATE);
        prefs.edit()
                .putString(
                        AwEntropyState.LEGACY_WEBVIEW_LIMITED_ENTROPY_RANDOMIZATION_SOURCE,
                        legacyValue)
                .commit();
        Assert.assertNull(AwEntropyState.getLimitedEntropyRandomizationSource());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AwEntropyState.ensureLimitedEntropyRandomizationSourceInitialized();
                });

        Assert.assertFalse(
                "Legacy value should be deleted",
                prefs.contains(AwEntropyState.LEGACY_WEBVIEW_LIMITED_ENTROPY_RANDOMIZATION_SOURCE));
        String generated = AwEntropyState.getLimitedEntropyRandomizationSource();
        Assert.assertNotNull(generated);
        Assert.assertNotEquals("Legacy value should not be reused", legacyValue, generated);
    }
}
