// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.resources;

import android.os.Build;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.ui.resources.SystemUIResourceType;

/**
 * List of high priority system resources that should be loaded at startup to be used by CC layers.
 */
@NullMarked
public class SystemResourcePreloads {
    private static final int[] sEmptyList = new int[] {};

    private static final int[] sAsynchronousResources =
            new int[] {SystemUIResourceType.OVERSCROLL_GLOW};

    public static int[] getSynchronousResources() {
        return sEmptyList;
    }

    public static int[] getAsynchronousResources() {
        return shouldPreloadOverscrollGlow() ? sAsynchronousResources : sEmptyList;
    }

    private static boolean shouldPreloadOverscrollGlow() {
        // Check glow eligibility before querying SKIP_OVERSCROLL_GLOW_PRELOAD so ineligible
        // clients (Android < 12 or elastic overscroll disabled) are not enrolled, and both
        // experiment arms evaluate the upstream flags identically. Matches
        // OverscrollControllerAndroid::CreateGlowEffect().
        boolean glowUnused =
                ChromeFeatureList.isEnabled(ChromeFeatureList.SUPPRESS_OVERSCROLL_GLOW)
                        || (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S
                                && ChromeFeatureList.isEnabled(
                                        ChromeFeatureList.ELASTIC_OVERSCROLL));
        if (!glowUnused) {
            return true;
        }
        return !ChromeFeatureList.isEnabled(ChromeFeatureList.SKIP_OVERSCROLL_GLOW_PRELOAD);
    }
}
