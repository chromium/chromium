// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab.tab_restore;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Token;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tab.WebContentsStateJni;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationEntry;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** Unit tests for {@link HistoricalTabSaverImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class HistoricalTabSaverImplUnitTest {
    private static final GURL TEST_URL = new GURL("https://www.chromium.org");

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private final SettableMonotonicObservableSupplier<TabModel> mSecondaryTabModelSupplier =
            ObservableSuppliers.createMonotonic();

    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private NavigationController mNavigationController;
    @Mock private TabModel mTabModel;
    @Mock private TabModel mSecondaryTabModel;
    @Mock private HistoricalTabSaverImpl.Natives mHistoricalTabSaverJni;
    @Mock private WebContentsState.Natives mWebContentsStateJni;

    private HistoricalTabSaverImpl mHistoricalTabSaver;

    @Before
    public void setUp() {
        HistoricalTabSaverImplJni.setInstanceForTesting(mHistoricalTabSaverJni);
        WebContentsStateJni.setInstanceForTesting(mWebContentsStateJni);
        mHistoricalTabSaver = new HistoricalTabSaverImpl(mTabModel);

        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(false);

        mSecondaryTabModelSupplier.set(mSecondaryTabModel);
    }

    @After
    public void tearDown() {
        mHistoricalTabSaver.destroy();
    }

    /** Tests nothing is saved for an empty group. */
    @Test
    public void testCreateHistoricalGroup_Empty() {
        HistoricalEntry group =
                new HistoricalEntry(
                        TabGroupId.fromRawToken(new Token(1L, 2L)),
                        "Foo",
                        TabGroupColorId.GREY,
                        Arrays.asList(new Tab[0]),
                        /* savedTabGroupSyncId= */ null);
        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTabOrGroup(group);

        assertEquals(HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID, entryId);
        verifyNoMoreInteractions(mHistoricalTabSaverJni);
    }

    /** Tests nothing is saved for an empty bulk closure. */
    @Test
    public void testCreateHistoricalBulk_Empty() {
        ArrayList<HistoricalEntry> entries = new ArrayList<>();
        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalBulkClosure(entries);

        assertEquals(HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID, entryId);
        verifyNoMoreInteractions(mHistoricalTabSaverJni);
    }

    /** Tests nothing is saved for an incognito tab closure. */
    @Test
    public void testCreateHistoricalBulk_Incognito() {
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        Tab tab = createFrozenMockTab(0, mIncognitoProfile);
        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(tab);

        assertEquals(HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID, entryId);
        verifyNoMoreInteractions(mHistoricalTabSaverJni);
    }

    /** Tests saving a single tab. */
    @Test
    public void testCreateHistoricalTab() {
        stubCreateHistoricalTab();
        Tab tab = createMockTab(0);
        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(tab);

        assertEquals(11, entryId);
        ByteBuffer buf = ByteBuffer.allocateDirect(0);
        verify(mHistoricalTabSaverJni).createHistoricalTab(tab, 0, buf, -1);
    }

    /** Tests nothing is saved if the secondary model has it. */
    @Test
    public void testCreateHistoricalBulk_SkipsTabsInSecondaryModel() {
        Tab tab = createFrozenMockTab(0, mProfile);
        doReturn(tab).when(mSecondaryTabModel).getTabById(tab.getId());
        mHistoricalTabSaver.addSecondaryTabModelSupplier(mSecondaryTabModelSupplier);
        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(tab);

        assertEquals(HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID, entryId);
        verifyNoMoreInteractions(mHistoricalTabSaverJni);
    }

    /** Tests collapsing a bulk closure with a single tab into a single tab entry. */
    @Test
    public void testCreateHistoricalTab_FromBulk() {
        stubCreateHistoricalTab();
        Tab tab = createMockTab(0);

        @TabRestoreEntryId
        int entryId =
                mHistoricalTabSaver.createHistoricalBulkClosure(
                        Collections.singletonList(new HistoricalEntry(tab)));

        assertEquals(11, entryId);
        ByteBuffer buf = ByteBuffer.allocateDirect(0);
        verify(mHistoricalTabSaverJni).createHistoricalTab(tab, 0, buf, -1);
    }

    /**
     * Tests collapsing a bulk closure with a single tab into a single tab entry with non null web
     * contents state buffer.
     */
    @Test
    public void testCreateHistoricalTab_FromBulk_NonNullBuffer() {
        stubCreateHistoricalTab();
        ByteBuffer buf = ByteBuffer.allocateDirect(3);
        WebContentsState tempState = new WebContentsState(buf, /* version= */ 1);

        MockTab tab = MockTab.createAndInitialize(0, mProfile);
        tab.setGurlOverrideForTesting(new GURL("https://www.google.com"));
        TabTestUtils.setWebContentsState(tab, tempState);

        @TabRestoreEntryId
        int entryId =
                mHistoricalTabSaver.createHistoricalBulkClosure(
                        Collections.singletonList(new HistoricalEntry(tab)));

        assertEquals(11, entryId);
        verify(mHistoricalTabSaverJni).createHistoricalTab(tab, 0, buf, 1);
    }

    /**
     * Tests saving a lazy-load tab with pendingLoadParams and no WebContents or WebContentsState.
     */
    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_PendingLoadParams() {
        stubCreateHistoricalTab();
        stubPendingLoadTab(/* webContents= */ null);
        ByteBuffer buf = stubSingleNavigationState();

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(mTab);

        assertEquals(11, entryId);
        verify(mHistoricalTabSaverJni)
                .createHistoricalTab(mTab, 0, buf, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
    }

    /** Tests saving a lazy-load tab that has an unnavigated WebContents and pendingLoadParams. */
    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_PendingLoadParams_WithUnnavigatedWebContents() {
        stubCreateHistoricalTab();
        stubPendingLoadTab(mWebContents);
        when(mWebContentsStateJni.getContentsStateAsByteBuffer(mWebContents)).thenReturn(null);
        ByteBuffer buf = stubSingleNavigationState();

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(mTab);

        assertEquals(11, entryId);
        verify(mHistoricalTabSaverJni)
                .createHistoricalTab(mTab, 0, buf, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
    }

    /**
     * Tests saving a tab that has both a navigated WebContents and pendingLoadParams by appending
     * the pending navigation to the extracted state.
     */
    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_PendingLoadParams_WithNavigatedWebContents() {
        stubCreateHistoricalTab();
        stubPendingLoadTab(mWebContents);
        ByteBuffer existingBuf = ByteBuffer.allocateDirect(4);
        ByteBuffer appendedBuf = ByteBuffer.allocateDirect(8);
        when(mWebContentsStateJni.getContentsStateAsByteBuffer(mWebContents))
                .thenReturn(existingBuf);
        when(mWebContentsStateJni.appendPendingNavigation(
                        mProfile,
                        existingBuf,
                        WebContentsState.CONTENTS_STATE_CURRENT_VERSION,
                        false,
                        "Google",
                        "https://www.google.com",
                        null,
                        0,
                        null))
                .thenReturn(appendedBuf);

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(mTab);

        assertEquals(11, entryId);
        verify(mHistoricalTabSaverJni)
                .createHistoricalTab(
                        mTab, 0, appendedBuf, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
    }

    /** Tests that lazy-load pendingLoadParams tabs are skipped when rework is disabled. */
    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_PendingLoadParams_ReworkDisabled() {
        when(mTab.getId()).thenReturn(0);
        when(mTab.getWebContents()).thenReturn(null);

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(mTab);

        assertEquals(HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID, entryId);
        verifyNoMoreInteractions(mHistoricalTabSaverJni, mWebContentsStateJni);
    }

    /**
     * Tests that a live navigated WebContents with pendingLoadParams still uses tempState without
     * synthesizing or appending WebContentsState when rework is disabled.
     */
    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void
            testCreateHistoricalTab_PendingLoadParams_WithNavigatedWebContents_ReworkDisabled() {
        stubCreateHistoricalTab();
        when(mTab.getId()).thenReturn(0);
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mWebContents.getLastCommittedUrl()).thenReturn(TEST_URL);

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(mTab);

        assertEquals(11, entryId);
        ByteBuffer emptyBuf = ByteBuffer.allocateDirect(0);
        verify(mHistoricalTabSaverJni).createHistoricalTab(mTab, 0, emptyBuf, -1);
        verifyNoMoreInteractions(mWebContentsStateJni);
    }

    /**
     * Tests collapsing a bulk closure with a single lazy-load tab synthesizes WebContentsState
     * once.
     */
    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_FromBulk_PendingLoadParams() {
        stubCreateHistoricalTab();
        stubPendingLoadTab(/* webContents= */ null);
        ByteBuffer buf = stubSingleNavigationState();

        @TabRestoreEntryId
        int entryId =
                mHistoricalTabSaver.createHistoricalBulkClosure(
                        Collections.singletonList(new HistoricalEntry(mTab)));

        assertEquals(11, entryId);
        verify(mWebContentsStateJni, times(1))
                .createSingleNavigationStateAsByteBuffer(
                        mProfile, "Google", "https://www.google.com", null, 0, null);
        verify(mHistoricalTabSaverJni)
                .createHistoricalTab(mTab, 0, buf, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
    }

    /**
     * Tests saving a live navigated tab when rework is enabled reuses native WebContents without
     * synthesizing WebContentsState.
     */
    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_NavigatedWebContents_ReworkEnabled() {
        stubCreateHistoricalTab();
        Tab tab = createMockTab(0);

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(tab);

        assertEquals(11, entryId);
        ByteBuffer emptyBuf = ByteBuffer.allocateDirect(0);
        verify(mHistoricalTabSaverJni).createHistoricalTab(tab, 0, emptyBuf, -1);
        verifyNoMoreInteractions(mWebContentsStateJni);
    }

    /**
     * Tests saving a tab whose initial navigation is still pending commit (no committed URL and
     * pendingLoadParams already cleared by TabImpl#loadIfNeeded).
     */
    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_UnnavigatedWebContents_PendingEntry() {
        stubCreateHistoricalTab();
        GURL actualUrl = new GURL("https://actual.example.com");
        GURL virtualUrl = new GURL("https://www.google.com");
        NavigationEntry pendingEntry =
                createNavigationEntry(
                        actualUrl, virtualUrl, "Pending Title", /* isInitialEntry= */ false);
        stubPendingEntryTab(pendingEntry, "Tab Title");
        ByteBuffer buf = stubSingleNavigationState("Tab Title", virtualUrl.getSpec());

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(mTab);

        assertEquals(11, entryId);
        verify(mHistoricalTabSaverJni)
                .createHistoricalTab(mTab, 0, buf, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
    }

    /**
     * Tests that pending-entry synthesis falls back to the entry title when the tab title is empty.
     */
    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_UnnavigatedWebContents_PendingEntry_EmptyTabTitle() {
        stubCreateHistoricalTab();
        GURL pendingUrl = new GURL("https://www.google.com");
        NavigationEntry pendingEntry =
                createNavigationEntry(
                        pendingUrl, pendingUrl, "Pending Title", /* isInitialEntry= */ false);
        stubPendingEntryTab(pendingEntry, "");
        ByteBuffer buf = stubSingleNavigationState("Pending Title", pendingUrl.getSpec());

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(mTab);

        assertEquals(11, entryId);
        verify(mHistoricalTabSaverJni)
                .createHistoricalTab(mTab, 0, buf, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
    }

    /**
     * Tests that pending-entry synthesis falls back to tempState (-1) when state synthesis returns
     * null.
     */
    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_UnnavigatedWebContents_PendingEntry_SynthesisReturnsNull() {
        stubCreateHistoricalTab();
        GURL pendingUrl = new GURL("https://www.google.com");
        NavigationEntry pendingEntry =
                createNavigationEntry(
                        pendingUrl, pendingUrl, "Pending Title", /* isInitialEntry= */ false);
        stubPendingEntryTab(pendingEntry, "Tab Title");
        when(mWebContentsStateJni.createSingleNavigationStateAsByteBuffer(
                        mProfile, "Tab Title", pendingUrl.getSpec(), null, 0, null))
                .thenReturn(null);

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(mTab);

        assertEquals(11, entryId);
        ByteBuffer emptyBuf = ByteBuffer.allocateDirect(0);
        verify(mHistoricalTabSaverJni).createHistoricalTab(mTab, 0, emptyBuf, -1);
    }

    /**
     * Tests that initial entries and non-HTTP(S) pending entries (e.g. data: URLs) are not
     * synthesized into WebContentsState.
     */
    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_UnnavigatedWebContents_PendingEntry_SkipsInitialAndData() {
        GURL httpUrl = new GURL("https://www.google.com");
        NavigationEntry initialEntry =
                createNavigationEntry(httpUrl, httpUrl, "Google", /* isInitialEntry= */ true);
        stubPendingEntryTab(initialEntry, /* tabTitle= */ null);

        assertEquals(
                HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID,
                mHistoricalTabSaver.createHistoricalTab(mTab));

        GURL dataUrl = new GURL("data:text/html,hello");
        // Non-HTTP(S) actual URL with HTTP(S) virtual URL exercises entry.getUrl() check.
        when(mNavigationController.getVisibleEntry())
                .thenReturn(
                        createNavigationEntry(
                                dataUrl, httpUrl, "Data", /* isInitialEntry= */ false));

        assertEquals(
                HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID,
                mHistoricalTabSaver.createHistoricalTab(mTab));

        // HTTP(S) actual URL with non-HTTP(S) virtual URL exercises entry.getVirtualUrl() check.
        when(mNavigationController.getVisibleEntry())
                .thenReturn(
                        createNavigationEntry(
                                httpUrl, dataUrl, "Data", /* isInitialEntry= */ false));

        assertEquals(
                HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID,
                mHistoricalTabSaver.createHistoricalTab(mTab));
        verifyNoMoreInteractions(mHistoricalTabSaverJni, mWebContentsStateJni);
    }

    /** Tests that an unnavigated WebContents with a pending entry is skipped when rework is off. */
    @Test
    @DisableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_UnnavigatedWebContents_PendingEntry_ReworkDisabled() {
        when(mWebContents.getLastCommittedUrl()).thenReturn(GURL.emptyGURL());
        when(mTab.getId()).thenReturn(0);
        when(mTab.getWebContents()).thenReturn(mWebContents);

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(mTab);

        assertEquals(HistoricalTabSaver.INVALID_TAB_RESTORE_ENTRY_ID, entryId);
        verifyNoMoreInteractions(mHistoricalTabSaverJni, mWebContentsStateJni);
    }

    /**
     * Tests that a pendingLoadParams tab falls back to tempState (-1) when state synthesis returns
     * null.
     */
    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalTab_PendingLoadParams_SynthesisReturnsNull() {
        stubCreateHistoricalTab();
        stubPendingLoadTab(/* webContents= */ null);
        when(mWebContentsStateJni.createSingleNavigationStateAsByteBuffer(
                        mProfile, "Google", "https://www.google.com", null, 0, null))
                .thenReturn(null);

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTab(mTab);

        assertEquals(11, entryId);
        ByteBuffer emptyBuf = ByteBuffer.allocateDirect(0);
        verify(mHistoricalTabSaverJni).createHistoricalTab(mTab, 0, emptyBuf, -1);
    }

    /**
     * Tests that a multi-tab group closure with a pendingLoadParams tab populates per-tab
     * byteBuffers and savedStateVersions without collapsing.
     */
    @Test
    @EnableFeatures(ChromeFeatureList.UNDOABLE_TAB_CLOSURE_REWORK)
    public void testCreateHistoricalGroup_PendingLoadParams() {
        stubCreateHistoricalGroup();
        Tab liveTab = createMockTab(1);
        stubPendingLoadTab(/* webContents= */ null);
        ByteBuffer synthesizedBuf = stubSingleNavigationState();

        List<Tab> tabList = List.of(liveTab, mTab);
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(728L, 324789L));
        HistoricalEntry group =
                new HistoricalEntry(
                        tabGroupId,
                        "Foo",
                        TabGroupColorId.GREY,
                        tabList,
                        /* savedTabGroupSyncId= */ null);

        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTabOrGroup(group);

        assertEquals(22, entryId);
        List<ByteBuffer> expectedBuffers = List.of(ByteBuffer.wrap(new byte[0]), synthesizedBuf);
        int[] expectedVersions = new int[] {-1, WebContentsState.CONTENTS_STATE_CURRENT_VERSION};
        verify(mHistoricalTabSaverJni)
                .createHistoricalGroup(
                        eq(mTabModel),
                        eq(tabGroupId),
                        eq(""),
                        eq("Foo"),
                        eq(TabGroupColorId.GREY),
                        eq(tabList),
                        eq(expectedBuffers),
                        eq(expectedVersions));
    }

    private void stubPendingLoadTab(@Nullable WebContents webContents) {
        LoadUrlParams pendingLoadParams = new LoadUrlParams("https://www.google.com");
        when(mTab.getId()).thenReturn(0);
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mTab.getTitle()).thenReturn("Google");
        when(mTab.getUrl()).thenReturn(new GURL("https://www.google.com"));
        when(mTab.getWebContents()).thenReturn(webContents);
        when(mTab.getPendingLoadParams()).thenReturn(pendingLoadParams);
    }

    private void stubPendingEntryTab(NavigationEntry pendingEntry, @Nullable String tabTitle) {
        when(mWebContents.getLastCommittedUrl()).thenReturn(GURL.emptyGURL());
        when(mWebContents.getNavigationController()).thenReturn(mNavigationController);
        when(mNavigationController.getVisibleEntry()).thenReturn(pendingEntry);
        when(mTab.getId()).thenReturn(0);
        if (tabTitle != null) {
            when(mTab.getProfile()).thenReturn(mProfile);
            when(mTab.getTitle()).thenReturn(tabTitle);
        }
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mTab.getPendingLoadParams()).thenReturn(null);
    }

    private static NavigationEntry createNavigationEntry(
            GURL url, GURL virtualUrl, String title, boolean isInitialEntry) {
        return new NavigationEntry(
                /* index= */ 0,
                url,
                virtualUrl,
                url,
                title,
                /* favicon= */ null,
                /* transition= */ 0,
                /* timestamp= */ 0L,
                isInitialEntry);
    }

    private ByteBuffer stubSingleNavigationState() {
        return stubSingleNavigationState("Google", "https://www.google.com");
    }

    private ByteBuffer stubSingleNavigationState(String title, String url) {
        ByteBuffer buf = ByteBuffer.allocateDirect(4);
        when(mWebContentsStateJni.createSingleNavigationStateAsByteBuffer(
                        mProfile, title, url, null, 0, null))
                .thenReturn(buf);
        return buf;
    }

    /** Tests a bulk closure is collapsed to a group if there is just a group. */
    @Test
    public void testCreateHistoricalGroup_FromBulk() {
        stubCreateHistoricalGroup();
        Tab tab0 = createMockTab(0);
        Tab tab1 = createMockTab(1);

        // Also test duplicates are allowed.
        List<Tab> tabList = List.of(tab0, tab1);
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(728L, 324789L));
        HistoricalEntry group =
                new HistoricalEntry(
                        tabGroupId,
                        "Foo",
                        TabGroupColorId.GREY,
                        tabList,
                        /* savedTabGroupSyncId= */ null);
        @TabRestoreEntryId
        int entryId =
                mHistoricalTabSaver.createHistoricalBulkClosure(Collections.singletonList(group));
        assertEquals(22, entryId);

        byte[] bytes = new byte[0];
        ByteBuffer buf = ByteBuffer.wrap(bytes);
        List<ByteBuffer> buffers = List.of(buf, buf);
        int[] versions = new int[] {-1, -1};
        verify(mHistoricalTabSaverJni)
                .createHistoricalGroup(
                        eq(mTabModel),
                        eq(tabGroupId),
                        eq(""),
                        eq("Foo"),
                        eq(TabGroupColorId.GREY),
                        eq(tabList),
                        eq(buffers),
                        eq(versions));
    }

    /** Tests a group's saved tab group sync ID is passed through to native. */
    @Test
    public void testCreateHistoricalGroup_WithSyncId() {
        stubCreateHistoricalGroup();
        Tab tab0 = createMockTab(0);
        Tab tab1 = createMockTab(1);

        List<Tab> tabList = List.of(tab0, tab1);
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(728L, 324789L));
        String syncId = "1a2b3c4d-5e6f-4a7b-8c9d-0e1f2a3b4c5d";
        HistoricalEntry group =
                new HistoricalEntry(tabGroupId, "Foo", TabGroupColorId.GREY, tabList, syncId);
        assertEquals(syncId, group.getSavedTabGroupSyncId());

        int entryId = mHistoricalTabSaver.createHistoricalTabOrGroup(group);
        assertEquals(22, entryId);

        byte[] bytes = new byte[0];
        ByteBuffer buf = ByteBuffer.wrap(bytes);
        List<ByteBuffer> buffers = List.of(buf, buf);
        int[] versions = new int[] {-1, -1};
        verify(mHistoricalTabSaverJni)
                .createHistoricalGroup(
                        eq(mTabModel),
                        eq(tabGroupId),
                        eq(syncId),
                        eq("Foo"),
                        eq(TabGroupColorId.GREY),
                        eq(tabList),
                        eq(buffers),
                        eq(versions));
    }

    /** Tests incognito tabs are removed and collapse to a single tab. */
    @Test
    public void testCreateHistoricalGroup_FromGroupWithIncognito_SingleTabGroupSupported() {
        stubCreateHistoricalGroup();
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        Tab tab0 = createMockTab(0);
        Tab tab1 = createFrozenMockTab(1, mIncognitoProfile);

        // Also test duplicates are allowed.
        List<Tab> tabList = List.of(tab0, tab1);
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(1L, 2L));
        HistoricalEntry group =
                new HistoricalEntry(
                        tabGroupId,
                        "Foo",
                        TabGroupColorId.GREY,
                        tabList,
                        /* savedTabGroupSyncId= */ null);
        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTabOrGroup(group);
        assertEquals(22, entryId);

        byte[] bytes = new byte[0];
        ByteBuffer buf = ByteBuffer.wrap(bytes);
        List<ByteBuffer> buffers = List.of(buf);
        int[] versions = new int[] {-1};
        verify(mHistoricalTabSaverJni)
                .createHistoricalGroup(
                        eq(mTabModel),
                        eq(tabGroupId),
                        eq(""),
                        eq("Foo"),
                        eq(TabGroupColorId.GREY),
                        eq(List.of(tab0)),
                        eq(buffers),
                        eq(versions));
    }

    /** Tests that collapsing is ignored if the tab has a tab group ID. */
    @Test
    public void testCreateHistoricalGroup_FromSingleTabGroup() {
        stubCreateHistoricalGroup();
        Tab tab = createMockTab(0);

        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(1L, 2L));
        HistoricalEntry group =
                new HistoricalEntry(
                        tabGroupId,
                        "Foo",
                        TabGroupColorId.GREY,
                        List.of(tab),
                        /* savedTabGroupSyncId= */ null);
        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTabOrGroup(group);
        assertEquals(22, entryId);

        byte[] bytes = new byte[0];
        ByteBuffer buf = ByteBuffer.wrap(bytes);
        List<ByteBuffer> buffers = List.of(buf);
        int[] versions = new int[] {-1};
        verify(mHistoricalTabSaverJni)
                .createHistoricalGroup(
                        eq(mTabModel),
                        eq(tabGroupId),
                        eq(""),
                        eq("Foo"),
                        eq(TabGroupColorId.GREY),
                        eq(List.of(tab)),
                        eq(buffers),
                        eq(versions));
    }

    /** Tests incognito tabs are removed and maintain a group. */
    @Test
    public void testCreateHistoricalGroup_FromGroupWithIncognito() {
        stubCreateHistoricalGroup();
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        Tab tab0 = createMockTab(0);
        Tab tab1 = createFrozenMockTab(1, mIncognitoProfile);
        Tab tab2 = createMockTab(2);

        // Also test duplicates are allowed.
        List<Tab> tabList = List.of(tab0, tab1, tab2);
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(4L, 5L));
        HistoricalEntry group =
                new HistoricalEntry(
                        tabGroupId,
                        "Foo",
                        TabGroupColorId.GREY,
                        tabList,
                        /* savedTabGroupSyncId= */ null);
        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTabOrGroup(group);
        assertEquals(22, entryId);

        byte[] bytes = new byte[0];
        ByteBuffer buf = ByteBuffer.wrap(bytes);
        List<ByteBuffer> buffers = List.of(buf, buf);
        int[] versions = new int[] {-1, -1};
        verify(mHistoricalTabSaverJni)
                .createHistoricalGroup(
                        eq(mTabModel),
                        eq(tabGroupId),
                        eq(""),
                        eq("Foo"),
                        eq(TabGroupColorId.GREY),
                        eq(List.of(tab0, tab2)),
                        eq(buffers),
                        eq(versions));
    }

    /** Tests the sync ID survives validation when an incognito tab is removed from the group. */
    @Test
    public void testCreateHistoricalGroup_WithSyncIdAndIncognito() {
        stubCreateHistoricalGroup();
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        Tab tab0 = createMockTab(0);
        Tab tab1 = createFrozenMockTab(1, mIncognitoProfile);
        Tab tab2 = createMockTab(2);

        List<Tab> tabList = List.of(tab0, tab1, tab2);
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(4L, 5L));
        String syncId = "1a2b3c4d-5e6f-4a7b-8c9d-0e1f2a3b4c5d";
        HistoricalEntry group =
                new HistoricalEntry(tabGroupId, "Foo", TabGroupColorId.GREY, tabList, syncId);
        int entryId = mHistoricalTabSaver.createHistoricalTabOrGroup(group);
        assertEquals(22, entryId);

        byte[] bytes = new byte[0];
        ByteBuffer buf = ByteBuffer.wrap(bytes);
        List<ByteBuffer> buffers = List.of(buf, buf);
        int[] versions = new int[] {-1, -1};
        verify(mHistoricalTabSaverJni)
                .createHistoricalGroup(
                        eq(mTabModel),
                        eq(tabGroupId),
                        eq(syncId),
                        eq("Foo"),
                        eq(TabGroupColorId.GREY),
                        eq(List.of(tab0, tab2)),
                        eq(buffers),
                        eq(versions));
    }

    /** Tests duplicates are allowed. */
    @Test
    public void testCreateHistoricalGroup_FromGroupWithDuplicates() {
        stubCreateHistoricalGroup();
        Tab tab0 = createMockTab(0);

        // Also test duplicates are allowed.
        List<Tab> tabList = List.of(tab0, tab0, tab0);
        TabGroupId tabGroupId = TabGroupId.fromRawToken(new Token(4L, 5L));
        HistoricalEntry group =
                new HistoricalEntry(
                        tabGroupId,
                        "Foo",
                        TabGroupColorId.GREY,
                        tabList,
                        /* savedTabGroupSyncId= */ null);
        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalTabOrGroup(group);
        assertEquals(22, entryId);

        byte[] bytes = new byte[0];
        ByteBuffer buf = ByteBuffer.wrap(bytes);
        List<ByteBuffer> buffers = List.of(buf, buf, buf);
        int[] versions = new int[] {-1, -1, -1};
        verify(mHistoricalTabSaverJni)
                .createHistoricalGroup(
                        eq(mTabModel),
                        eq(tabGroupId),
                        eq(""),
                        eq("Foo"),
                        eq(TabGroupColorId.GREY),
                        eq(tabList),
                        eq(buffers),
                        eq(versions));
    }

    /** Tests a bulk closure of tabs including some invalid entries. */
    @Test
    public void testCreateHistoricalBulk_AllTabsWithInvalid() {
        stubCreateHistoricalBulkClosure();
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        Tab tab0 = createFrozenMockTab(0, mIncognitoProfile);
        Tab tab1 = createMockTab(1);
        Tab tab2 = createMockTab(2);

        // Also test duplicates are allowed.
        List<HistoricalEntry> entries = new ArrayList<>();
        entries.add(new HistoricalEntry(tab0));
        entries.add(new HistoricalEntry(tab1));
        entries.add(new HistoricalEntry(tab2));
        entries.add(new HistoricalEntry(tab2));
        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalBulkClosure(entries);
        assertEquals(33, entryId);

        byte[] bytes = new byte[0];
        ByteBuffer buf = ByteBuffer.wrap(bytes);
        List<ByteBuffer> buffers = List.of(buf, buf, buf);
        int[] versions = new int[] {-1, -1, -1};
        verify(mHistoricalTabSaverJni)
                .createHistoricalBulkClosure(
                        eq(mTabModel),
                        eq(new ArrayList<TabGroupId>()),
                        eq(new ArrayList<String>()),
                        eq(new ArrayList<String>()),
                        eq(new int[0]),
                        eq(Arrays.asList(new TabGroupId[] {null, null, null})),
                        eq(List.of(tab1, tab2, tab2)),
                        eq(buffers),
                        eq(versions));
    }

    /** Tests a bulk closure of tabs and groups including some invalid entries. */
    @Test
    public void testCreateHistoricalBulk_MixedWithInvalid() {
        stubCreateHistoricalBulkClosure();
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        // Tab.
        Tab tab0 = createMockTab(0);
        // Incognito tab.
        Tab tab1 = createFrozenMockTab(1, mIncognitoProfile);
        // Incognito group.
        Tab tab2 = createFrozenMockTab(2, mIncognitoProfile);
        Tab tab3 = createFrozenMockTab(3, mIncognitoProfile);
        // Group.
        Tab tab4 = createMockTab(4);
        Tab tab5 = createFrozenMockTab(5, mIncognitoProfile);
        Tab tab6 = createMockTab(6);
        // Tab.
        Tab tab7 = createMockTab(7);
        // Group collapse to tab.
        Tab tab8 = createMockTab(8);
        Tab tab9 = createFrozenMockTab(9, mIncognitoProfile);
        // Group.
        Tab tab10 = createMockTab(10);
        Tab tab11 = createMockTab(11);

        // Also test duplicates are allowed.
        List<HistoricalEntry> entries = new ArrayList<>();
        entries.add(new HistoricalEntry(tab0));
        entries.add(new HistoricalEntry(tab1));
        entries.add(
                new HistoricalEntry(
                        TabGroupId.fromRawToken(new Token(27839L, 4789L)),
                        "Incognito",
                        TabGroupColorId.GREY,
                        Arrays.asList(new Tab[] {tab2, tab3}),
                        /* savedTabGroupSyncId= */ null));
        TabGroupId tabGroupId1 = TabGroupId.fromRawToken(new Token(789L, 3289L));
        entries.add(
                new HistoricalEntry(
                        tabGroupId1,
                        "Group 1",
                        TabGroupColorId.GREY,
                        Arrays.asList(new Tab[] {tab4, tab5, tab6}),
                        /* savedTabGroupSyncId= */ null));
        entries.add(new HistoricalEntry(tab7));
        TabGroupId tabGroupId2 = TabGroupId.fromRawToken(new Token(347389L, 47893L));
        entries.add(
                new HistoricalEntry(
                        tabGroupId2,
                        "Group 2",
                        TabGroupColorId.BLUE,
                        Arrays.asList(new Tab[] {tab8, tab9}),
                        /* savedTabGroupSyncId= */ null));
        TabGroupId tabGroupId3 = TabGroupId.fromRawToken(new Token(289L, 7489L));
        entries.add(
                new HistoricalEntry(
                        tabGroupId3,
                        "Group 3",
                        TabGroupColorId.RED,
                        List.of(tab10, tab11),
                        /* savedTabGroupSyncId= */ null));
        @TabRestoreEntryId int entryId = mHistoricalTabSaver.createHistoricalBulkClosure(entries);
        assertEquals(33, entryId);

        List<TabGroupId> tabGroupIds = List.of(tabGroupId1, tabGroupId2, tabGroupId3);
        List<String> groupTitles = List.of("Group 1", "Group 2", "Group 3");
        int[] groupColors =
                new int[] {TabGroupColorId.GREY, TabGroupColorId.BLUE, TabGroupColorId.RED};
        List<TabGroupId> perTabTabGroupIds =
                Arrays.asList(
                        new TabGroupId[] {
                            null,
                            tabGroupId1,
                            tabGroupId1,
                            null,
                            tabGroupId2,
                            tabGroupId3,
                            tabGroupId3
                        });
        List<Tab> tabs = List.of(tab0, tab4, tab6, tab7, tab8, tab10, tab11);

        List<String> savedTabGroupIds = List.of("", "", "");
        byte[] bytes = new byte[0];
        ByteBuffer buf = ByteBuffer.wrap(bytes);
        List<ByteBuffer> buffers = List.of(buf, buf, buf, buf, buf, buf, buf);
        int[] versions = new int[] {-1, -1, -1, -1, -1, -1, -1};
        verify(mHistoricalTabSaverJni)
                .createHistoricalBulkClosure(
                        eq(mTabModel),
                        eq(tabGroupIds),
                        eq(savedTabGroupIds),
                        eq(groupTitles),
                        eq(groupColors),
                        eq(perTabTabGroupIds),
                        eq(tabs),
                        eq(buffers),
                        eq(versions));
    }

    /** Tests a bulk closure passes each group's saved tab group sync ID through to native. */
    @Test
    public void testCreateHistoricalBulk_WithSyncId() {
        stubCreateHistoricalBulkClosure();
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        // Tab.
        Tab tab0 = createMockTab(0);
        // Group with a sync ID; the incognito tab forces the entry to be rebuilt by validation.
        Tab tab1 = createMockTab(1);
        Tab tab2 = createFrozenMockTab(2, mIncognitoProfile);
        Tab tab3 = createMockTab(3);
        // Group without a sync ID.
        Tab tab4 = createMockTab(4);
        Tab tab5 = createMockTab(5);

        String syncId = "1a2b3c4d-5e6f-4a7b-8c9d-0e1f2a3b4c5d";
        List<HistoricalEntry> entries = new ArrayList<>();
        entries.add(new HistoricalEntry(tab0));
        TabGroupId tabGroupId1 = TabGroupId.fromRawToken(new Token(123L, 456L));
        entries.add(
                new HistoricalEntry(
                        tabGroupId1,
                        "Group 1",
                        TabGroupColorId.GREY,
                        List.of(tab1, tab2, tab3),
                        syncId));
        TabGroupId tabGroupId2 = TabGroupId.fromRawToken(new Token(789L, 1011L));
        entries.add(
                new HistoricalEntry(
                        tabGroupId2,
                        "Group 2",
                        TabGroupColorId.BLUE,
                        List.of(tab4, tab5),
                        /* savedTabGroupSyncId= */ null));
        int entryId = mHistoricalTabSaver.createHistoricalBulkClosure(entries);
        assertEquals(33, entryId);

        List<TabGroupId> tabGroupIds = List.of(tabGroupId1, tabGroupId2);
        // One element per group; single tabs do not contribute and a null sync ID maps to "".
        List<String> savedTabGroupIds = List.of(syncId, "");
        List<String> groupTitles = List.of("Group 1", "Group 2");
        int[] groupColors = new int[] {TabGroupColorId.GREY, TabGroupColorId.BLUE};
        List<TabGroupId> perTabTabGroupIds =
                Arrays.asList(
                        new TabGroupId[] {
                            null, tabGroupId1, tabGroupId1, tabGroupId2, tabGroupId2
                        });
        List<Tab> tabs = List.of(tab0, tab1, tab3, tab4, tab5);

        byte[] bytes = new byte[0];
        ByteBuffer buf = ByteBuffer.wrap(bytes);
        List<ByteBuffer> buffers = List.of(buf, buf, buf, buf, buf);
        int[] versions = new int[] {-1, -1, -1, -1, -1};
        verify(mHistoricalTabSaverJni)
                .createHistoricalBulkClosure(
                        eq(mTabModel),
                        eq(tabGroupIds),
                        eq(savedTabGroupIds),
                        eq(groupTitles),
                        eq(groupColors),
                        eq(perTabTabGroupIds),
                        eq(tabs),
                        eq(buffers),
                        eq(versions));
    }

    private void stubCreateHistoricalTab() {
        when(mHistoricalTabSaverJni.createHistoricalTab(any(), anyInt(), any(), anyInt()))
                .thenReturn(11);
    }

    private void stubCreateHistoricalGroup() {
        when(mHistoricalTabSaverJni.createHistoricalGroup(
                        any(), any(), any(), any(), anyInt(), any(), any(), any()))
                .thenReturn(22);
    }

    private void stubCreateHistoricalBulkClosure() {
        when(mHistoricalTabSaverJni.createHistoricalBulkClosure(
                        any(), any(), any(), any(), any(), any(), any(), any(), any()))
                .thenReturn(33);
    }

    private MockTab createMockTab(int id) {
        MockTab tab = new MockTab(id, mProfile);
        WebContents webContents = mock(WebContents.class);
        when(webContents.getLastCommittedUrl()).thenReturn(TEST_URL);
        tab.setWebContentsOverrideForTesting(webContents);
        return tab;
    }

    private MockTab createFrozenMockTab(int id, Profile profile) {
        MockTab tab = new MockTab(id, profile);
        tab.setGurlOverrideForTesting(TEST_URL);
        TabTestUtils.setWebContentsState(tab, WebContentsState.getTempWebContentsState());
        return tab;
    }
}
