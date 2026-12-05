// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.os.Bundle;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;

import java.util.Set;

/** Unit tests for {@link TabbedCctServiceApi}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabbedCctServiceApiUnitTest {
    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void isTabbedCctAvailable_flagEnabled_returnsTrueWithOnlyAvailabilityKey() {
        Bundle result =
                TabbedCctServiceApi.handleExtraCommand(
                        TabbedCctServiceApi.EXTRA_COMMAND_IS_TABBED_CCT_AVAILABLE, Bundle.EMPTY);
        assertNotNull(result);
        assertEquals(Set.of(TabbedCctServiceApi.KEY_IS_AVAILABLE), result.keySet());
        assertTrue(result.getBoolean(TabbedCctServiceApi.KEY_IS_AVAILABLE, false));

        Bundle nullArgsResult =
                TabbedCctServiceApi.handleExtraCommand(
                        TabbedCctServiceApi.EXTRA_COMMAND_IS_TABBED_CCT_AVAILABLE, null);
        assertNotNull(nullArgsResult);
        assertEquals(Set.of(TabbedCctServiceApi.KEY_IS_AVAILABLE), nullArgsResult.keySet());
        assertTrue(nullArgsResult.getBoolean(TabbedCctServiceApi.KEY_IS_AVAILABLE, false));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void isTabbedCctAvailable_flagDisabled_returnsFalse() {
        Bundle result =
                TabbedCctServiceApi.handleExtraCommand(
                        TabbedCctServiceApi.EXTRA_COMMAND_IS_TABBED_CCT_AVAILABLE, Bundle.EMPTY);
        assertNotNull(result);
        assertEquals(Set.of(TabbedCctServiceApi.KEY_IS_AVAILABLE), result.keySet());
        assertFalse(result.getBoolean(TabbedCctServiceApi.KEY_IS_AVAILABLE, true));
    }

    @Test
    public void unknownOrNullCommand_returnsNull() {
        assertNull(TabbedCctServiceApi.handleExtraCommand("unknownCommand", Bundle.EMPTY));
        assertNull(TabbedCctServiceApi.handleExtraCommand(null, null));
    }
}
