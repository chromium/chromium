// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Token;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.app.tabmodel.CustomTabAppTabModel.PersistedAppTabState;
import org.chromium.chrome.browser.customtabs.CustomTabTabPersistencePolicy;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.session_crypto.SessionStateCryptor;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tab.WebContentsState.WebContentsStateMetadata;
import org.chromium.chrome.browser.tab.WebContentsStateJni;
import org.chromium.chrome.browser.tabmodel.EmptyTabModel;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelObserver;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.chrome.browser.tabmodel.TabModelType;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.browser.tabmodel.TabUngrouper;
import org.chromium.chrome.browser.tabmodel.UndoGroupMetadata;
import org.chromium.chrome.browser.tabmodel.undo.UndoClosureSnapshot;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelMetadata;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelSelectorMetadata;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;
import org.chromium.components.split_tabs.SplitTabId;
import org.chromium.components.split_tabs.SplitTabLayout;
import org.chromium.components.split_tabs.SplitTabVisualData;
import org.chromium.components.split_tabs.SplitUpdateType;
import org.chromium.components.tab_groups.TabGroupColorId;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.url.GURL;

import java.io.File;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.Collections;
import java.util.Iterator;
import java.util.List;
import java.util.Set;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link CustomTabAppTabModel}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabAppTabModelUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule public final TemporaryFolder mTempFolder = new TemporaryFolder();

    @Mock private Profile mRegularProfile;
    @Mock private Profile mIncognitoProfile;

    private SessionStateCryptor mSessionStateCryptor;
    private File mStateDir;

    @Before
    public void setUp() throws Exception {
        mStateDir = mTempFolder.newFolder("app_tabs");
        mSessionStateCryptor = new SessionStateCryptor();

        when(mRegularProfile.isOffTheRecord()).thenReturn(false);

        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(
                /* isSignedInAndSyncEnabled= */ false);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(/* enabled= */ false);
        TabTestUtils.mockTabJni();
    }

    static WebContentsState.Natives setUpFrozenTabMocks() {
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(
                /* isSignedInAndSyncEnabled= */ false);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(/* enabled= */ false);
        TabTestUtils.mockTabJni();

        WebContentsState.Natives webContentsStateJni = mock(WebContentsState.Natives.class);
        when(webContentsStateJni.getMetadata(any(), anyInt()))
                .thenAnswer(
                        invocation -> {
                            ByteBuffer buf = ((ByteBuffer) invocation.getArgument(0)).duplicate();
                            byte[] bytes = new byte[buf.remaining()];
                            buf.get(bytes);
                            String payload = new String(bytes, StandardCharsets.UTF_8);
                            String[] parts = payload.split("\\|", 2);
                            if (parts.length == 2) {
                                return new WebContentsStateMetadata(
                                        parts[0],
                                        parts[1],
                                        /* isOffTheRecord= */ false,
                                        /* entryCount= */ 1);
                            }
                            return null;
                        });
        WebContentsStateJni.setInstanceForTesting(webContentsStateJni);
        return webContentsStateJni;
    }

    static MockTab createLiveTab(int id, Profile profile, String url, long timestampMillis) {
        MockTab tab = MockTab.createAndInitialize(id, profile);
        tab.setGurlOverrideForTesting(new GURL(url));
        tab.setTimestampMillis(timestampMillis);
        return tab;
    }

    private static class FakeTabModel extends EmptyTabModel {
        private final Profile mProfile;
        private final boolean mIsOffTheRecord;
        private final List<Tab> mTabs;

        FakeTabModel(Profile profile, boolean isOffTheRecord, List<Tab> tabs) {
            mProfile = profile;
            mIsOffTheRecord = isOffTheRecord;
            mTabs = tabs;
        }

        @Override
        public Profile getProfile() {
            return mProfile;
        }

        @Override
        public boolean isIncognito() {
            return mIsOffTheRecord;
        }

        @Override
        public boolean isOffTheRecord() {
            return mIsOffTheRecord;
        }

        @Override
        public boolean isIncognitoBranded() {
            return mIsOffTheRecord;
        }

        @Override
        public int getCount() {
            return mTabs.size();
        }

        @Override
        public Iterator<Tab> iterator() {
            return mTabs.iterator();
        }

        @Override
        public Tab getTabAt(int index) {
            return mTabs.get(index);
        }
    }

    private static class FakeTabModelSelector extends TabModelSelectorBase {
        private final Profile mRegularProfile;
        private final Profile mIncognitoProfile;

        FakeTabModelSelector(
                Profile regularProfile,
                Profile incognitoProfile,
                List<Tab> regularTabs,
                List<Tab> incognitoTabs) {
            super(
                    incognito -> {
                        throw new UnsupportedOperationException();
                    },
                    /* startIncognito= */ false);
            mRegularProfile = regularProfile;
            mIncognitoProfile = incognitoProfile;
            initialize(
                    new FakeTabModel(regularProfile, /* isOffTheRecord= */ false, regularTabs),
                    new FakeTabModel(incognitoProfile, /* isOffTheRecord= */ true, incognitoTabs));
            markTabStateInitialized();
        }

        @Override
        public Tab openNewTab(
                LoadUrlParams loadUrlParams,
                @TabLaunchType int type,
                Tab parent,
                boolean incognito) {
            throw new UnsupportedOperationException();
        }

        @Override
        public void requestToShowTab(Tab tab, int type) {
            throw new UnsupportedOperationException();
        }

        @Override
        public Profile getProfile(boolean offTheRecord) {
            return offTheRecord ? mIncognitoProfile : mRegularProfile;
        }
    }

    static TabModelSelector createMockSelector(
            Profile regularProfile,
            Profile incognitoProfile,
            List<Tab> regularTabs,
            List<Tab> incognitoTabs) {
        return new FakeTabModelSelector(
                regularProfile, incognitoProfile, regularTabs, incognitoTabs);
    }

    static void writeMetadataFile(File file, int[] regularIds, String[] regularUrls) {
        writeMetadataFile(file, regularIds, regularUrls, new int[0], new String[0]);
    }

    static void writeMetadataFile(
            File file,
            int[] regularIds,
            String[] regularUrls,
            int[] incognitoIds,
            String[] incognitoUrls) {
        TabModelMetadata normalMetadata =
                new TabModelMetadata(regularIds.length == 0 ? TabModel.INVALID_TAB_INDEX : 0);
        for (int i = 0; i < regularIds.length; i++) {
            normalMetadata.ids.add(regularIds[i]);
            normalMetadata.urls.add(regularUrls[i]);
        }
        TabModelMetadata incognitoMetadata =
                new TabModelMetadata(incognitoIds.length == 0 ? TabModel.INVALID_TAB_INDEX : 0);
        for (int i = 0; i < incognitoIds.length; i++) {
            incognitoMetadata.ids.add(incognitoIds[i]);
            incognitoMetadata.urls.add(incognitoUrls[i]);
        }
        TabMetadataFileManager.saveListToFile(
                file, new TabModelSelectorMetadata(normalMetadata, incognitoMetadata));
    }

    static void writeTabStateFile(
            File stateDir, int tabId, String title, String url, long timestampMillis) {
        byte[] payload = (title + "|" + url).getBytes(StandardCharsets.UTF_8);
        ByteBuffer buffer = ByteBuffer.allocateDirect(payload.length);
        buffer.put(payload);
        buffer.rewind();

        TabState state = new TabState();
        state.contentsState =
                new WebContentsState(buffer, WebContentsState.CONTENTS_STATE_CURRENT_VERSION);
        state.timestampMillis = timestampMillis;
        state.url = new GURL(url);

        File file =
                TabStateFileManager.getTabStateFile(
                        stateDir, tabId, /* encrypted= */ false, /* isFlatbuffer= */ false);
        TabStateFileManager.saveStateInternal(
                file, state, /* encrypted= */ false, /* sessionStateCryptor= */ null);
    }

    private CustomTabAppTabModel createModel(List<TabModelSelector> selectors) {
        return createModel(selectors, Tab.INVALID_TAB_ID);
    }

    private CustomTabAppTabModel createModel(List<TabModelSelector> selectors, int activeTabId) {
        AtomicReference<List<PersistedAppTabState>> persistedTabs = new AtomicReference<>();
        PostTask.postTask(
                TaskTraits.USER_BLOCKING_MAY_BLOCK,
                () ->
                        persistedTabs.set(
                                CustomTabAppTabModel.loadPersistedTabsOnBackgroundThread(
                                        mStateDir, mSessionStateCryptor)));
        RobolectricUtil.runAllBackgroundAndUi();
        return CustomTabAppTabModel.create(
                mRegularProfile, selectors, persistedTabs.get(), activeTabId);
    }

    @Test
    public void testAggregatesAndSortsLiveAndPersistedTabsAscending() {
        when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);
        setUpFrozenTabMocks();
        MockTab liveTab1 = createLiveTab(55, mRegularProfile, "https://live1.example.com", 2000L);
        MockTab liveTab2 = createLiveTab(20, mRegularProfile, "https://live2.example.com", 5000L);
        MockTab closingTab =
                createLiveTab(30, mRegularProfile, "https://closing.example.com", 9000L);
        closingTab.setClosing(true);
        MockTab placeholderTab = createLiveTab(35, mRegularProfile, "about:blank", 9200L);
        AppTabsPlaceholder.mark(placeholderTab);
        MockTab incognitoLiveTab =
                createLiveTab(40, mIncognitoProfile, "https://incog.example.com", 9500L);
        MockTab strayOtrTab =
                createLiveTab(41, mIncognitoProfile, "https://stray-otr.example.com", 9600L);

        TabModelSelector selector1 =
                createMockSelector(
                        mRegularProfile,
                        mIncognitoProfile,
                        List.of(liveTab1, closingTab, placeholderTab, strayOtrTab),
                        List.of(incognitoLiveTab));
        TabModelSelector selector2 =
                createMockSelector(
                        mRegularProfile,
                        mIncognitoProfile,
                        List.of(liveTab2),
                        Collections.emptyList());

        // Write tab_state_app with:
        // - Tab 50 (timestamp 4000L)
        // - Tab 60 (timestamp 1000L)
        // - Tab 65 (valid TabState with TIMESTAMP_NOT_SET -> must keep unset sentinel)
        // - Tab 70 (missing TabState file on disk -> fallback lazy tab with TIMESTAMP_NOT_SET)
        // - Tab 99 (incognito entry in metadata -> must be skipped)
        writeTabStateFile(mStateDir, 50, "Saved 50", "https://saved50.example.com/", 4000L);
        writeTabStateFile(mStateDir, 60, "Saved 60", "https://saved60.example.com/", 1000L);
        writeTabStateFile(
                mStateDir,
                65,
                "Saved 65",
                "https://saved65.example.com/",
                TabState.TIMESTAMP_NOT_SET);
        writeMetadataFile(
                new File(mStateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME),
                new int[] {50, 60, 65, 70},
                new String[] {
                    "https://saved50.example.com/",
                    "https://saved60.example.com/",
                    "https://saved65.example.com/",
                    "https://fallback70.example.com/"
                },
                new int[] {99},
                new String[] {"https://incog99.example.com/"});

        CustomTabAppTabModel model = createModel(List.of(selector1, selector2));

        assertEquals(TabModelType.HEADLESS, model.getTabModelType());
        assertSame(mRegularProfile, model.getProfile());
        assertFalse(model.isOffTheRecord());
        assertFalse(model.isIncognitoBranded());
        assertTrue(model.isTabStateInitialized());
        assertEquals(TabList.INVALID_TAB_INDEX, model.index());
        assertEquals(0, model.findFirstNonPinnedTabIndex());
        assertEquals(0, model.getPinnedTabsCount());
        assertNull(model.getCurrentTabSupplier().get());
        assertTrue(model.getForegroundTabsSupplier().get().isEmpty());
        assertEquals(Integer.valueOf(6), model.getTabCountSupplier().get());
        assertEquals(6, model.getCount());

        // Expected ascending order by getId() (creation order, oldest first, newest last,
        // independent of timestampMillis):
        // 0: liveTab2 (id=20, ts=5000L)
        // 1: savedTab50 (id=50, ts=4000L)
        // 2: liveTab1 (id=55, ts=2000L)
        // 3: savedTab60 (id=60, ts=1000L)
        // 4: savedTab65 (id=65, ts=-1L)
        // 5: fallbackTab70 (id=70, ts=-1L)
        assertSame(liveTab2, model.getTabAt(0));

        assertEquals(50, model.getTabAt(1).getId());
        assertEquals("Saved 50", model.getTabAt(1).getTitle());
        assertEquals("https://saved50.example.com/", model.getTabAt(1).getUrl().getSpec());
        assertTrue(model.getTabAt(1).isFrozen());
        assertNull(model.getTabAt(1).getWebContents());
        assertTrue(model.getTabAt(1).isCustomTab());
        assertFalse(model.getTabAt(1).isTabInBrowser());

        assertSame(liveTab1, model.getTabAt(2));

        assertEquals(60, model.getTabAt(3).getId());
        assertEquals("Saved 60", model.getTabAt(3).getTitle());
        assertTrue(model.getTabAt(3).isFrozen());
        assertNull(model.getTabAt(3).getWebContents());
        assertTrue(model.getTabAt(3).isCustomTab());
        assertFalse(model.getTabAt(3).isTabInBrowser());

        assertEquals(65, model.getTabAt(4).getId());
        assertEquals(TabState.TIMESTAMP_NOT_SET, model.getTabAt(4).getTimestampMillis());
        assertTrue(model.getTabAt(4).isFrozen());

        assertEquals(70, model.getTabAt(5).getId());
        assertEquals("https://fallback70.example.com/", model.getTabAt(5).getUrl().getSpec());
        assertEquals("https://fallback70.example.com/", model.getTabAt(5).getTitle());
        assertEquals(TabState.TIMESTAMP_NOT_SET, model.getTabAt(5).getTimestampMillis());
        assertTrue(model.getTabAt(5).isFrozen());
        assertNull(model.getTabAt(5).getWebContents());
        assertTrue(model.getTabAt(5).isCustomTab());
        assertFalse(model.getTabAt(5).isTabInBrowser());

        // Skipped tabs are not present.
        assertNull(model.getTabById(30));
        assertNull(model.getTabById(35));
        assertNull(model.getTabById(40));
        assertNull(model.getTabById(41));
        assertNull(model.getTabById(99));

        // Lookup & index helpers match sorted order.
        assertSame(liveTab2, model.getTabById(20));
        assertEquals(0, model.indexOf(liveTab2));
        assertEquals(2, model.indexOf(liveTab1));
        assertEquals(List.of(liveTab1), model.getRelatedTabList(55));
        assertTrue(model.getRelatedTabList(999).isEmpty());

        model.destroy();
    }

    @Test
    public void testActiveTabIdExposesCurrentTabAndIndex() {
        MockTab liveTab1 = createLiveTab(10, mRegularProfile, "https://live10.example.com/", 1L);
        MockTab liveTab2 = createLiveTab(20, mRegularProfile, "https://live20.example.com/", 2L);
        MockTab placeholderTab = createLiveTab(30, mRegularProfile, "about:blank", 3L);
        AppTabsPlaceholder.mark(placeholderTab);
        MockTab closingTab = createLiveTab(40, mRegularProfile, "https://closing.example.com/", 4L);
        closingTab.setClosing(true);
        MockTab destroyedTab =
                createLiveTab(50, mRegularProfile, "https://destroyed.example.com/", 5L);
        destroyedTab.destroy();
        TabModelSelector selector =
                createMockSelector(
                        mRegularProfile,
                        mIncognitoProfile,
                        List.of(liveTab2, placeholderTab, closingTab, destroyedTab, liveTab1),
                        Collections.emptyList());

        CustomTabAppTabModel model = createModel(List.of(selector), /* activeTabId= */ 20);
        assertSame(liveTab2, model.getCurrentTabSupplier().get());
        assertEquals(1, model.index());
        assertSame(liveTab2, TabModelUtils.getCurrentTab(model));
        assertEquals(List.of(liveTab2), model.getForegroundTabsSupplier().get());
        model.destroy();
        assertNull(model.getCurrentTabSupplier().get());
        assertEquals(TabList.INVALID_TAB_INDEX, model.index());
        assertTrue(model.getForegroundTabsSupplier().get().isEmpty());

        // An unknown ID or the ID of a skipped placeholder, closing, or destroyed tab leaves no
        // current tab.
        for (int activeTabId : new int[] {Tab.INVALID_TAB_ID, 999, 30, 40, 50}) {
            CustomTabAppTabModel noActiveModel = createModel(List.of(selector), activeTabId);
            assertNull(noActiveModel.getCurrentTabSupplier().get());
            assertEquals(TabList.INVALID_TAB_INDEX, noActiveModel.index());
            assertTrue(noActiveModel.getForegroundTabsSupplier().get().isEmpty());
            noActiveModel.destroy();
        }
    }

    @Test
    public void testActiveFrozenTabIsClearedBeforeTabCountObserversOnDestroy() {
        setUpFrozenTabMocks();
        MockTab liveTab = createLiveTab(10, mRegularProfile, "https://live10.example.com/", 1L);
        TabModelSelector selector =
                createMockSelector(
                        mRegularProfile,
                        mIncognitoProfile,
                        List.of(liveTab),
                        Collections.emptyList());
        writeTabStateFile(mStateDir, 60, "Saved 60", "https://saved60.example.com/", 1000L);
        writeMetadataFile(
                new File(mStateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME),
                new int[] {60},
                new String[] {"https://saved60.example.com/"});

        CustomTabAppTabModel model = createModel(List.of(selector), /* activeTabId= */ 60);
        Tab frozenTab60 = model.getTabById(60);
        assertTrue(frozenTab60.isFrozen());
        assertSame(frozenTab60, model.getCurrentTabSupplier().get());
        assertEquals(1, model.index());
        assertEquals(List.of(frozenTab60), model.getForegroundTabsSupplier().get());

        // When the tab count reaches 0, the current tab must already be cleared and the owned
        // frozen tab must not have been destroyed yet.
        AtomicReference<Boolean> checkedOnCountZero = new AtomicReference<>(false);
        model.getTabCountSupplier()
                .addSyncObserver(
                        count -> {
                            if (count != 0) return;
                            assertNull(model.getCurrentTabSupplier().get());
                            assertEquals(TabList.INVALID_TAB_INDEX, model.index());
                            assertTrue(model.getForegroundTabsSupplier().get().isEmpty());
                            assertFalse(frozenTab60.isDestroyed());
                            checkedOnCountZero.set(true);
                        });
        AtomicReference<Boolean> currentTabClearedFirst = new AtomicReference<>(false);
        model.getCurrentTabSupplier()
                .addSyncObserver(
                        tab -> {
                            if (tab != null) return;
                            assertEquals(Integer.valueOf(2), model.getTabCountSupplier().get());
                            currentTabClearedFirst.set(true);
                        });

        model.destroy();

        assertTrue(checkedOnCountZero.get());
        assertTrue(currentTabClearedFirst.get());
        assertTrue(frozenTab60.isDestroyed());
        assertFalse(liveTab.isDestroyed());
    }

    @Test
    public void testDestroyDestroysOnlyOwnedFrozenTabsAndClearsModel() {
        setUpFrozenTabMocks();
        MockTab liveTab = createLiveTab(10, mRegularProfile, "https://live.example.com", 2000L);
        TabModelSelector selector =
                createMockSelector(
                        mRegularProfile,
                        mIncognitoProfile,
                        List.of(liveTab),
                        Collections.emptyList());

        writeTabStateFile(mStateDir, 50, "Saved 50", "https://saved50.example.com/", 4000L);
        writeMetadataFile(
                new File(mStateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME),
                new int[] {50, 70},
                new String[] {"https://saved50.example.com/", "https://fallback70.example.com/"});

        CustomTabAppTabModel model = createModel(List.of(selector));
        Tab ownedTab50 = model.getTabById(50);
        Tab ownedTab70 = model.getTabById(70);

        model.destroy();

        assertTrue(model.isDestroyed());
        assertFalse(model.isTabStateInitialized());
        assertEquals(0, model.getCount());
        assertEquals(Integer.valueOf(0), model.getTabCountSupplier().get());
        assertNull(model.getTabAt(0));
        assertNull(model.getTabById(10));
        assertNull(model.getTabById(50));
        assertFalse(model.iterator().hasNext());
        assertTrue(model.getRepresentativeTabList().isEmpty());
        assertTrue(ownedTab50.isDestroyed());
        assertTrue(ownedTab70.isDestroyed());
        assertFalse(liveTab.isDestroyed());
    }

    @Test
    public void testSkipsPersistedTabOverlappingLiveTabId() {
        setUpFrozenTabMocks();
        MockTab liveTab = createLiveTab(10, mRegularProfile, "https://live10.example.com/", 2000L);
        TabModelSelector selector =
                createMockSelector(
                        mRegularProfile,
                        mIncognitoProfile,
                        List.of(liveTab),
                        Collections.emptyList());

        writeTabStateFile(mStateDir, 10, "Stale 10", "https://stale10.example.com/", 9000L);
        writeTabStateFile(mStateDir, 50, "Saved 50", "https://saved50.example.com/", 4000L);
        writeMetadataFile(
                new File(mStateDir, CustomTabTabPersistencePolicy.APP_METADATA_FILE_NAME),
                new int[] {10, 50},
                new String[] {"https://stale10.example.com/", "https://saved50.example.com/"});

        CustomTabAppTabModel model = createModel(List.of(selector));

        assertEquals(2, model.getCount());
        assertSame(liveTab, model.getTabAt(0));
        assertEquals(50, model.getTabAt(1).getId());
        assertSame(liveTab, model.getTabById(10));
        assertEquals(0, model.indexOf(liveTab));

        Tab ownedTab50 = model.getTabById(50);
        model.destroy();
        assertTrue(ownedTab50.isDestroyed());
        assertFalse(liveTab.isDestroyed());
    }

    @Test
    public void testImmutabilityThrowsOnTabMutatingOperations() {
        MockTab liveTab = createLiveTab(10, mRegularProfile, "https://live.example.com", 1000L);
        TabModelSelector selector =
                createMockSelector(
                        mRegularProfile,
                        mIncognitoProfile,
                        List.of(liveTab),
                        Collections.emptyList());

        CustomTabAppTabModel model = createModel(List.of(selector));

        // Observer registration/removal is a safe no-op for read-only UI consumers.
        TabModelObserver observer = new TabModelObserver() {};
        model.addObserver(observer);
        model.removeObserver(observer);

        // Iterator is unmodifiable.
        Iterator<Tab> iterator = model.iterator();
        assertTrue(iterator.hasNext());
        assertSame(liveTab, iterator.next());
        assertThrows(UnsupportedOperationException.class, iterator::remove);

        MockTab extraTab = createLiveTab(11, mRegularProfile, "https://extra.example.com", 2000L);
        TabRemover tabRemover = model.getTabRemover();
        TabClosureParams closeAllParams = TabClosureParams.closeAllTabs().build();
        List<Tab> singleTabList = List.of(liveTab);
        Set<Integer> singleTabIdSet = Set.of(10);
        UndoClosureSnapshot undoSnapshot =
                UndoClosureSnapshot.forTabModel(
                        Collections.emptyList(),
                        Collections.emptyMap(),
                        /* isTabGroupSyncEnabled= */ false,
                        /* isAllTabs= */ false,
                        TabRestoreEntryId.INVALID_TAB_RESTORE_ENTRY_ID,
                        TabClosingSource.UNKNOWN,
                        /* undoCallback= */ null);

        assertThrows(
                UnsupportedOperationException.class,
                () ->
                        model.addTab(
                                extraTab,
                                0,
                                TabLaunchType.FROM_LINK,
                                TabCreationState.LIVE_IN_FOREGROUND));
        assertThrows(UnsupportedOperationException.class, () -> model.moveTab(10, 0));
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.setIndex(0, TabSelectionType.FROM_USER));
        assertThrows(UnsupportedOperationException.class, () -> model.pinTab(10, false));
        assertThrows(UnsupportedOperationException.class, () -> model.unpinTab(10));
        assertThrows(UnsupportedOperationException.class, () -> model.duplicateTab(liveTab));
        assertThrows(UnsupportedOperationException.class, model::getTabCreator);
        assertThrows(
                UnsupportedOperationException.class,
                () -> tabRemover.closeTabs(closeAllParams, false));
        assertThrows(
                UnsupportedOperationException.class,
                () -> tabRemover.prepareCloseTabs(closeAllParams, false, null, params -> {}));
        assertThrows(
                UnsupportedOperationException.class,
                () -> tabRemover.forceCloseTabs(closeAllParams));
        assertThrows(
                UnsupportedOperationException.class, () -> tabRemover.removeTab(liveTab, false));
        assertThrows(UnsupportedOperationException.class, model::commitAllTabClosures);
        assertThrows(UnsupportedOperationException.class, () -> model.commitTabClosure(10));
        assertThrows(UnsupportedOperationException.class, () -> model.cancelTabClosure(10));
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.restoreClosedTabsForUndo(undoSnapshot, false, null));
        assertThrows(UnsupportedOperationException.class, model::openMostRecentlyClosedEntry);
        assertThrows(UnsupportedOperationException.class, model::broadcastSessionRestoreComplete);
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.setTabsMultiSelected(singleTabIdSet, true));
        assertThrows(UnsupportedOperationException.class, () -> model.clearMultiSelection(false));
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.setMuteSetting(singleTabList, true));

        model.destroy();
    }

    @Test
    public void testImmutabilityThrowsOnTabGroupAndSplitOperations() {
        MockTab liveTab = createLiveTab(10, mRegularProfile, "https://live.example.com", 1000L);
        TabModelSelector selector =
                createMockSelector(
                        mRegularProfile,
                        mIncognitoProfile,
                        List.of(liveTab),
                        Collections.emptyList());

        CustomTabAppTabModel model = createModel(List.of(selector));

        TabUngrouper tabUngrouper = model.getTabUngrouper();
        List<Tab> singleTabList = List.of(liveTab);
        TabGroupId groupId = TabGroupId.generateNew();
        UndoGroupMetadata undoGroupMetadata = mock(UndoGroupMetadata.class);
        SplitTabId splitTabId = SplitTabId.fromRawToken(new Token(3L, 4L));
        SplitTabVisualData splitVisualData =
                new SplitTabVisualData(
                        SplitTabLayout.SIDE_BY_SIDE, SplitTabVisualData.DEFAULT_SPLIT_RATIO);

        assertThrows(
                UnsupportedOperationException.class,
                () -> tabUngrouper.ungroupTabs(singleTabList, true, false));
        assertThrows(
                UnsupportedOperationException.class,
                () -> tabUngrouper.ungroupTabGroup(groupId, true, false));
        assertThrows(
                UnsupportedOperationException.class, () -> model.createSingleTabGroup(liveTab));
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.createTabGroupForTabGroupSync(singleTabList, groupId));
        assertThrows(UnsupportedOperationException.class, () -> model.moveGroupToIndex(groupId, 0));
        assertThrows(
                UnsupportedOperationException.class,
                () ->
                        model.mergeListOfTabsToGroup(
                                singleTabList,
                                liveTab,
                                null,
                                TabGroupMergeNotificationType.DONT_NOTIFY));
        assertThrows(
                UnsupportedOperationException.class,
                () ->
                        model.mergeListOfTabsToExistingGroup(
                                singleTabList,
                                groupId,
                                null,
                                TabGroupMergeNotificationType.DONT_NOTIFY));
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.performUndoGroupOperation(undoGroupMetadata));
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.undoGroupOperationExpired(undoGroupMetadata));
        assertThrows(
                UnsupportedOperationException.class, () -> model.setTabGroupTitle(groupId, "G"));
        assertThrows(UnsupportedOperationException.class, () -> model.deleteTabGroupTitle(groupId));
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.setTabGroupColor(groupId, TabGroupColorId.BLUE));
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.setTabGroupCollapsed(groupId, true, false));
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.createSplit(singleTabList, splitVisualData));
        assertThrows(UnsupportedOperationException.class, () -> model.unsplit(splitTabId));
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.updateTabInSplit(liveTab, liveTab, SplitUpdateType.REPLACE));
        assertThrows(UnsupportedOperationException.class, () -> model.reverseSplit(splitTabId));
        assertThrows(
                UnsupportedOperationException.class,
                () -> model.setSplitTabVisualData(splitTabId, splitVisualData));

        model.destroy();
    }
}
