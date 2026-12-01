// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_group_sync;

import static org.junit.Assert.assertFalse;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.components.tab_group_sync.LocalTabGroupId;
import org.chromium.components.tab_group_sync.SavedTabGroup;
import org.chromium.components.tab_group_sync.SavedTabGroupTab;
import org.chromium.components.tab_group_sync.TabGroupSyncService;
import org.chromium.components.tab_groups.TabGroupId;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.ui.base.PageTransition;
import org.chromium.url.GURL;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for the {@link NavigationObserver}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NavigationObserverUnitTest {
    private static final int TAB_ID_1 = 5;
    private static final int TAB_ID_2 = 6;
    private static final TabGroupId TAB_GROUP_ID_1 = TabGroupId.generateNew();
    private static final TabGroupId TAB_GROUP_ID_2 = TabGroupId.generateNew();
    private static final LocalTabGroupId LOCAL_TAB_GROUP_ID_1 = new LocalTabGroupId(TAB_GROUP_ID_1);
    private static final GURL CHROME_HISTORY_URL = new GURL("chrome://history");

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private Tab mTab;
    @Mock private TabGroupSyncService mTabGroupSyncService;
    @Mock private TabGroupSyncUtilsJni mTabGroupSyncUtilsJni;
    private NavigationObserver mNavigationObserver;
    private NavigationTracker mNavigationTracker;
    @Mock private TabModelSelector mTabModelSelector;
    private List<TabModel> mTabModels = new ArrayList<>();
    private final GURL mTestUrl = new GURL("https://url1.com");
    private final GURL mTestUrl2 = new GURL("https://url2.com");
    private final String mTestTitle = new String("Some title");
    private SavedTabGroup mSavedTabGroup;

    @Before
    public void setUp() {
        TabGroupSyncUtilsJni.setInstanceForTesting(mTabGroupSyncUtilsJni);
        mTabModels = new ArrayList<>();
        doReturn(mTabModels).when(mTabModelSelector).getModels();
        doReturn(ObservableSuppliers.createMonotonic())
                .when(mTabModelSelector)
                .getCurrentTabModelSupplier();

        mNavigationTracker = new NavigationTracker();
        mNavigationObserver =
                new NavigationObserver(mTabModelSelector, mTabGroupSyncService, mNavigationTracker);
        mSavedTabGroup = new SavedTabGroup();
        mSavedTabGroup.collaborationId = null;
        doReturn(mSavedTabGroup).when(mTabGroupSyncService).getGroup(LOCAL_TAB_GROUP_ID_1);
        when(mTabGroupSyncUtilsJni.isSaveableNavigation(anyBoolean(), anyLong())).thenReturn(true);
    }

    private void mockTab(
            int tabId,
            TabGroupId tabGroupId,
            String title,
            GURL url,
            boolean isIncognito,
            boolean isGrouped) {
        when(mTab.isIncognito()).thenReturn(isIncognito);
        when(mTab.getId()).thenReturn(tabId);
        when(mTab.getTabGroupId()).thenReturn(tabGroupId);
        when(mTab.getTitle()).thenReturn(title);
        when(mTab.getUrl()).thenReturn(url);
    }

    private void simulateNavigation(int transition) {
        NavigationHandle navigation =
                NavigationHandle.createForTesting(
                        new GURL("unused"),
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ false,
                        transition,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false);
        mNavigationObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, navigation);
    }

    @Test
    public void testNavigationObserverBasic() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        simulateNavigation(PageTransition.LINK);
        verify(mTabGroupSyncService)
                .updateTab(
                        eq(LOCAL_TAB_GROUP_ID_1),
                        eq(TAB_ID_1),
                        eq(mTestTitle),
                        eq(mTestUrl),
                        eq(-1));
        verify(mTabGroupSyncUtilsJni)
                .onDidFinishNavigation(any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), anyLong());
    }

    @Test
    public void testMultipleNavigations() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        simulateNavigation(PageTransition.LINK);
        verify(mTabGroupSyncService)
                .updateTab(
                        eq(LOCAL_TAB_GROUP_ID_1),
                        eq(TAB_ID_1),
                        eq(mTestTitle),
                        eq(mTestUrl),
                        eq(-1));
        verify(mTabGroupSyncUtilsJni)
                .onDidFinishNavigation(any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), anyLong());

        mockTab(
                TAB_ID_2,
                TAB_GROUP_ID_2,
                mTestTitle,
                mTestUrl2,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        simulateNavigation(PageTransition.LINK);
        LocalTabGroupId id2 = new LocalTabGroupId(TAB_GROUP_ID_2);
        verify(mTabGroupSyncService)
                .updateTab(eq(id2), eq(TAB_ID_2), eq(mTestTitle), eq(mTestUrl2), eq(-1));
        verify(mTabGroupSyncUtilsJni)
                .onDidFinishNavigation(any(), eq(id2), eq(TAB_ID_2), anyLong());
    }

    @Test
    public void testDisableObserver() {
        mNavigationObserver.enableObservers(false);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        simulateNavigation(PageTransition.LINK);
        verifyNoInteractions(mTabGroupSyncService);
        verify(mTabGroupSyncUtilsJni)
                .onDidFinishNavigation(any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), anyLong());
    }

    @Test
    public void testIncognito() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ true,
                /* isGrouped= */ true);
        simulateNavigation(PageTransition.LINK);
        verifyNoInteractions(mTabGroupSyncService);
        verifyNoInteractions(mTabGroupSyncUtilsJni);
    }

    @Test
    public void testChromeInternalUrl() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                CHROME_HISTORY_URL,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        simulateNavigation(PageTransition.LINK);
        verify(mTabGroupSyncService)
                .updateTab(
                        eq(LOCAL_TAB_GROUP_ID_1),
                        eq(TAB_ID_1),
                        eq(TabGroupSyncUtils.UNSAVEABLE_TAB_TITLE),
                        eq(TabGroupSyncUtils.UNSAVEABLE_URL_OVERRIDE),
                        eq(-1));
        verify(mTabGroupSyncUtilsJni)
                .onDidFinishNavigation(any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), anyLong());
    }

    @Test
    public void testNotHttpOrHttpsOrChromeUrl() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                new GURL("ftp://someurl.com"),
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        simulateNavigation(PageTransition.LINK);
        verify(mTabGroupSyncService)
                .updateTab(
                        eq(LOCAL_TAB_GROUP_ID_1),
                        eq(TAB_ID_1),
                        eq(TabGroupSyncUtils.UNSAVEABLE_TAB_TITLE),
                        eq(TabGroupSyncUtils.UNSAVEABLE_URL_OVERRIDE),
                        eq(-1));
        verify(mTabGroupSyncUtilsJni)
                .onDidFinishNavigation(any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), anyLong());
    }

    @Test
    public void testNtpUrl() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                new GURL(getOriginalNativeNtpUrl()),
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        simulateNavigation(PageTransition.LINK);
        verify(mTabGroupSyncService)
                .updateTab(
                        eq(LOCAL_TAB_GROUP_ID_1),
                        eq(TAB_ID_1),
                        eq(TabGroupSyncUtils.NEW_TAB_TITLE),
                        eq(TabGroupSyncUtils.NTP_URL),
                        eq(-1));
        verify(mTabGroupSyncUtilsJni)
                .onDidFinishNavigation(any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), anyLong());
    }

    @Test
    public void testSyncInitiatedNavigation() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);

        NavigationHandle navigation =
                NavigationHandle.createForTesting(
                        mTestUrl,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ false,
                        PageTransition.LINK,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false);
        mNavigationTracker.setNavigationWasFromSync(navigation.getUserDataHost());
        mNavigationObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, navigation);

        verify(mTabGroupSyncService).getGroup(LOCAL_TAB_GROUP_ID_1);
        verifyNoMoreInteractions(mTabGroupSyncService);
        verify(mTabGroupSyncUtilsJni)
                .onDidFinishNavigation(any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), anyLong());
        verify(mTabGroupSyncUtilsJni, never())
                .updateTabRedirectChain(any(), any(), anyInt(), anyLong());
    }

    @Test
    public void testSyncInitiatedNavigationUpdatesRedirectChainWhenNotSaveable() {
        mNavigationObserver.enableObservers(true);
        when(mTabGroupSyncUtilsJni.isSaveableNavigation(anyBoolean(), anyLong())).thenReturn(false);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);

        NavigationHandle navigation =
                spy(
                        NavigationHandle.createForTesting(
                                mTestUrl,
                                /* isInPrimaryMainFrame= */ true,
                                /* isSameDocument= */ false,
                                /* isRendererInitiated= */ true,
                                PageTransition.LINK,
                                /* hasUserGesture= */ false,
                                /* isReload= */ false));
        doReturn(true).when(navigation).hasCommitted();
        mNavigationTracker.setNavigationWasFromSync(navigation.getUserDataHost());
        mNavigationObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, navigation);

        assertFalse(mNavigationTracker.wasNavigationFromSync(navigation.getUserDataHost()));
        verify(mTabGroupSyncUtilsJni)
                .updateTabRedirectChain(any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), anyLong());
        verify(mTabGroupSyncService).getGroup(LOCAL_TAB_GROUP_ID_1);
        verifyNoMoreInteractions(mTabGroupSyncService);
    }

    @Test
    public void testRestoreNavigationUpdatesRedirectChainWithoutSyncing() {
        mNavigationObserver.enableObservers(true);
        when(mTabGroupSyncUtilsJni.isSaveableNavigation(anyBoolean(), anyLong())).thenReturn(false);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);

        NavigationHandle errorRestore =
                spy(
                        NavigationHandle.createForTesting(
                                mTestUrl,
                                /* isInPrimaryMainFrame= */ true,
                                /* isSameDocument= */ false,
                                /* isRendererInitiated= */ false,
                                PageTransition.RELOAD,
                                /* hasUserGesture= */ false,
                                /* isReload= */ false));
        doReturn(true).when(errorRestore).hasCommitted();
        doReturn(true).when(errorRestore).isRestore();
        doReturn(true).when(errorRestore).isErrorPage();
        mNavigationObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, errorRestore);
        doReturn(false).when(errorRestore).isErrorPage();
        doReturn(true).when(errorRestore).isBack();
        mNavigationObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, errorRestore);
        verify(mTabGroupSyncUtilsJni, never())
                .updateTabRedirectChain(any(), any(), anyInt(), anyLong());

        NavigationHandle navigation =
                spy(
                        NavigationHandle.createForTesting(
                                mTestUrl,
                                /* isInPrimaryMainFrame= */ true,
                                /* isSameDocument= */ false,
                                /* isRendererInitiated= */ false,
                                PageTransition.RELOAD,
                                /* hasUserGesture= */ false,
                                /* isReload= */ false));
        doReturn(true).when(navigation).hasCommitted();
        doReturn(true).when(navigation).isRestore();
        mNavigationObserver.onDidFinishNavigationInPrimaryMainFrame(mTab, navigation);

        verify(mTabGroupSyncUtilsJni)
                .updateTabRedirectChain(any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), anyLong());
        verify(mTabGroupSyncService, times(3)).getGroup(LOCAL_TAB_GROUP_ID_1);
        verifyNoMoreInteractions(mTabGroupSyncService);
    }

    @Test
    public void testNotSaveableNavigation() {
        mNavigationObserver.enableObservers(true);
        when(mTabGroupSyncUtilsJni.isSaveableNavigation(anyBoolean(), anyLong())).thenReturn(false);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        simulateNavigation(PageTransition.LINK);
        verify(mTabGroupSyncService).getGroup(LOCAL_TAB_GROUP_ID_1);
        verifyNoMoreInteractions(mTabGroupSyncService);
        verify(mTabGroupSyncUtilsJni)
                .onDidFinishNavigation(any(), eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), anyLong());
        verify(mTabGroupSyncUtilsJni, never())
                .updateTabRedirectChain(any(), any(), anyInt(), anyLong());
    }

    @Test
    public void testOnTitleUpdatedBasic() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = TAB_ID_1;
        savedTab.title = "Old Title";
        savedTab.url = mTestUrl;
        mSavedTabGroup.savedTabs.add(savedTab);

        mNavigationObserver.onTitleUpdated(mTab);
        verify(mTabGroupSyncService)
                .updateTab(
                        eq(LOCAL_TAB_GROUP_ID_1),
                        eq(TAB_ID_1),
                        eq(mTestTitle),
                        eq(mTestUrl),
                        eq(-1));
    }

    @Test
    public void testOnTitleUpdatedDisabledObserver() {
        mNavigationObserver.enableObservers(false);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        mNavigationObserver.onTitleUpdated(mTab);
        verifyNoInteractions(mTabGroupSyncService);
    }

    @Test
    public void testOnTitleUpdatedIncognito() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ true,
                /* isGrouped= */ true);
        mNavigationObserver.onTitleUpdated(mTab);
        verifyNoInteractions(mTabGroupSyncService);
    }

    @Test
    public void testOnTitleUpdatedNotGrouped() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                null,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ false);
        mNavigationObserver.onTitleUpdated(mTab);
        verifyNoInteractions(mTabGroupSyncService);
    }

    @Test
    public void testOnTitleUpdatedFrozenTab() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        when(mTab.isFrozen()).thenReturn(true);
        mNavigationObserver.onTitleUpdated(mTab);
        verifyNoInteractions(mTabGroupSyncService);
    }

    @Test
    public void testOnTitleUpdatedUnsaveableUrl() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                CHROME_HISTORY_URL,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        mNavigationObserver.onTitleUpdated(mTab);
        verifyNoInteractions(mTabGroupSyncService);
    }

    @Test
    public void testOnTitleUpdated_SharedTabGroup_Ignored() {
        mNavigationObserver.enableObservers(true);
        mSavedTabGroup.collaborationId = "colab";
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                "New Title",
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = TAB_ID_1;
        savedTab.title = mTestTitle;
        savedTab.url = mTestUrl;
        mSavedTabGroup.savedTabs.add(savedTab);

        mNavigationObserver.onTitleUpdated(mTab);
        verify(mTabGroupSyncService, never()).updateTab(any(), anyInt(), any(), any(), anyInt());
    }

    @Test
    public void testOnTitleUpdated_DifferentUrl_Ignored() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                "New Title",
                mTestUrl2,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = TAB_ID_1;
        savedTab.title = mTestTitle;
        savedTab.url = mTestUrl;
        mSavedTabGroup.savedTabs.add(savedTab);

        mNavigationObserver.onTitleUpdated(mTab);
        verify(mTabGroupSyncService, never()).updateTab(any(), anyInt(), any(), any(), anyInt());
    }

    @Test
    public void testOnTitleUpdated_TabNotFound_Ignored() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        mNavigationObserver.onTitleUpdated(mTab);
        verify(mTabGroupSyncService, never()).updateTab(any(), anyInt(), any(), any(), anyInt());
    }

    @Test
    public void testOnTitleUpdatedEmptyTitle() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                "",
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = TAB_ID_1;
        savedTab.title = mTestTitle;
        savedTab.url = mTestUrl;
        mSavedTabGroup.savedTabs.add(savedTab);

        mNavigationObserver.onTitleUpdated(mTab);
        verify(mTabGroupSyncService)
                .updateTab(eq(LOCAL_TAB_GROUP_ID_1), eq(TAB_ID_1), eq(""), eq(mTestUrl), eq(-1));
    }

    @Test
    public void testOnTitleUpdatedDeltaSuppression() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                mTestTitle,
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = TAB_ID_1;
        savedTab.title = mTestTitle;
        savedTab.url = mTestUrl;
        mSavedTabGroup.savedTabs.add(savedTab);

        mNavigationObserver.onTitleUpdated(mTab);
        verify(mTabGroupSyncService, never()).updateTab(any(), anyInt(), any(), any(), anyInt());
    }

    @Test
    public void testOnTitleUpdatedUrlMatchesDifferentTitle() {
        mNavigationObserver.enableObservers(true);
        mockTab(
                TAB_ID_1,
                TAB_GROUP_ID_1,
                "New Title",
                mTestUrl,
                /* isIncognito= */ false,
                /* isGrouped= */ true);
        SavedTabGroupTab savedTab = new SavedTabGroupTab();
        savedTab.localId = TAB_ID_1;
        savedTab.title = mTestTitle;
        savedTab.url = mTestUrl;
        mSavedTabGroup.savedTabs.add(savedTab);

        mNavigationObserver.onTitleUpdated(mTab);
        verify(mTabGroupSyncService)
                .updateTab(
                        eq(LOCAL_TAB_GROUP_ID_1),
                        eq(TAB_ID_1),
                        eq("New Title"),
                        eq(mTestUrl),
                        eq(-1));
    }
}
