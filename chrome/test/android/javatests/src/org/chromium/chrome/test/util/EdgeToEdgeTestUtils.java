// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.util;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;

import android.os.Build;

import androidx.annotation.ColorInt;

import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ChromeBaseAppCompatActivity;
import org.chromium.ui.edge_to_edge.EdgeToEdgeManager;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSystemBarColorHelper;

/** Utility methods for edge-to-edge system bar assertions in instrumentation tests. */
public class EdgeToEdgeTestUtils {
    /**
     * Returns the current status bar color for the given activity, or {@code null} if unavailable
     * (e.g. on Android B+ without an {@link EdgeToEdgeSystemBarColorHelper}).
     */
    public static @ColorInt @Nullable Integer getStatusBarColor(
            ChromeBaseAppCompatActivity activity) {
        Integer edgeToEdgeColor = getEdgeToEdgeStatusBarColor(activity);
        if (edgeToEdgeColor != null) {
            return edgeToEdgeColor;
        }
        if (Build.VERSION.SDK_INT <= Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            return activity.getWindow().getStatusBarColor();
        }
        return null;
    }

    /** Asserts that the status bar color equals the expected color. */
    public static void assertStatusBarColor(
            ChromeBaseAppCompatActivity activity, @ColorInt int expectedColor) {
        Integer actualColor = getStatusBarColor(activity);
        assertNotNull("Unable to retrieve a status bar color.", actualColor);
        assertEquals(expectedColor, (int) actualColor);
    }

    private static @ColorInt @Nullable Integer getEdgeToEdgeStatusBarColor(
            ChromeBaseAppCompatActivity activity) {
        EdgeToEdgeManager edgeToEdgeManager = activity.getEdgeToEdgeManager();
        if (edgeToEdgeManager == null) return null;

        var colorHelper = edgeToEdgeManager.getEdgeToEdgeSystemBarColorHelper();
        if (colorHelper.canSetStatusBarColor()) {
            return colorHelper.getStatusBarColor();
        }
        return null;
    }
}
