// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.resources;

import static org.junit.Assert.assertArrayEquals;

import android.os.Build;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.ui.resources.SystemUIResourceType;

/** Unit tests for {@link SystemResourcePreloads}. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class SystemResourcePreloadsUnitTest {
    private static final int[] EXPECTED_GLOW = new int[] {SystemUIResourceType.OVERSCROLL_GLOW};
    private static final int[] EXPECTED_EMPTY = new int[] {};

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.ELASTIC_OVERSCROLL)
    @DisableFeatures({
        ChromeFeatureList.SKIP_OVERSCROLL_GLOW_PRELOAD,
        ChromeFeatureList.SUPPRESS_OVERSCROLL_GLOW
    })
    public void testFlagDisabled_preloadsOnAndroid12Plus() {
        assertArrayEquals(EXPECTED_GLOW, SystemResourcePreloads.getAsynchronousResources());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures({
        ChromeFeatureList.SKIP_OVERSCROLL_GLOW_PRELOAD,
        ChromeFeatureList.ELASTIC_OVERSCROLL
    })
    @DisableFeatures(ChromeFeatureList.SUPPRESS_OVERSCROLL_GLOW)
    public void testAndroid12Plus_skipsWhenElasticOverscrollEnabled() {
        assertArrayEquals(EXPECTED_EMPTY, SystemResourcePreloads.getAsynchronousResources());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures(ChromeFeatureList.SKIP_OVERSCROLL_GLOW_PRELOAD)
    @DisableFeatures({
        ChromeFeatureList.ELASTIC_OVERSCROLL,
        ChromeFeatureList.SUPPRESS_OVERSCROLL_GLOW
    })
    public void testAndroid12Plus_preloadsWhenElasticDisabledAndNotSuppressed() {
        assertArrayEquals(EXPECTED_GLOW, SystemResourcePreloads.getAsynchronousResources());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    @EnableFeatures({
        ChromeFeatureList.SKIP_OVERSCROLL_GLOW_PRELOAD,
        ChromeFeatureList.SUPPRESS_OVERSCROLL_GLOW
    })
    @DisableFeatures(ChromeFeatureList.ELASTIC_OVERSCROLL)
    public void testAndroid12Plus_skipsWhenGlowSuppressed() {
        assertArrayEquals(EXPECTED_EMPTY, SystemResourcePreloads.getAsynchronousResources());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures({
        ChromeFeatureList.SKIP_OVERSCROLL_GLOW_PRELOAD,
        ChromeFeatureList.SUPPRESS_OVERSCROLL_GLOW
    })
    public void testPreAndroid12_skipsWhenGlowSuppressed() {
        assertArrayEquals(EXPECTED_EMPTY, SystemResourcePreloads.getAsynchronousResources());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures({
        ChromeFeatureList.SKIP_OVERSCROLL_GLOW_PRELOAD,
        ChromeFeatureList.ELASTIC_OVERSCROLL
    })
    @DisableFeatures(ChromeFeatureList.SUPPRESS_OVERSCROLL_GLOW)
    public void testPreAndroid12_preloadsEvenWhenFeatureEnabled() {
        assertArrayEquals(EXPECTED_GLOW, SystemResourcePreloads.getAsynchronousResources());
    }
}
