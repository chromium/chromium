// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabDestroyStatus;

/** Unit tests for {@link TabReparentingParams}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabReparentingParamsUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Tab mTab;
    @Mock private TabModelSelector mSourceSelector;

    @Test
    public void testDestroy_returnsTabDestroyStatus() {
        when(mTab.destroy()).thenReturn(TabDestroyStatus.SLOW_SHUTDOWN);
        TabReparentingParams params =
                new TabReparentingParams(
                        mTab,
                        /* sourceSelector= */ null,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        /* recreationToken= */ 42L);

        assertEquals(TabDestroyStatus.SLOW_SHUTDOWN, params.destroy());
        verify(mTab).destroy();
    }

    @Test
    public void testDestroy_detachesFromSourceSelector() {
        when(mTab.destroy()).thenReturn(TabDestroyStatus.FAST_SHUTDOWN);
        TabReparentingParams params =
                new TabReparentingParams(
                        mTab,
                        mSourceSelector,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        /* recreationToken= */ 42L);

        assertEquals(TabDestroyStatus.FAST_SHUTDOWN, params.destroy());
        verify(mSourceSelector).detachTabForReparenting(mTab);
        verify(mTab).destroy();
    }
}
