// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.renderer_host;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.verify;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.content_public.browser.LoadUrlParams;

/** Unit tests for {@link ChromeNavigationUiData}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeNavigationUiDataUnitTest {
    private static final long FAKE_NATIVE_PTR = 42L;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ChromeNavigationUiData.Natives mNatives;

    @Before
    public void setUp() {
        ChromeNavigationUiDataJni.setInstanceForTesting(mNatives);
    }

    @Test
    public void testSetNavigationInitiatorForwardsToJni() {
        LoadUrlParams params = new LoadUrlParams("https://example.com");
        ChromeNavigationUiData uiData =
                ChromeNavigationUiData.getOrCreate(params)
                        .setNavigationInitiator(
                                ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE);

        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE),
                uiData.getNavigationInitiatorForTesting());

        doReturn(FAKE_NATIVE_PTR)
                .when(mNatives)
                .create(
                        /* bookmarkId= */ null,
                        /* twaLaunchToken= */ null,
                        /* forceNoHttpsUpgrade= */ false,
                        ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE);
        assertEquals(FAKE_NATIVE_PTR, uiData.getAsLong());
        verify(mNatives)
                .create(
                        /* bookmarkId= */ null,
                        /* twaLaunchToken= */ null,
                        /* forceNoHttpsUpgrade= */ false,
                        ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE);
    }

    @Test
    public void testDefaultNavigationInitiatorIsNull() {
        LoadUrlParams params = new LoadUrlParams("https://example.com");
        ChromeNavigationUiData uiData = ChromeNavigationUiData.getOrCreate(params);

        assertNull(uiData.getNavigationInitiatorForTesting());

        doReturn(FAKE_NATIVE_PTR)
                .when(mNatives)
                .create(
                        /* bookmarkId= */ null,
                        /* twaLaunchToken= */ null,
                        /* forceNoHttpsUpgrade= */ false,
                        /* navigationInitiator= */ null);
        assertEquals(FAKE_NATIVE_PTR, uiData.getAsLong());
    }

    @Test
    public void testSetNavigationInitiatorAssertsOnDuplicateSet() {
        LoadUrlParams params = new LoadUrlParams("https://example.com");
        ChromeNavigationUiData uiData =
                ChromeNavigationUiData.getOrCreate(params)
                        .setNavigationInitiator(ChromeNavigationInitiator.NEW_TAB_PAGE);

        assertThrows(
                AssertionError.class,
                () ->
                        uiData.setNavigationInitiator(
                                ChromeNavigationInitiator.OMNIBOX_DEFAULT_SEARCH_ENGINE));
    }
}
