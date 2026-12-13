// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.apptabs;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.Tab;

/** Unit tests for {@link AppTabsPlaceholder}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AppTabsPlaceholderUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Tab mTab;
    @Mock private Tab mOtherTab;

    @Test
    public void markAndIs_returnsTrueForMarkedTabAndFalseForUnmarkedTab() {
        when(mTab.getUserDataHost()).thenReturn(new UserDataHost());
        when(mOtherTab.getUserDataHost()).thenReturn(new UserDataHost());

        assertFalse(AppTabsPlaceholder.is(mTab));
        assertFalse(AppTabsPlaceholder.is(mOtherTab));

        AppTabsPlaceholder.mark(mTab);

        assertTrue(AppTabsPlaceholder.is(mTab));
        assertFalse(AppTabsPlaceholder.is(mOtherTab));
    }

    @Test
    public void is_returnsFalseForNullTab() {
        assertFalse(AppTabsPlaceholder.is(null));
    }

    @Test
    public void markAndIs_handlesDestroyedTabSafely() {
        when(mTab.isDestroyed()).thenReturn(true);

        AppTabsPlaceholder.mark(mTab);
        AppTabsPlaceholder.clear(mTab);
        assertFalse(AppTabsPlaceholder.is(mTab));
        verify(mTab, never()).getUserDataHost();
    }

    @Test
    public void clear_removesMarkerAndHandlesUnmarkedOrNullTab() {
        when(mTab.getUserDataHost()).thenReturn(new UserDataHost());
        AppTabsPlaceholder.mark(mTab);
        assertTrue(AppTabsPlaceholder.is(mTab));

        AppTabsPlaceholder.clear(mTab);
        assertFalse(AppTabsPlaceholder.is(mTab));

        // Clearing an unmarked or null tab is a no-op.
        AppTabsPlaceholder.clear(mTab);
        AppTabsPlaceholder.clear(null);
        assertFalse(AppTabsPlaceholder.is(mTab));
    }
}
