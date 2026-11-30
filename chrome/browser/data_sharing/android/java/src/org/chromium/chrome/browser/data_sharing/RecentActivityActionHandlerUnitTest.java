// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.data_sharing;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.Token;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabCreator;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.url.Origin;

import java.util.List;

/** Unit tests for {@link DataSharingFaviconProvider}. */
@RunWith(BaseRobolectricTestRunner.class)
public class RecentActivityActionHandlerUnitTest {
    private static final String COLLABORATION_ID = "collaboration_1";
    private static final String SYNC_TAB_GROUP_ID = "sync_tab_group_1";
    private static final String SYNC_TAB_ID = "sync_tab_1";
    private static final Token TOKEN_1 = new Token(3, 5);
    private static final int TAB_ID_1 = 9;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private DataSharingTabGroupsDelegate mDataSharingTabGroupsDelegate;
    @Mock private Runnable mManageSharingCallback;
    @Mock private TabModel mTabModel;
    @Mock private TabCreator mTabCreator;
    @Mock private Tab mTab1;
    @Mock private Origin mOpaqueOrigin;
    @Captor private ArgumentCaptor<LoadUrlParams> mLoadUrlParamsCaptor;
    private RecentActivityActionHandlerImpl mRecentActivityActionHandler;

    @Before
    public void setUp() {
        Origin.setOpaqueOriginFactoryForTesting(() -> mOpaqueOrigin);

        // Set up tab model with a single tab and as part of a tab group.
        when(mTab1.getId()).thenReturn(TAB_ID_1);
        when(mTab1.getTabGroupId()).thenReturn(TabGroupId.fromRawToken(TOKEN_1));
        when(mTabModel.getCount()).thenReturn(1);
        when(mTabModel.getTabAt(0)).thenReturn(mTab1);
        when(mTabModel.getTabById(TAB_ID_1)).thenReturn(mTab1);
        when(mTabModelSelector.getModel(false)).thenReturn(mTabModel);
        when(mTabModel.getTabsInGroup(TabGroupId.fromOptionalToken(TOKEN_1)))
                .thenReturn(List.of(mTab1));
        when(mTabModel.getTabCreator()).thenReturn(mTabCreator);

        // Setup saved tab group with a single tab.
        SavedTabGroup savedTabGroup = new SavedTabGroup();
        savedTabGroup.syncId = SYNC_TAB_GROUP_ID;
        savedTabGroup.localId = new LocalTabGroupId(TabGroupId.fromRawToken(TOKEN_1));
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.syncId = SYNC_TAB_ID;
        savedTab.syncGroupId = SYNC_TAB_GROUP_ID;
        savedTab.localId = TAB_ID_1;
        savedTabGroup.savedTabs.add(savedTab);
        when(mTabGroupSyncService.getGroup(SYNC_TAB_GROUP_ID)).thenReturn(savedTabGroup);
        mRecentActivityActionHandler =
                new RecentActivityActionHandlerImpl(
                        mTabGroupSyncService,
                        mTabModelSelector,
                        mDataSharingTabGroupsDelegate,
                        COLLABORATION_ID,
                        SYNC_TAB_GROUP_ID,
                        mManageSharingCallback);
    }

    @Test
    public void testFocusTab() {
        mRecentActivityActionHandler.focusTab(TAB_ID_1);
        verify(mDataSharingTabGroupsDelegate, times(1)).hideTabSwitcherAndShowTab(eq(TAB_ID_1));
    }

    @Test
    public void testReopenTab() {
        String url = "https://google.com";
        mRecentActivityActionHandler.reopenTab(url);
        verify(mTabCreator, times(1)).createNewTab(mLoadUrlParamsCaptor.capture(), anyInt(), any());
        LoadUrlParams params = mLoadUrlParamsCaptor.getValue();
        assertEquals(url, params.getUrl());
        assertTrue(params.getIsRendererInitiated());
        assertEquals(mOpaqueOrigin, params.getInitiatorOrigin());
    }

    @Test
    public void testReopenTab_AboutBlank() {
        String url = "about:blank";
        mRecentActivityActionHandler.reopenTab(url);
        verify(mTabCreator, times(1)).createNewTab(mLoadUrlParamsCaptor.capture(), anyInt(), any());
        LoadUrlParams params = mLoadUrlParamsCaptor.getValue();
        assertEquals(url, params.getUrl());
        assertFalse(params.getIsRendererInitiated());
        assertNull(params.getInitiatorOrigin());
    }

    @Test
    public void testReopenTab_InvalidUrl() {
        String invalidUrl = "chrome://flags";
        mRecentActivityActionHandler.reopenTab(invalidUrl);
        // Should not trigger any navigation.
        verify(mTabCreator, never()).createNewTab(any(), anyInt(), any());
    }

    @Test
    public void testOpenTabGroupEditDialog() {
        mRecentActivityActionHandler.openTabGroupEditDialog();
        verify(mDataSharingTabGroupsDelegate, times(1)).openTabGroup(TOKEN_1);
    }

    @Test
    public void testManageSharing() {
        mRecentActivityActionHandler.manageSharing();
        verify(mManageSharingCallback, times(1)).run();
    }
}
