// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs;

import android.os.Bundle;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;

/**
 * Handles {@link androidx.browser.customtabs.CustomTabsService#extraCommand} requests for Tabbed
 * Custom Tabs.
 */
@NullMarked
public final class TabbedCctServiceApi {
    public static final String EXTRA_COMMAND_IS_TABBED_CCT_AVAILABLE = "isTabbedCctAvailable";
    public static final String KEY_IS_AVAILABLE = "isAvailable";

    private TabbedCctServiceApi() {}

    /**
     * Handles a Tabbed Custom Tabs {@code extraCommand}, or returns {@code null} if {@code
     * commandName} is not recognized.
     */
    public static @Nullable Bundle handleExtraCommand(
            @Nullable String commandName, @Nullable Bundle args) {
        if (EXTRA_COMMAND_IS_TABBED_CCT_AVAILABLE.equals(commandName)) {
            Bundle result = new Bundle();
            result.putBoolean(
                    KEY_IS_AVAILABLE, ChromeFeatureList.sTabbedCctIfEnabledByEmbedder.isEnabled());
            return result;
        }
        return null;
    }
}
