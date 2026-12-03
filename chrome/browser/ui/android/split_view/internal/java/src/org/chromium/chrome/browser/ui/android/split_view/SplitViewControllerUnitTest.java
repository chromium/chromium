// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.android.split_view;

import static org.junit.Assert.assertEquals;

import android.app.Activity;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.split_tabs.SplitTabLayout;

/** Unit tests for {@link SplitViewController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SplitViewControllerUnitTest {
    private SplitViewController mController;

    @Before
    public void setUp() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        mController = new SplitViewController(activity);
    }

    @Test
    @Config(qualifiers = "w1200dp-h800dp-mdpi")
    public void testComputeDefaultLayout_Landscape() {
        // Verify that wider-than-tall windows default to a side-by-side Split View layout.
        assertEquals(SplitTabLayout.SIDE_BY_SIDE, mController.computeDefaultLayout());
    }

    @Test
    @Config(qualifiers = "w600dp-h900dp-mdpi")
    public void testComputeDefaultLayout_Portrait() {
        // Verify that taller-than-wide windows default to a stacked Split View layout.
        assertEquals(SplitTabLayout.STACKED, mController.computeDefaultLayout());
    }
}
