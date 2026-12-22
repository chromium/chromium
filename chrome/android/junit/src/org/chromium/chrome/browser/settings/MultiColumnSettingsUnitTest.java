// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.content.Context;

import androidx.fragment.app.Fragment;
import androidx.test.core.app.ApplicationProvider;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.about_settings.AboutChromeSettings;
import org.chromium.chrome.browser.settings.MultiColumnSettings.LayoutMode;

/** Robolectric unit tests for {@link MultiColumnSettings}. */
@RunWith(BaseRobolectricTestRunner.class)
public class MultiColumnSettingsUnitTest {
    /**
     * Regression test for crbug.com/561275965: A theme change destroys the settings activity and
     * detaches its fragments, but a pending layout pass on the old view hierarchy can still query
     * the column mode. A fragment that is not attached to a host has no context, which used to make
     * isTwoColumn() throw IllegalStateException from getResources().
     */
    @Test
    public void testIsTwoColumn_whenFragmentNotAttached_doesNotCrash() {
        MultiColumnSettings fragment = new MultiColumnSettings();

        assertFalse(fragment.isTwoColumn());
    }

    @Test
    public void testGetLayoutMode_whenFragmentNotAttached_isSingleColumn() {
        MultiColumnSettings fragment = new MultiColumnSettings();

        assertEquals(LayoutMode.SINGLE_COLUMN, fragment.getLayoutMode());
    }

    @Test
    public void testComputeLayoutMode_singleColumn() {
        // Single-column wins regardless of the rail or the width.
        assertEquals(
                LayoutMode.SINGLE_COLUMN,
                MultiColumnSettings.computeLayoutMode(
                        /* isTwoColumn= */ false,
                        /* isNavRailEnabled= */ true,
                        /* availableWidthPx= */ 1000,
                        /* expandedRailMinWidthPx= */ 840));
        assertEquals(
                LayoutMode.SINGLE_COLUMN,
                MultiColumnSettings.computeLayoutMode(
                        /* isTwoColumn= */ false,
                        /* isNavRailEnabled= */ false,
                        /* availableWidthPx= */ 1000,
                        /* expandedRailMinWidthPx= */ 840));
    }

    @Test
    public void testComputeLayoutMode_navRailDisabled_isAlwaysExpanded() {
        assertEquals(
                LayoutMode.EXPANDED_RAIL,
                MultiColumnSettings.computeLayoutMode(
                        /* isTwoColumn= */ true,
                        /* isNavRailEnabled= */ false,
                        /* availableWidthPx= */ 600,
                        /* expandedRailMinWidthPx= */ 840));
    }

    @Test
    public void testComputeLayoutMode_navRailEnabled_switchesAtBreakpoint() {
        assertEquals(
                LayoutMode.COMPACT_RAIL,
                MultiColumnSettings.computeLayoutMode(
                        /* isTwoColumn= */ true,
                        /* isNavRailEnabled= */ true,
                        /* availableWidthPx= */ 839,
                        /* expandedRailMinWidthPx= */ 840));
        assertEquals(
                LayoutMode.EXPANDED_RAIL,
                MultiColumnSettings.computeLayoutMode(
                        /* isTwoColumn= */ true,
                        /* isNavRailEnabled= */ true,
                        /* availableWidthPx= */ 840,
                        /* expandedRailMinWidthPx= */ 840));
    }

    @Test
    public void testIsValidDetailFragment() {
        Context context = ApplicationProvider.getApplicationContext();

        assertTrue(
                MultiColumnSettings.isValidDetailFragment(
                        context, AboutChromeSettings.class.getName()));
        assertFalse(MultiColumnSettings.isValidDetailFragment(context, Fragment.class.getName()));
        assertFalse(MultiColumnSettings.isValidDetailFragment(context, String.class.getName()));
        assertFalse(
                MultiColumnSettings.isValidDetailFragment(context, "com.example.NotARealFragment"));
    }
}
