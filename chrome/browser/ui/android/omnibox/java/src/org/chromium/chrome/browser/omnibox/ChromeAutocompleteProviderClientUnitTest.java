// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.omnibox.ChromeAutocompleteProviderClient.EligibleTabs;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.url.JUnitTestGURLs;

import java.util.Arrays;
import java.util.List;

/** Unit tests for {@link ChromeAutocompleteProviderClient}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeAutocompleteProviderClientUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private TabModel createMockTabModel(List<Tab> tabs) {
        TabModel tabModel = mock(TabModel.class);
        doReturn(tabs.iterator()).when(tabModel).iterator();
        return tabModel;
    }

    @Test
    public void testGetAllEligibleTabs_noPendingLoadParams() {
        Tab activeTab = mock(Tab.class);
        doReturn(1).when(activeTab).getId();

        Tab hiddenTab = mock(Tab.class);
        doReturn(2).when(hiddenTab).getId();
        doReturn(true).when(hiddenTab).isInitialized();
        doReturn(null).when(hiddenTab).getPendingLoadParams();

        Tab uninitializedTab = mock(Tab.class);
        doReturn(3).when(uninitializedTab).getId();
        doReturn(false).when(uninitializedTab).isInitialized();

        TabModel model = createMockTabModel(List.of(activeTab, hiddenTab, uninitializedTab));

        EligibleTabs result =
                ChromeAutocompleteProviderClient.getAllEligibleTabs(
                        Arrays.asList(null, model), PageClassification.NTP, /* activeTabId= */ 1);

        assertEquals(List.of(hiddenTab), result.getTabs());
        assertFalse(result.hasPendingLoadTabs());
        assertTrue(result.getPendingLoadTabs().isEmpty());
        assertTrue(result.getPendingLoadUrls().isEmpty());
    }

    @Test
    public void testGetAllEligibleTabs_collectsPendingLoadTabsAndUrls() {
        LoadUrlParams pendingParams = new LoadUrlParams(JUnitTestGURLs.URL_2);

        Tab normalTab = mock(Tab.class);
        doReturn(1).when(normalTab).getId();
        doReturn(true).when(normalTab).isInitialized();
        doReturn(null).when(normalTab).getPendingLoadParams();

        Tab pendingTab = mock(Tab.class);
        doReturn(2).when(pendingTab).getId();
        doReturn(true).when(pendingTab).isInitialized();
        doReturn(pendingParams).when(pendingTab).getPendingLoadParams();
        doReturn(JUnitTestGURLs.URL_2).when(pendingTab).getUrl();

        TabModel model = createMockTabModel(List.of(normalTab, pendingTab));

        EligibleTabs result =
                ChromeAutocompleteProviderClient.getAllEligibleTabs(
                        List.of(model), PageClassification.NTP, /* activeTabId= */ 99);

        assertEquals(List.of(normalTab, pendingTab), result.getTabs());
        assertTrue(result.hasPendingLoadTabs());
        assertEquals(List.of(pendingTab), result.getPendingLoadTabs());
        assertEquals(List.of(JUnitTestGURLs.URL_2), result.getPendingLoadUrls());
    }

    @Test
    public void testGetAllEligibleTabs_includesActiveTabInHubSearch() {
        LoadUrlParams pendingParams = new LoadUrlParams(JUnitTestGURLs.URL_1);

        Tab activePendingTab = mock(Tab.class);
        doReturn(true).when(activePendingTab).isInitialized();
        doReturn(pendingParams).when(activePendingTab).getPendingLoadParams();
        doReturn(JUnitTestGURLs.URL_1).when(activePendingTab).getUrl();

        TabModel model = createMockTabModel(List.of(activePendingTab));

        EligibleTabs result =
                ChromeAutocompleteProviderClient.getAllEligibleTabs(
                        List.of(model),
                        PageClassification.ANDROID_HUB,
                        // Match Mockito's default getId() (0) so the test fails if Hub search stops
                        // short-circuiting the active-tab check.
                        /* activeTabId= */ 0);

        assertEquals(List.of(activePendingTab), result.getTabs());
        assertTrue(result.hasPendingLoadTabs());
        assertEquals(List.of(activePendingTab), result.getPendingLoadTabs());
        assertEquals(List.of(JUnitTestGURLs.URL_1), result.getPendingLoadUrls());
    }
}
