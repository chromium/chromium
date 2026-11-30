// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.flags.ChromeFeatureList;

/** Unit tests for {@link TabbedCctUiConfig}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabbedCctUiConfigUnitTest {
    @Test
    public void defaultValues() {
        assertTrue(TabbedCctUiConfig.isSearchBarEnabled());
        assertFalse(TabbedCctUiConfig.shouldShowExpiryBanner());
    }

    @Test
    public void paramOverridesTakeEffect() {
        ChromeFeatureList.sTabbedCctEnableSearchBar.setForTesting(false);
        ChromeFeatureList.sTabbedCctShowExpiryBanner.setForTesting(true);

        assertFalse(TabbedCctUiConfig.isSearchBarEnabled());
        assertTrue(TabbedCctUiConfig.shouldShowExpiryBanner());
    }
}
