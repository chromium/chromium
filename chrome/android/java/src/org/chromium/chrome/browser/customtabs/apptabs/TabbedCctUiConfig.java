// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.flags.ChromeFeatureList;

/** Feature parameter configuration for the Tabbed Custom Tabs tab picker UI. */
@NullMarked
public final class TabbedCctUiConfig {
    private TabbedCctUiConfig() {}

    /** Returns whether the in-picker search bar filtering open app tabs is enabled. */
    public static boolean isSearchBarEnabled() {
        return ChromeFeatureList.sTabbedCctEnableSearchBar.getValue();
    }

    /** Returns whether the first-visit tab expiry education banner is shown in the tab picker. */
    public static boolean shouldShowExpiryBanner() {
        return ChromeFeatureList.sTabbedCctShowExpiryBanner.getValue();
    }
}
