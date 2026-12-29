// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor.scene_layer;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;

import android.graphics.Color;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.compositor.layouts.components.LayoutTab;
import org.chromium.chrome.browser.tab.TabId;

/** Tests for {@link StaticTabContent}. */
@RunWith(BaseRobolectricTestRunner.class)
public class StaticTabContentUnitTest {
    private static final @TabId int TAB_ID = 7;

    @Test
    public void testFromLayoutTab() {
        // Arrange: the layout tab of a tab that is red and cannot use its live texture.
        LayoutTab layoutTab =
                new LayoutTab(
                        TAB_ID,
                        /* maxContentTextureWidth= */ 100,
                        /* maxContentTextureHeight= */ 200);
        layoutTab.initFromHost(Color.RED, /* canUseLiveTexture= */ false);

        // Act: create the content from the layout tab.
        StaticTabContent content = StaticTabContent.fromLayoutTab(layoutTab);

        // Assert: the content describes the same tab.
        assertEquals(TAB_ID, content.tabId);
        assertEquals(Color.RED, content.backgroundColor);
        assertFalse(content.canUseLiveTexture);
    }
}
