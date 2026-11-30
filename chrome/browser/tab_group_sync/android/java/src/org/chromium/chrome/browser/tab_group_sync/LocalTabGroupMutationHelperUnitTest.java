// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_group_sync;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyList;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Token;
import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.MockTab;
import org.chromium.chrome.browser.tab.ScopedStorageBatch;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabStateStorageService;
import org.chromium.chrome.browser.tab.TabStateStorageServiceFactory;
import org.chromium.chrome.browser.tab_group_sync.TabGroupSyncControllerImpl.TabCreationDelegate;
import org.chromium.chrome.browser.tabmodel.TabGroupMergeNotificationType;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.components.tab_group_sync.ClosingSource;
import org.chromium.components.tab_group_sync.EventDetails;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.OpeningSource;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for the {@link LocalTabGroupMutationHelper}. */
@RunWith(BaseRobolectricTestRunner.class)
public class LocalTabGroupMutationHelperUnitTest {
    private static final Token TOKEN_1 = new Token(2, 3);
    private static final Token TOKEN_2 = new Token(4, 4);
    private static final int TAB_ID_1 = 1;
    private static final int TAB_ID_2 = 2;
    private static final LocalTabGroupId LOCAL_TAB_GROUP_ID_1 =
            new LocalTabGroupId(TabGroupId.fromRawToken(TOKEN_1));
    private static final String TAB_TITLE_1 = "Tab Title 1";
    private static final GURL TAB_URL_1 = new GURL("https://url1.com");
    private static final GURL TAB_URL_2 = new GURL("https://url2.com");
    private static final GURL UNSYNCABLE_URL_1 = new GURL("chrome://flags");
    private static final String COLLABORATION_ID = "collab_id";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private Profile mProfile;
    @Mock private TabRemover mTabRemover;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupSyncUtilsJni mTabGroupSyncUtilsJni;
    @Mock private TabStateStorageService mStorageService;
    @Mock private ScopedStorageBatch mStorageBatch;

    @Captor private ArgumentCaptor<EventDetails> mEventDetailsCaptor;

    private MockTabModel mTabModel;
    private LocalTabGroupMutationHelper mLocalMutationHelper;
    private TestTabCreationDelegate mTabCreationDelegate;
    private Tab mTab1;
    private Tab mTab2;

    @Before
    public void setUp() {
        TabGroupSyncUtilsJni.setInstanceForTesting(mTabGroupSyncUtilsJni);
        when(mStorageService.createBatch()).thenReturn(mStorageBatch);
        TabStateStorageServiceFactory.setForTesting(mStorageService);
        mTabModel = spy(new MockTabModel(mProfile, null));
        mTabModel.setTabRemoverForTesting(mTabRemover);
        mTabCreationDelegate = spy(new TestTabCreationDelegate());
        mLocalMutationHelper =
                new LocalTabGroupMutationHelper(
                        mTabModel, mTabGroupSyncService, mTabCreationDelegate);

        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(TOKEN_1))).thenReturn(true);

        doNothing().when(mTabGroupSyncService).recordTabGroupEvent(mEventDetailsCaptor.capture());

        mTab1 = prepareTab(TAB_ID_1, TOKEN_1);
        mTab2 = prepareTab(TAB_ID_2, TOKEN_2);
        when(mTab1.getUrl()).thenReturn(TAB_URL_1);
        when(mTab1.getTitle()).thenReturn(TAB_TITLE_1);
        when(mTab2.getUrl()).thenReturn(TAB_URL_2);
    }

    private void addOneTab() {
        List<Tab> tabs = new ArrayList<>();
        tabs.add(mTab1);
        when(mTab1.getTabGroupId()).thenReturn(TOKEN_1);
        when(mTabModel.getTabsInGroup(eq(TabGroupId.fromOptionalToken(TOKEN_1)))).thenReturn(tabs);
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(TOKEN_1))).thenReturn(true);
    }

    private Tab prepareTab(int tabId, Token tabGroupId) {
        Tab tab = mock(Tab.class);
        when(tab.getId()).thenReturn(tabId);
        when(tab.getTabGroupId()).thenReturn(tabGroupId);
        when(mTabModel.getTabById(tabId)).thenReturn(tab);
        return tab;
    }

    private SavedTabGroup createOneSavedTabGroup(
            LocalTabGroupId localTabGroupId, Integer[] tabIds) {
        SavedTabGroup savedTabGroup = TabGroupSyncTestUtils.createSavedTabGroup();
        savedTabGroup.localId = localTabGroupId;
        for (int i = 0; i < tabIds.length; i++) {
            savedTabGroup.savedTabs.get(i).localId = tabIds[i];
        }

        // The final group should match tabIds.
        savedTabGroup.savedTabs.subList(tabIds.length, savedTabGroup.savedTabs.size()).clear();
        assertEquals(savedTabGroup.savedTabs.size(), tabIds.length);
        return savedTabGroup;
    }

    @Test
    public void testCreateNewTabGroup() {
        SavedTabGroup savedTabGroup = createOneSavedTabGroup(null, new Integer[] {null, null});
        mLocalMutationHelper.createNewTabGroup(savedTabGroup, OpeningSource.AUTO_OPENED_FROM_SYNC);

        // Verify calls to create local tab group, and update ID mappings for group and tabs.
        verify(mTabModel)
                .mergeListOfTabsToGroup(
                        anyList(), any(), eq(TabGroupMergeNotificationType.DONT_NOTIFY));
        verify(mTabModel).setTabGroupColor(any(), anyInt());
        verify(mTabModel).setTabGroupTitle(any(), any());
        verify(mTabModel).setTabGroupCollapsed(any(), eq(true));
        verify(mTabGroupSyncService)
                .updateLocalTabGroupMapping(any(), any(), eq(OpeningSource.AUTO_OPENED_FROM_SYNC));
        verify(mTabGroupSyncService, times(2)).updateLocalTabId(any(), any(), anyInt());
        verify(mTabGroupSyncService).updateArchivalStatus(savedTabGroup.syncId, false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
    public void testCreateNewTabGroup_batchesStorageUpdates() {
        SavedTabGroup savedTabGroup = createOneSavedTabGroup(null, new Integer[] {null, null});
        mLocalMutationHelper.createNewTabGroup(savedTabGroup, OpeningSource.AUTO_OPENED_FROM_SYNC);

        InOrder inOrder = inOrder(mStorageService, mTabModel, mStorageBatch);
        inOrder.verify(mStorageService).createBatch();
        inOrder.verify(mTabModel).mergeListOfTabsToGroup(any(), any(), anyInt());
        inOrder.verify(mStorageBatch).close();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
    public void testCreateNewTabGroup_nullProfile() {
        doReturn(null).when(mTabModel).getProfile();
        SavedTabGroup savedTabGroup = createOneSavedTabGroup(null, new Integer[] {null, null});
        mLocalMutationHelper.createNewTabGroup(savedTabGroup, OpeningSource.AUTO_OPENED_FROM_SYNC);

        verify(mStorageService, never()).createBatch();
        verify(mStorageBatch, never()).close();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TAB_STORAGE_SQLITE_PROTOTYPE)
    public void testReconcileGroup_batchesStorageUpdates() {
        addOneTab();
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {null, null});
        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        InOrder inOrder = inOrder(mStorageService, mTabModel, mStorageBatch);
        inOrder.verify(mStorageService).createBatch();
        inOrder.verify(mTabModel).mergeListOfTabsToGroup(any(), any(), anyInt());
        inOrder.verify(mStorageBatch).close();
    }

    @Test
    public void testCreateNewTabGroup_SingleTab() {
        SavedTabGroup savedTabGroup = createOneSavedTabGroup(null, new Integer[] {null});
        mLocalMutationHelper.createNewTabGroup(savedTabGroup, OpeningSource.OPENED_FROM_REVISIT_UI);

        // Verify calls to create local tab group, and update ID mappings for group and tabs.
        verify(mTabModel).createSingleTabGroup(any());
        verify(mTabModel).setTabGroupColor(any(), anyInt());
        verify(mTabModel).setTabGroupTitle(any(), any());
        verify(mTabGroupSyncService)
                .updateLocalTabGroupMapping(any(), any(), eq(OpeningSource.OPENED_FROM_REVISIT_UI));
        verify(mTabGroupSyncService, times(1)).updateLocalTabId(any(), any(), anyInt());
        verify(mTabGroupSyncService).updateArchivalStatus(savedTabGroup.syncId, false);
    }

    @Test
    public void testCreateNewTabGroup_UnsavableUrl() {
        SavedTabGroup savedTabGroup = createOneSavedTabGroup(null, new Integer[] {null});
        SavedTabGroupTab savedTab = savedTabGroup.savedTabs.get(0);
        savedTab.url = UNSYNCABLE_URL_1;

        mLocalMutationHelper.createNewTabGroup(savedTabGroup, OpeningSource.AUTO_OPENED_FROM_SYNC);

        verify(mTabCreationDelegate)
                .createBackgroundTab(
                        eq(TabGroupSyncUtils.UNSAVEABLE_URL_OVERRIDE),
                        eq(TabGroupSyncUtils.UNSAVEABLE_TAB_TITLE),
                        any(),
                        anyInt());
    }

    @Test
    public void testUpdateTabGroupUpdatesVisuals() {
        addOneTab();
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {null, null});
        savedTabGroup.title = "Updated group";
        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        verify(mTabModel)
                .setTabGroupTitle(eq(TabGroupId.fromRawToken(TOKEN_1)), eq(savedTabGroup.title));
        verify(mTabModel).setTabGroupColor(eq(TabGroupId.fromRawToken(TOKEN_1)), anyInt());
    }

    @Test
    public void testUpdateTabGroup_CloseLocalTabsThatDoNotExistInSync() {
        // One local group with one tab syncing.
        addOneTab();

        // One saved group with two tabs: both with no local mapping.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {null, null});
        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        verify(mTabRemover)
                .forceCloseTabs(
                        argThat(
                                params ->
                                        params.tabs.size() == 1 && params.saveToTabRestoreService));
    }

    @Test
    public void testUpdateTabGroup_AddTabsFromSync() {
        // One local group with one tab syncing.
        addOneTab();
        when(mTabModel.getTabGroupCollapsed(TabGroupId.fromRawToken(TOKEN_1))).thenReturn(true);

        // One saved group with two tabs: both with no local mapping.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {null, null});
        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        // Collapsed must be re-set after the merge.
        InOrder inOrder = inOrder(mTabModel, mTabGroupSyncService, mTabRemover);
        verify(mTabCreationDelegate, times(2))
                .createBackgroundTab(any(), anyString(), any(), anyInt());
        inOrder.verify(mTabModel, times(2))
                .mergeListOfTabsToGroup(
                        anyList(),
                        argThat(tab -> tab.getId() == TAB_ID_1),
                        eq(TabGroupMergeNotificationType.DONT_NOTIFY));
        verify(mTabGroupSyncService, times(1))
                .updateLocalTabId(eq(LOCAL_TAB_GROUP_ID_1), any(), eq(TAB_ID_1));
        inOrder.verify(mTabRemover).forceCloseTabs(argThat(params -> params.tabs.size() == 1));
        inOrder.verify(mTabModel).setTabGroupCollapsed(TabGroupId.fromRawToken(TOKEN_1), true);
    }

    @Test
    public void testUpdateTabGroup_AddTabFromSync_UnsavableUrl() {
        // One local group with one tab syncing.
        addOneTab();

        // One saved group with two tabs: one mapped, one new with unsavable URL.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {TAB_ID_1, null});
        SavedTabGroupTab savedTab = savedTabGroup.savedTabs.get(1);
        savedTab.url = UNSYNCABLE_URL_1;

        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        verify(mTabCreationDelegate)
                .createBackgroundTab(
                        eq(TabGroupSyncUtils.UNSAVEABLE_URL_OVERRIDE),
                        eq(TabGroupSyncUtils.UNSAVEABLE_TAB_TITLE),
                        any(),
                        anyInt());
    }

    @Test
    public void testUpdateTabGroup_UpdateExistingTab_Navigate() {
        // One local group with one tab syncing.
        addOneTab();

        // One saved group with one tabs mapped to the local tab.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {TAB_ID_1});
        SavedTabGroupTab savedTab = savedTabGroup.savedTabs.get(0);
        savedTab.url = TAB_URL_2;
        savedTab.title = TAB_TITLE_1;

        when(mTabGroupSyncUtilsJni.isUrlInTabRedirectChain(
                        any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), eq(TAB_URL_2)))
                .thenReturn(false);
        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        verify(mTabCreationDelegate, never())
                .createBackgroundTab(any(), anyString(), any(), anyInt());
        verify(mTabModel, never()).mergeListOfTabsToGroup(anyList(), any(), anyInt());
        verify(mTabGroupSyncService, never()).updateLocalTabId(any(), any(), anyInt());
        verify(mTabRemover, never()).forceCloseTabs(any());
        verify(mTabCreationDelegate, times(1))
                .navigateToUrl(any(), eq(TAB_URL_2), eq(TAB_TITLE_1), eq(false));
    }

    @Test
    public void testUpdateTabGroup_UpdateExistingTab_SkipNavigateSuppressed() {
        // One local group with one tab syncing.
        addOneTab();
        UserDataHost userDataHost = new UserDataHost();
        when(mTab1.getUserDataHost()).thenReturn(userDataHost);
        TabGroupSyncPendingReconciliation.suppress(mTab1, Tab.INVALID_TAB_ID);

        // One saved group with one tab mapped to the local tab.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {TAB_ID_1});
        SavedTabGroupTab savedTab = savedTabGroup.savedTabs.get(0);
        savedTab.url = TAB_URL_2;
        savedTab.title = TAB_TITLE_1;

        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        verify(mTabGroupSyncService)
                .updateTab(eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), any(), any(), eq(0));
        assertFalse(TabGroupSyncPendingReconciliation.isSuppressed(mTab1));
        verify(mTabCreationDelegate, never())
                .navigateToUrl(any(), any(), anyString(), anyBoolean());
    }

    @Test
    public void testUpdateTabGroup_SuppressedReplacedTab_ReconcilesIdAndSyncsRestingUrl() {
        int replacedPlaceholderId = TAB_ID_1;
        int restoredTabId = TAB_ID_2;
        when(mTab2.getTabGroupId()).thenReturn(TOKEN_1);
        when(mTab2.getUrl()).thenReturn(TAB_URL_2);
        when(mTab2.getTitle()).thenReturn("Restored Tab Title");
        UserDataHost userDataHost = new UserDataHost();
        when(mTab2.getUserDataHost()).thenReturn(userDataHost);
        TabGroupSyncPendingReconciliation.suppress(mTab2, replacedPlaceholderId);
        assertTrue(TabGroupSyncPendingReconciliation.isSuppressed(mTab2));

        // Group in TabModel has only the restored tab (placeholder was already replaced).
        List<Tab> tabs = new ArrayList<>();
        tabs.add(mTab2);
        when(mTabModel.getTabsInGroup(eq(TabGroupId.fromOptionalToken(TOKEN_1)))).thenReturn(tabs);
        when(mTabModel.containsTabGroup(TabGroupId.fromOptionalToken(TOKEN_1))).thenReturn(true);

        // SavedTabGroup from sync still refers to the old placeholder tab ID.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {replacedPlaceholderId});
        SavedTabGroupTab savedTab = savedTabGroup.savedTabs.get(0);
        savedTab.url = TAB_URL_1;
        savedTab.title = TAB_TITLE_1;

        // Perform reconcile.
        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        // 1. savedTab.localId is updated upfront to localTab.getId().
        assertEquals(Integer.valueOf(restoredTabId), savedTab.localId);
        assertEquals(TAB_URL_2, savedTab.url);
        assertEquals("Restored Tab Title", savedTab.title);

        // 2. The tab is NOT closed by findLocalTabsNotInSyncPostStartup.
        verify(mTabRemover, never()).forceCloseTabs(any());

        // 3. updateLocalTabId is called with the new local ID.
        verify(mTabGroupSyncService)
                .updateLocalTabId(eq(LOCAL_TAB_GROUP_ID_1), eq(savedTab.syncId), eq(restoredTabId));

        // 4. updateTab is called with the local tab's URL and title.
        verify(mTabGroupSyncService)
                .updateTab(
                        eq(LOCAL_TAB_GROUP_ID_1),
                        eq(restoredTabId),
                        eq("Restored Tab Title"),
                        eq(TAB_URL_2),
                        eq(0));

        // 5. TabGroupSyncPendingReconciliation.clear clears suppression.
        assertFalse(TabGroupSyncPendingReconciliation.isSuppressed(mTab2));

        // 6. maybeNavigateToUrl is NOT invoked (sync does not clobber URL).
        verify(mTabCreationDelegate, never())
                .navigateToUrl(any(), any(), anyString(), anyBoolean());
    }

    @Test
    public void testUpdateTabGroup_UpdateExistingTab_SkipNavigateSameUrl() {
        // One local group with one tab syncing.
        addOneTab();

        // One saved group with one tabs mapped to the local tab. It has same URl as existing.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {TAB_ID_1});
        SavedTabGroupTab savedTab = savedTabGroup.savedTabs.get(0);
        savedTab.url = TAB_URL_1;

        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        verify(mTabCreationDelegate, never())
                .createBackgroundTab(any(), anyString(), any(), anyInt());
        verify(mTabCreationDelegate, never())
                .navigateToUrl(any(), any(), anyString(), anyBoolean());
    }

    @Test
    public void testUpdateTabGroup_UpdateExistingTab_SkipNavigateUrlInTabRedirectChain() {
        // One local group with one tab syncing.
        addOneTab();

        // One saved group with one tabs mapped to the local tab. The URL is in the current
        // tab's redirect chain.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {TAB_ID_1});
        SavedTabGroupTab savedTab = savedTabGroup.savedTabs.get(0);
        savedTab.url = TAB_URL_2;
        savedTab.title = TAB_TITLE_1;

        when(mTabGroupSyncUtilsJni.isUrlInTabRedirectChain(
                        any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), eq(TAB_URL_2)))
                .thenReturn(true);
        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        verify(mTabCreationDelegate, never())
                .createBackgroundTab(any(), anyString(), any(), anyInt());
        verify(mTabModel, never()).mergeListOfTabsToGroup(anyList(), any(), anyInt());
        verify(mTabGroupSyncService, never()).updateLocalTabId(any(), any(), anyInt());
        verify(mTabRemover, never()).closeTabs(any(), anyBoolean());
        verify(mTabCreationDelegate, never())
                .navigateToUrl(any(), any(), anyString(), anyBoolean());
    }

    @Test
    public void testUpdateTabGroup_UpdateExistingTab_NonSavableUrlIsIgnored() {
        // One local group with one tab syncing.
        addOneTab();

        // One saved group with one tabs mapped to the local tab.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {TAB_ID_1});
        SavedTabGroupTab savedTab = savedTabGroup.savedTabs.get(0);
        savedTab.url = UNSYNCABLE_URL_1;

        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        verify(mTabCreationDelegate, never())
                .navigateToUrl(any(), any(), anyString(), anyBoolean());
    }

    @Test
    public void testUpdateTabGroup_UpdateExistingTab_UnsyncableUrlAreNotClobberedWithNTPUrl() {
        // One local group with one tab syncing.
        addOneTab();
        when(mTab1.getUrl()).thenReturn(UNSYNCABLE_URL_1);

        // One saved group with one tabs mapped to the local tab.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {TAB_ID_1});
        SavedTabGroupTab savedTab = savedTabGroup.savedTabs.get(0);
        savedTab.url = TabGroupSyncUtils.UNSAVEABLE_URL_OVERRIDE;

        mLocalMutationHelper.updateTabGroup(savedTabGroup);
        verify(mTabCreationDelegate, never())
                .navigateToUrl(any(), any(), anyString(), anyBoolean());
    }

    @Test
    public void
            testUpdateTabGroup_UpdateExistingTab_UnsyncableUrlAreOverwrittenWithValidNonNTPUrl() {
        // One local group with one tab syncing.
        addOneTab();
        when(mTab1.getUrl()).thenReturn(UNSYNCABLE_URL_1);

        // One saved group with one tabs mapped to the local tab.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {TAB_ID_1});
        SavedTabGroupTab savedTab = savedTabGroup.savedTabs.get(0);
        savedTab.url = TAB_URL_2;

        mLocalMutationHelper.updateTabGroup(savedTabGroup);
        verify(mTabCreationDelegate, times(1))
                .navigateToUrl(any(), eq(TAB_URL_2), anyString(), eq(false));
    }

    @Test
    public void testUpdateTabGroup_UpdateExistingTabInWrongGroup() {
        // One local group with one tab syncing.
        addOneTab();
        // One saved group with one tabs mapped to the tab but in wrong group.
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {TAB_ID_1});
        when(mTab1.getTabGroupId()).thenReturn(TOKEN_2);
        mLocalMutationHelper.updateTabGroup(savedTabGroup);

        verify(mTabCreationDelegate, times(1))
                .createBackgroundTab(any(), anyString(), any(), anyInt());
        verify(mTabModel, times(1)).mergeListOfTabsToGroup(anyList(), any(), anyInt());
        verify(mTabGroupSyncService, times(1))
                .updateLocalTabId(eq(LOCAL_TAB_GROUP_ID_1), any(), eq(TAB_ID_1));
    }

    @Test
    public void testCloseTabGroup() {
        addOneTab();
        mLocalMutationHelper.closeTabGroup(LOCAL_TAB_GROUP_ID_1, ClosingSource.CLOSED_BY_USER);
        verify(mTabRemover).forceCloseTabs(argThat(params -> params.saveToTabRestoreService));
        verify(mTabGroupSyncService)
                .removeLocalTabGroupMapping(
                        eq(LOCAL_TAB_GROUP_ID_1), eq(ClosingSource.CLOSED_BY_USER));
    }

    @Test
    public void testCloseTabGroup_Collaboration() {
        addOneTab();
        SavedTabGroup savedTabGroup =
                createOneSavedTabGroup(LOCAL_TAB_GROUP_ID_1, new Integer[] {TAB_ID_1});
        savedTabGroup.collaborationId = COLLABORATION_ID;
        when(mTabGroupSyncService.getGroup(LOCAL_TAB_GROUP_ID_1)).thenReturn(savedTabGroup);
        mLocalMutationHelper.closeTabGroup(LOCAL_TAB_GROUP_ID_1, ClosingSource.CLOSED_BY_USER);
        verify(mTabRemover).forceCloseTabs(argThat(params -> !params.saveToTabRestoreService));
        verify(mTabGroupSyncService)
                .removeLocalTabGroupMapping(
                        eq(LOCAL_TAB_GROUP_ID_1), eq(ClosingSource.CLOSED_BY_USER));
    }

    private class TestTabCreationDelegate implements TabCreationDelegate {
        private int mNextTabId;

        @Override
        public Tab createBackgroundTab(GURL url, String title, Tab parent, int position) {
            MockTab tab = new MockTab(++mNextTabId, mProfile);
            tab.setIsInitialized(true);
            tab.setUrl(url);
            if (parent != null) {
                tab.setTabGroupId(TabGroupId.fromOptionalToken(parent.getTabGroupId()));
            }
            tab.setTitle("Tab Title");
            // Assume all tabs are in a group.
            tab.setTabGroupId(TabGroupId.fromRawToken(TOKEN_1));
            mTabModel.addTab(
                    tab, -1, TabLaunchType.FROM_TAB_GROUP_UI, TabCreationState.LIVE_IN_BACKGROUND);
            return tab;
        }

        @Override
        public void navigateToUrl(Tab tab, GURL url, String title, boolean isForegroundTab) {}
    }
}
