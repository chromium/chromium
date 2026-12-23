// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.when;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tab.WebContentsState.WebContentsStateMetadata;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.url.GURL;

/** Unit tests for {@link TabPersistenceUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabPersistenceUtilsUnitTest {
    private static final String NATIVE_NTP_URL = "chrome-native://newtab/";
    private static final String WEBUI_NTP_URL = "chrome://newtab/";
    private static final String REGULAR_URL = "https://www.example.com/";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Tab mTab;
    @Mock private WebContentsState mWebContentsState;

    @Test
    public void testShouldSkipTab_Tab_CleanNativeNtp() {
        stubCleanNativeNtpTab();

        assertTrue(TabPersistenceUtils.shouldSkipTab(mTab, /* isRecreating= */ false));
    }

    @Test
    public void testShouldSkipTab_Tab_Recreating_ReturnsFalse() {
        stubCleanNativeNtpTab();

        assertFalse(TabPersistenceUtils.shouldSkipTab(mTab, /* isRecreating= */ true));
    }

    @Test
    public void testShouldSkipTab_Tab_Pinned_ReturnsFalse() {
        stubCleanNativeNtpTab();
        when(mTab.getIsPinned()).thenReturn(true);

        assertFalse(TabPersistenceUtils.shouldSkipTab(mTab, /* isRecreating= */ false));
    }

    @Test
    public void testShouldSkipTab_Tab_Grouped_ReturnsFalse() {
        stubCleanNativeNtpTab();
        when(mTab.getTabGroupId()).thenReturn(TabGroupId.generateNew());

        assertFalse(TabPersistenceUtils.shouldSkipTab(mTab, /* isRecreating= */ false));
    }

    @Test
    public void testShouldSkipTab_Tab_NonNativePage_ReturnsFalse() {
        // Frozen or WebUI NTP tabs are not native pages and must not be skipped.
        stubCleanNativeNtpTab();
        when(mTab.isNativePage()).thenReturn(false);

        assertFalse(TabPersistenceUtils.shouldSkipTab(mTab, /* isRecreating= */ false));
    }

    @Test
    public void testShouldSkipTab_Tab_RegularUrl_ReturnsFalse() {
        when(mTab.isNativePage()).thenReturn(true);
        when(mTab.getUrl()).thenReturn(new GURL(REGULAR_URL));

        assertFalse(TabPersistenceUtils.shouldSkipTab(mTab, /* isRecreating= */ false));
    }

    @Test
    public void testShouldSkipTab_Tab_CanGoBack_ReturnsFalse() {
        stubCleanNativeNtpTab();
        when(mTab.canGoBack()).thenReturn(true);

        assertFalse(TabPersistenceUtils.shouldSkipTab(mTab, /* isRecreating= */ false));
    }

    @Test
    public void testShouldSkipTab_Tab_CanGoForward_ReturnsFalse() {
        stubCleanNativeNtpTab();
        when(mTab.canGoForward()).thenReturn(true);

        assertFalse(TabPersistenceUtils.shouldSkipTab(mTab, /* isRecreating= */ false));
    }

    @Test
    public void testShouldSkipTab_TabState_NullContentsState_ReturnsTrue() {
        TabState tabState = createTabState(NATIVE_NTP_URL);

        assertTrue(TabPersistenceUtils.shouldSkipTab(tabState));
    }

    @Test
    public void testShouldSkipTab_TabState_SingleEntryNativeNtp_ReturnsTrue() {
        TabState tabState =
                createTabStateWithContents(NATIVE_NTP_URL, metadata("New Tab", NATIVE_NTP_URL, 1));

        assertTrue(TabPersistenceUtils.shouldSkipTab(tabState));
    }

    @Test
    public void testShouldSkipTab_TabState_SingleEntryNativeNtpFragment_ReturnsTrue() {
        TabState tabState =
                createTabStateWithContents(
                        NATIVE_NTP_URL, metadata("New Tab", NATIVE_NTP_URL + "#most_visited", 1));

        assertTrue(TabPersistenceUtils.shouldSkipTab(tabState));
    }

    @Test
    public void testShouldSkipTab_TabState_NullUrl_ReturnsFalse() {
        assertFalse(TabPersistenceUtils.shouldSkipTab(new TabState()));
    }

    @Test
    public void testShouldSkipTab_TabState_RegularUrl_ReturnsFalse() {
        assertFalse(TabPersistenceUtils.shouldSkipTab(createTabState(REGULAR_URL)));
    }

    @Test
    public void testShouldSkipTab_TabState_WebUiNtp_ReturnsFalse() {
        // WebUI NTP uses chrome:// rather than chrome-native:// and must be preserved.
        assertFalse(TabPersistenceUtils.shouldSkipTab(createTabState(WEBUI_NTP_URL)));
    }

    @Test
    public void testShouldSkipTab_TabState_MultipleEntries_ReturnsFalse() {
        TabState tabState =
                createTabStateWithContents(NATIVE_NTP_URL, metadata("New Tab", NATIVE_NTP_URL, 2));

        assertFalse(TabPersistenceUtils.shouldSkipTab(tabState));
    }

    @Test
    public void testShouldSkipTab_TabState_UnreadableMetadata_ReturnsFalse() {
        TabState tabState = createTabStateWithContents(NATIVE_NTP_URL, /* metadata= */ null);

        assertFalse(TabPersistenceUtils.shouldSkipTab(tabState));
    }

    @Test
    public void testShouldSkipTab_TabState_PendingNtpOverCommittedUrl_ReturnsFalse() {
        TabState tabState =
                createTabStateWithContents(NATIVE_NTP_URL, metadata("Example", REGULAR_URL, 1));

        assertFalse(TabPersistenceUtils.shouldSkipTab(tabState));
    }

    @Test
    public void testShouldSkipTab_TabState_PendingNtpOverWebUiNtp_ReturnsFalse() {
        TabState tabState =
                createTabStateWithContents(NATIVE_NTP_URL, metadata("New Tab", WEBUI_NTP_URL, 1));

        assertFalse(TabPersistenceUtils.shouldSkipTab(tabState));
    }

    @Test
    public void testShouldSkipTab_TabState_Pinned_ReturnsFalse() {
        TabState tabState = createTabState(NATIVE_NTP_URL);
        tabState.isPinned = true;

        assertFalse(TabPersistenceUtils.shouldSkipTab(tabState));
    }

    @Test
    public void testShouldSkipTab_TabState_Grouped_ReturnsFalse() {
        TabState tabState = createTabState(NATIVE_NTP_URL);
        tabState.tabGroupId = TabGroupId.generateNew();

        assertFalse(TabPersistenceUtils.shouldSkipTab(tabState));
    }

    private void stubCleanNativeNtpTab() {
        lenient().when(mTab.isNativePage()).thenReturn(true);
        lenient().when(mTab.getUrl()).thenReturn(new GURL(NATIVE_NTP_URL));
    }

    private static TabState createTabState(String url) {
        TabState tabState = new TabState();
        tabState.url = new GURL(url);
        return tabState;
    }

    private TabState createTabStateWithContents(
            String url, @Nullable WebContentsStateMetadata metadata) {
        TabState tabState = createTabState(url);
        when(mWebContentsState.getMetadata()).thenReturn(metadata);
        tabState.contentsState = mWebContentsState;
        return tabState;
    }

    private static WebContentsStateMetadata metadata(
            String title, String virtualUrl, int entryCount) {
        return new WebContentsStateMetadata(
                title, virtualUrl, /* isOffTheRecord= */ false, entryCount);
    }
}
