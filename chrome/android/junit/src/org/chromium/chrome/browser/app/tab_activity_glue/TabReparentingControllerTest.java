// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tab_activity_glue;

import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tabmodel.AsyncTabParams;
import org.chromium.chrome.browser.tabmodel.AsyncTabParamsManager;
import org.chromium.chrome.browser.tabmodel.AsyncTabParamsManagerFactory;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostRegistry;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostUtils;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabReparentingParams;
import org.chromium.chrome.test.util.browser.tabmodel.MockTabModel;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.util.HashMap;
import java.util.Map;

/** Unit tests for {@link TabReparentingControllerTest}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabReparentingControllerTest {
    private static final long TOKEN = 42L;

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock TabModelSelector mTabModelSelector;
    @Mock Runnable mDestroyTabPersistentStoreRunnable;
    @Mock ReparentingTask mTask;
    @Mock Profile mProfile;
    @Mock Profile mIncognitoProfile;

    MockTabModel mTabModel;
    MockTabModel mIncognitoTabModel;
    Map<Tab, Integer> mTabIndexMapping = new HashMap<>();
    Tab mForegroundTab;

    TabReparentingController mController;
    AsyncTabParamsManager mRealAsyncTabParamsManager;

    @Before
    public void setUp() {
        IncognitoTabHostRegistry.getInstance().clearForTesting();
        Mockito.when(mIncognitoProfile.isOffTheRecord()).thenReturn(true);

        mTabModel = new MockTabModel(mProfile, null);
        mIncognitoTabModel = new MockTabModel(mIncognitoProfile, null);

        doReturn(mTabModel).when(mTabModelSelector).getModel(false);
        doReturn(mIncognitoTabModel).when(mTabModelSelector).getModel(true);

        mRealAsyncTabParamsManager = AsyncTabParamsManagerFactory.createAsyncTabParamsManager();
        mController =
                new TabReparentingController(
                        () -> mTabModelSelector,
                        mRealAsyncTabParamsManager,
                        mDestroyTabPersistentStoreRunnable);
    }

    @After
    public void tearDown() {
        mForegroundTab = null;
        mRealAsyncTabParamsManager.getAsyncTabParams().clear();
        IncognitoTabHostRegistry.getInstance().clearForTesting();
        mTabIndexMapping.clear();
    }

    @Test
    public void testReparenting_singleTab() {
        mForegroundTab = createAndAddMockTab(1, false);
        mController.prepareTabsForReparenting(TOKEN);

        AsyncTabParams params = mRealAsyncTabParamsManager.getAsyncTabParams().get(1);
        Assert.assertNotNull(params);
        Assert.assertTrue(params instanceof TabReparentingParams);

        TabReparentingParams trp = (TabReparentingParams) params;
        Tab tab = trp.getTabToReparent();
        Assert.assertNotNull(tab);
        Assert.assertFalse(trp.shouldReload());
        verify(mTask, times(1)).detach();
    }

    @Test
    public void testReparenting_singleTab_NTP() {
        mForegroundTab = createAndAddMockTab(1, /* incognito= */ false, JUnitTestGURLs.NTP_URL);
        mController.prepareTabsForReparenting(TOKEN);

        AsyncTabParams params = mRealAsyncTabParamsManager.getAsyncTabParams().get(1);
        Assert.assertNotNull(params);
        Assert.assertTrue(params instanceof TabReparentingParams);

        TabReparentingParams trp = (TabReparentingParams) params;
        Tab tab = trp.getTabToReparent();
        Assert.assertNotNull(tab);
        verify(mTask, times(1)).detach();
    }

    @Test
    public void testReparenting_singleTab_reparentingAttemptedTwice() {
        mForegroundTab = createAndAddMockTab(1, false);
        mController.prepareTabsForReparenting(TOKEN);
        // Simulate the theme being changed twice before the application is recreated.
        mController.prepareTabsForReparenting(TOKEN);

        AsyncTabParams params = mRealAsyncTabParamsManager.getAsyncTabParams().get(1);
        Assert.assertNotNull(params);
        Assert.assertTrue(params instanceof TabReparentingParams);

        TabReparentingParams trp = (TabReparentingParams) params;
        Tab tab = trp.getTabToReparent();
        Assert.assertNotNull(tab);
        verify(mTask, times(1)).detach();
    }

    @Test
    public void testReparenting_multipleTabs() {
        mForegroundTab = createAndAddMockTab(1, false);
        createAndAddMockTab(2, false);
        mController.prepareTabsForReparenting(TOKEN);

        TabReparentingParams trp =
                (TabReparentingParams) mRealAsyncTabParamsManager.getAsyncTabParams().get(1);
        Tab tab = trp.getTabToReparent();
        Assert.assertNotNull(tab);
        trp = (TabReparentingParams) mRealAsyncTabParamsManager.getAsyncTabParams().get(2);

        tab = trp.getTabToReparent();
        Assert.assertNotNull(tab);

        verify(mTask, times(2)).detach();
    }

    @Test
    public void testReparenting_twoTabsOutOfOrder() {
        createAndAddMockTab(1, false);
        mForegroundTab = createAndAddMockTab(2, false);
        mController.prepareTabsForReparenting(TOKEN);

        AsyncTabParams params = mRealAsyncTabParamsManager.getAsyncTabParams().get(2);
        Assert.assertNotNull(params);
        Assert.assertTrue(params instanceof TabReparentingParams);

        TabReparentingParams trp = (TabReparentingParams) params;
        Tab tab = trp.getTabToReparent();
        Assert.assertNotNull(tab);

        verify(mTask, times(2)).detach();
    }

    @Test
    public void testReparenting_twoTabsOneIncognito() {
        createAndAddMockTab(1, false);
        mForegroundTab = createAndAddMockTab(2, true);
        mController.prepareTabsForReparenting(TOKEN);

        AsyncTabParams params = mRealAsyncTabParamsManager.getAsyncTabParams().get(2);
        Assert.assertNotNull(params);
        Assert.assertTrue(params instanceof TabReparentingParams);

        TabReparentingParams trp = (TabReparentingParams) params;

        Tab tab = trp.getTabToReparent();
        Assert.assertNotNull(tab);

        verify(mTask, times(2)).detach();
    }

    @Test
    public void testReparenting_threeTabsOutOfOrder() {
        createAndAddMockTab(3, false);
        mForegroundTab = createAndAddMockTab(2, false);
        createAndAddMockTab(1, false);
        mController.prepareTabsForReparenting(TOKEN);

        // Check the foreground tab.
        TabReparentingParams trp =
                (TabReparentingParams) mRealAsyncTabParamsManager.getAsyncTabParams().get(2);

        Tab tab = trp.getTabToReparent();
        Assert.assertNotNull(tab);

        // Check the background tabs.
        trp = (TabReparentingParams) mRealAsyncTabParamsManager.getAsyncTabParams().get(1);
        trp = (TabReparentingParams) mRealAsyncTabParamsManager.getAsyncTabParams().get(3);

        verify(mTask, times(3)).detach();
    }

    @Test
    public void testReparenting_stopLoadingIfNeeded() {
        mForegroundTab = createAndAddMockTab(1, false);
        doReturn(true).when(mForegroundTab).isLoading();

        mController.prepareTabsForReparenting(TOKEN);

        verify(mForegroundTab).stopLoading();
        verify(mForegroundTab.getWebContents().getNavigationController()).setNeedsReload();
    }

    @Test
    public void testReparenting_shouldReloadOnlyLoadingTabs() {
        Tab tab1 = createAndAddMockTab(/* id= */ 1, /* incognito= */ false);
        Tab tab2 = createAndAddMockTab(/* id= */ 2, /* incognito= */ false);
        Tab tab3 = createAndAddMockTab(/* id= */ 3, /* incognito= */ false);
        Tab tab4 = createAndAddMockTab(/* id= */ 4, /* incognito= */ false);

        doReturn(tab1).when(mTabModelSelector).getCurrentTab();
        doReturn(true).when(tab1).needsReload();

        boolean[] tab2Loading = {true};
        doAnswer(_ -> tab2Loading[0]).when(tab2).isLoading();
        doAnswer(
                        _ -> {
                            tab2Loading[0] = false;
                            return null;
                        })
                .when(tab2)
                .stopLoading();

        doReturn(true).when(tab3).needsReload();

        mController.prepareTabsForReparenting(TOKEN);
        Assert.assertFalse(tab2.isLoading());
        Assert.assertFalse(
                ((TabReparentingParams) mRealAsyncTabParamsManager.getAsyncTabParams().get(1))
                        .shouldReload());
        Assert.assertTrue(
                ((TabReparentingParams) mRealAsyncTabParamsManager.getAsyncTabParams().get(2))
                        .shouldReload());
        Assert.assertFalse(
                ((TabReparentingParams) mRealAsyncTabParamsManager.getAsyncTabParams().get(3))
                        .shouldReload());
        Assert.assertFalse(
                ((TabReparentingParams) mRealAsyncTabParamsManager.getAsyncTabParams().get(4))
                        .shouldReload());

        mController.prepareTabsForReparenting(TOKEN);
        Assert.assertTrue(
                ((TabReparentingParams) mRealAsyncTabParamsManager.getAsyncTabParams().get(2))
                        .shouldReload());
        verify(tab2, times(1)).stopLoading();
        verify(tab2.getWebContents().getNavigationController(), times(1)).setNeedsReload();
        verify(mTask, times(4)).detach();
    }

    @Test
    public void testReparenting_finalizeCallbackDetachesTabFromOldSelector() {
        mForegroundTab = createAndAddMockTab(1, /* incognito= */ false);

        mController.prepareTabsForReparenting(TOKEN);

        TabReparentingParams trp =
                (TabReparentingParams) mRealAsyncTabParamsManager.getAsyncTabParams().get(1);
        Assert.assertNotNull(trp);
        Runnable finalizeCallback = trp.getFinalizeCallback();
        Assert.assertNotNull(finalizeCallback);
        Assert.assertSame(finalizeCallback, trp.getFinalizeCallback());

        finalizeCallback.run();
        InOrder inOrder = inOrder(mDestroyTabPersistentStoreRunnable, mTabModelSelector);
        inOrder.verify(mDestroyTabPersistentStoreRunnable).run();
        inOrder.verify(mTabModelSelector).detachTabForReparenting(mForegroundTab);
    }

    @Test
    public void testReparenting_overwrittenParamsDetachesFromOldSelector() {
        mForegroundTab = createAndAddMockTab(1, /* incognito= */ false);
        mController.prepareTabsForReparenting(TOKEN);

        mRealAsyncTabParamsManager.add(
                1,
                new TabReparentingParams(
                        mForegroundTab,
                        /* sourceSelector= */ null,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        /* recreationToken= */ AsyncTabParams.NO_RECREATION_TOKEN));

        verify(mTabModelSelector).detachTabForReparenting(mForegroundTab);
        verify(mDestroyTabPersistentStoreRunnable, never()).run();
    }

    @Test
    public void testReparenting_closeAllIncognitoTabsDetachesBeforeDestroy() {
        Tab incognitoTab = createAndAddMockTab(1, /* incognito= */ true);
        doReturn(true).when(incognitoTab).isIncognitoBranded();
        mController.prepareTabsForReparenting(TOKEN);

        IncognitoTabHostUtils.closeAllIncognitoTabs();

        InOrder inOrder = inOrder(mTabModelSelector, incognitoTab);
        inOrder.verify(mTabModelSelector).detachTabForReparenting(incognitoTab);
        inOrder.verify(incognitoTab).destroy();
        verify(mDestroyTabPersistentStoreRunnable, never()).run();
    }

    @Test
    public void testReparenting_paramsCarryToken() {
        createAndAddMockTab(1, /* incognito= */ false);
        createAndAddMockTab(2, /* incognito= */ true);

        mController.prepareTabsForReparenting(TOKEN);

        Assert.assertEquals(
                TOKEN, mRealAsyncTabParamsManager.getAsyncTabParams().get(1).getRecreationToken());
        Assert.assertEquals(
                TOKEN, mRealAsyncTabParamsManager.getAsyncTabParams().get(2).getRecreationToken());
    }

    @Test
    public void testReparenting_alreadyParkedTabKeepsToken() {
        createAndAddMockTab(1, /* incognito= */ false);
        mController.prepareTabsForReparenting(TOKEN);

        mController.prepareTabsForReparenting(TOKEN + 1);

        Assert.assertEquals(
                TOKEN, mRealAsyncTabParamsManager.getAsyncTabParams().get(1).getRecreationToken());
    }

    /**
     * Adds a tab to the correct model and sets the index in the mapping.
     *
     * @param id The id to give to the tab.
     * @param incognito Whether to add the tab to the incognito model or the regular model.
     * @param url The url to set for the tab.
     * @return The tab that was added. Use the return value to set the foreground tab for tests.
     */
    private Tab createAndAddMockTab(int id, boolean incognito, GURL url) {
        Tab tab = Mockito.mock(Tab.class);
        WebContents wc = Mockito.mock(WebContents.class);
        NavigationController nc = Mockito.mock(NavigationController.class);
        doReturn(url).when(tab).getUrl();
        doReturn(wc).when(tab).getWebContents();
        doReturn(nc).when(wc).getNavigationController();
        UserDataHost udh = new UserDataHost();
        udh.setUserData(ReparentingTask.class, mTask);
        doReturn(udh).when(tab).getUserDataHost();
        doReturn(id).when(tab).getId();

        int index;
        if (incognito) {
            mIncognitoTabModel.addTab(
                    tab,
                    -1,
                    TabLaunchType.FROM_BROWSER_ACTIONS,
                    TabCreationState.LIVE_IN_FOREGROUND);
            index = mIncognitoTabModel.indexOf(tab);
        } else {
            mTabModel.addTab(
                    tab,
                    -1,
                    TabLaunchType.FROM_BROWSER_ACTIONS,
                    TabCreationState.LIVE_IN_FOREGROUND);
            index = mTabModel.indexOf(tab);
        }
        mTabIndexMapping.put(tab, index);

        return tab;
    }

    private Tab createAndAddMockTab(int id, boolean incognito) {
        return createAndAddMockTab(id, incognito, JUnitTestGURLs.EXAMPLE_URL);
    }
}
