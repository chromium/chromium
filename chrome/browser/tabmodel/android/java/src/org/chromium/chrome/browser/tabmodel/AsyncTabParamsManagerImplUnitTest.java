// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.build.NullUtil.assertNonNull;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.OtrProfileId;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileJni;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content_public.browser.WebContents;

/** Unit tests for {@link AsyncTabParamsManagerImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AsyncTabParamsManagerImplUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Tab mIncognitoBrandedTab;
    @Mock private Tab mOffTheRecordTab;
    @Mock private Tab mRegularTab;
    @Mock private AsyncTabParams mIncognitoBrandedParams;
    @Mock private AsyncTabParams mOffTheRecordParams;
    @Mock private AsyncTabParams mRegularParams;
    @Mock private AsyncTabParams mNullTabParams;

    private AsyncTabParamsManager mManager;

    @Before
    public void setUp() {
        IncognitoTabHostRegistry.getInstance().getHosts().clear();
        mManager = AsyncTabParamsManagerFactory.createAsyncTabParamsManager();
        when(mIncognitoBrandedParams.getTabToReparent()).thenReturn(mIncognitoBrandedTab);
        when(mOffTheRecordParams.getTabToReparent()).thenReturn(mOffTheRecordTab);
        when(mRegularParams.getTabToReparent()).thenReturn(mRegularTab);
        when(mNullTabParams.getTabToReparent()).thenReturn(null);

        when(mIncognitoBrandedTab.isIncognitoBranded()).thenReturn(true);
        when(mIncognitoBrandedTab.isOffTheRecord()).thenReturn(true);

        when(mOffTheRecordTab.isIncognitoBranded()).thenReturn(false);
        when(mOffTheRecordTab.isOffTheRecord()).thenReturn(true);

        when(mRegularTab.isIncognitoBranded()).thenReturn(false);
        when(mRegularTab.isOffTheRecord()).thenReturn(false);
    }

    @After
    public void tearDown() {
        IncognitoTabHostRegistry.getInstance().getHosts().clear();
    }

    @Test
    public void testCloseAllIncognitoTabs_IncognitoBranded() {
        mManager.add(/* tabId= */ 1, mIncognitoBrandedParams);
        mManager.add(/* tabId= */ 2, mRegularParams);
        mManager.add(/* tabId= */ 3, mNullTabParams);

        assertTrue(IncognitoTabHostUtils.doIncognitoTabsExist());
        IncognitoTabHostUtils.closeAllIncognitoTabs();

        assertFalse(IncognitoTabHostUtils.doIncognitoTabsExist());
        verify(mIncognitoBrandedParams).destroy();
        verify(mRegularParams, never()).destroy();
        verify(mNullTabParams, never()).destroy();

        assertNull(mManager.remove(/* tabId= */ 1));
        assertNotNull(mManager.remove(/* tabId= */ 2));
        assertNotNull(mManager.remove(/* tabId= */ 3));
    }

    @Test
    public void testCloseAllIncognitoTabs_OffTheRecord() {
        mManager.add(/* tabId= */ 1, mOffTheRecordParams);
        mManager.add(/* tabId= */ 2, mRegularParams);

        assertTrue(IncognitoTabHostUtils.doIncognitoTabsExist());
        IncognitoTabHostUtils.closeAllIncognitoTabs();

        assertFalse(IncognitoTabHostUtils.doIncognitoTabsExist());
        verify(mOffTheRecordParams).destroy();
        verify(mRegularParams, never()).destroy();

        assertNull(mManager.remove(/* tabId= */ 1));
        assertNotNull(mManager.remove(/* tabId= */ 2));
    }

    @Test
    public void testHasParamsWithTabToReparent() {
        assertFalse(mManager.hasParamsWithTabToReparent());
        assertFalse(mManager.hasParamsWithTabToReparent(/* tabId= */ 1));

        mManager.add(/* tabId= */ 1, mNullTabParams);
        assertFalse(mManager.hasParamsWithTabToReparent());
        assertFalse(mManager.hasParamsWithTabToReparent(/* tabId= */ 1));

        mManager.add(/* tabId= */ 2, mRegularParams);
        assertTrue(mManager.hasParamsWithTabToReparent());
        assertTrue(mManager.hasParamsWithTabToReparent(/* tabId= */ 2));
        assertFalse(mManager.hasParamsWithTabToReparent(/* tabId= */ 1));
    }

    @Test
    public void testAddAndRemove() {
        assertFalse(mManager.hasParamsForTabId(/* tabId= */ 1));
        mManager.add(/* tabId= */ 1, mRegularParams);
        assertTrue(mManager.hasParamsForTabId(/* tabId= */ 1));
        assertEquals(/* expected= */ 1, mManager.getAsyncTabParams().size());

        assertEquals(/* expected= */ mRegularParams, mManager.remove(/* tabId= */ 1));
        assertFalse(mManager.hasParamsForTabId(/* tabId= */ 1));
        assertEquals(/* expected= */ 0, mManager.getAsyncTabParams().size());
    }

    @Test
    public void testAdd_OverwritingReparentingParamsDetachesFromOriginalModel() {
        TabModelSelector sourceSelector = mock(TabModelSelector.class);
        TabReparentingParams params1 =
                new TabReparentingParams(
                        mRegularTab,
                        sourceSelector,
                        /* shouldReload= */ false,
                        /* finalizeCallback= */ null,
                        /* recreationToken= */ AsyncTabParams.NO_RECREATION_TOKEN);

        mManager.add(/* tabId= */ 1, params1);
        mManager.add(/* tabId= */ 1, params1);
        verify(sourceSelector, never()).detachTabForReparenting(mRegularTab);

        mManager.add(/* tabId= */ 1, mRegularParams);
        verify(sourceSelector).detachTabForReparenting(mRegularTab);
    }

    @Test
    public void testDestroyParamsForRecreation_destroysOnlyMatchingToken() {
        AsyncTabParams matching1 = mock(AsyncTabParams.class);
        AsyncTabParams matching2 = mock(AsyncTabParams.class);
        AsyncTabParams otherToken = mock(AsyncTabParams.class);
        when(matching1.getRecreationToken()).thenReturn(42L);
        when(matching2.getRecreationToken()).thenReturn(42L);
        when(otherToken.getRecreationToken()).thenReturn(7L);
        mManager.add(/* tabId= */ 1, matching1);
        mManager.add(/* tabId= */ 2, otherToken);
        mManager.add(/* tabId= */ 3, matching2);
        mManager.add(/* tabId= */ 4, mRegularParams);

        assertEquals(2, mManager.destroyParamsForRecreation(42L));

        verify(matching1).destroy();
        verify(matching2).destroy();
        verify(otherToken, never()).destroy();
        verify(mRegularParams, never()).destroy();
        assertFalse(mManager.hasParamsForTabId(/* tabId= */ 1));
        assertTrue(mManager.hasParamsForTabId(/* tabId= */ 2));
        assertFalse(mManager.hasParamsForTabId(/* tabId= */ 3));
        assertTrue(mManager.hasParamsForTabId(/* tabId= */ 4));
    }

    @Test
    public void testDestroyParamsForRecreation_noTokenIsNoOp() {
        // mRegularParams reports NO_RECREATION_TOKEN, like every non-recreation params.
        mManager.add(/* tabId= */ 1, mRegularParams);

        assertEquals(0, mManager.destroyParamsForRecreation(AsyncTabParams.NO_RECREATION_TOKEN));

        verify(mRegularParams, never()).destroy();
        assertTrue(mManager.hasParamsForTabId(/* tabId= */ 1));
    }

    @Test
    public void testCloseAllIncognitoTabs_IncognitoWebContents() {
        AsyncTabParams incognitoWebContentsParams =
                createMockAsyncTabParamsWithWebContents(/* isIncognito= */ true);
        AsyncTabParams regularParams = mRegularParams;

        mManager.add(/* tabId= */ 1, incognitoWebContentsParams);
        mManager.add(/* tabId= */ 2, regularParams);

        assertTrue(IncognitoTabHostUtils.doIncognitoTabsExist());
        IncognitoTabHostUtils.closeAllIncognitoTabs();

        assertFalse(IncognitoTabHostUtils.doIncognitoTabsExist());
        verify(incognitoWebContentsParams).destroy();
        verify(regularParams, never()).destroy();

        assertNull(mManager.remove(/* tabId= */ 1));
        assertNotNull(mManager.remove(/* tabId= */ 2));
    }

    @Test
    public void testCloseAllIncognitoTabs_RegularWebContents() {
        AsyncTabParams regularWebContentsParams =
                createMockAsyncTabParamsWithWebContents(/* isIncognito= */ false);

        mManager.add(/* tabId= */ 1, regularWebContentsParams);

        assertFalse(IncognitoTabHostUtils.doIncognitoTabsExist());
        IncognitoTabHostUtils.closeAllIncognitoTabs();

        verify(regularWebContentsParams, never()).destroy();
        assertNotNull(mManager.remove(/* tabId= */ 1));
    }

    @Test
    public void testCloseAllIncognitoTabs_MultipleIncognitoAndRegularTabs() {
        AsyncTabParams incognitoParams1 =
                createMockAsyncTabParams(
                        /* isIncognitoBranded= */ true, /* isOffTheRecord= */ true);
        AsyncTabParams incognitoParams2 =
                createMockAsyncTabParams(
                        /* isIncognitoBranded= */ true, /* isOffTheRecord= */ true);
        AsyncTabParams regularParams1 =
                createMockAsyncTabParams(
                        /* isIncognitoBranded= */ false, /* isOffTheRecord= */ false);
        AsyncTabParams incognitoWebContentsParams =
                createMockAsyncTabParamsWithWebContents(/* isIncognito= */ true);
        AsyncTabParams incognitoParams3 =
                createMockAsyncTabParams(
                        /* isIncognitoBranded= */ false, /* isOffTheRecord= */ true);
        AsyncTabParams nullTabParams = createMockAsyncTabParamsWithNullTab();
        AsyncTabParams regularWebContentsParams =
                createMockAsyncTabParamsWithWebContents(/* isIncognito= */ false);
        AsyncTabParams incognitoParams4 =
                createMockAsyncTabParams(
                        /* isIncognitoBranded= */ true, /* isOffTheRecord= */ true);
        AsyncTabParams regularParams2 =
                createMockAsyncTabParams(
                        /* isIncognitoBranded= */ false, /* isOffTheRecord= */ false);

        mManager.add(/* tabId= */ 1, incognitoParams1);
        mManager.add(/* tabId= */ 2, incognitoParams2);
        mManager.add(/* tabId= */ 3, regularParams1);
        mManager.add(/* tabId= */ 4, incognitoWebContentsParams);
        mManager.add(/* tabId= */ 5, incognitoParams3);
        mManager.add(/* tabId= */ 6, nullTabParams);
        mManager.add(/* tabId= */ 7, regularWebContentsParams);
        mManager.add(/* tabId= */ 8, incognitoParams4);
        mManager.add(/* tabId= */ 9, regularParams2);

        assertTrue(IncognitoTabHostUtils.doIncognitoTabsExist());
        IncognitoTabHostUtils.closeAllIncognitoTabs();

        assertFalse(IncognitoTabHostUtils.doIncognitoTabsExist());
        verify(incognitoParams1).destroy();
        verify(incognitoParams2).destroy();
        verify(incognitoWebContentsParams).destroy();
        verify(incognitoParams3).destroy();
        verify(incognitoParams4).destroy();
        verify(regularParams1, never()).destroy();
        verify(nullTabParams, never()).destroy();
        verify(regularWebContentsParams, never()).destroy();
        verify(regularParams2, never()).destroy();

        assertNull(mManager.remove(/* tabId= */ 1));
        assertNull(mManager.remove(/* tabId= */ 2));
        assertNotNull(mManager.remove(/* tabId= */ 3));
        assertNull(mManager.remove(/* tabId= */ 4));
        assertNull(mManager.remove(/* tabId= */ 5));
        assertNotNull(mManager.remove(/* tabId= */ 6));
        assertNotNull(mManager.remove(/* tabId= */ 7));
        assertNull(mManager.remove(/* tabId= */ 8));
        assertNotNull(mManager.remove(/* tabId= */ 9));
    }

    @Test
    public void testCloseAllIncognitoTabs_WithPriorRemovals() {
        AsyncTabParams incognitoParams1 =
                createMockAsyncTabParams(
                        /* isIncognitoBranded= */ true, /* isOffTheRecord= */ true);
        AsyncTabParams regularParams1 =
                createMockAsyncTabParams(
                        /* isIncognitoBranded= */ false, /* isOffTheRecord= */ false);
        AsyncTabParams incognitoWebContentsParams =
                createMockAsyncTabParamsWithWebContents(/* isIncognito= */ true);
        AsyncTabParams regularParams2 =
                createMockAsyncTabParams(
                        /* isIncognitoBranded= */ false, /* isOffTheRecord= */ false);
        AsyncTabParams incognitoParams3 =
                createMockAsyncTabParams(
                        /* isIncognitoBranded= */ false, /* isOffTheRecord= */ true);

        mManager.add(/* tabId= */ 10, incognitoParams1);
        mManager.add(/* tabId= */ 20, regularParams1);
        mManager.add(/* tabId= */ 30, incognitoWebContentsParams);
        mManager.add(/* tabId= */ 40, regularParams2);
        mManager.add(/* tabId= */ 50, incognitoParams3);

        // Remove elements prior to closeAllIncognitoTabs to leave deleted markers in SparseArray.
        assertEquals(/* expected= */ regularParams1, mManager.remove(/* tabId= */ 20));
        assertEquals(/* expected= */ incognitoWebContentsParams, mManager.remove(/* tabId= */ 30));

        assertTrue(IncognitoTabHostUtils.doIncognitoTabsExist());
        IncognitoTabHostUtils.closeAllIncognitoTabs();

        assertFalse(IncognitoTabHostUtils.doIncognitoTabsExist());
        verify(incognitoParams1).destroy();
        verify(incognitoWebContentsParams, never()).destroy();
        verify(incognitoParams3).destroy();
        verify(regularParams1, never()).destroy();
        verify(regularParams2, never()).destroy();

        assertNull(mManager.remove(/* tabId= */ 10));
        assertNull(mManager.remove(/* tabId= */ 20));
        assertNull(mManager.remove(/* tabId= */ 30));
        assertNotNull(mManager.remove(/* tabId= */ 40));
        assertNull(mManager.remove(/* tabId= */ 50));
    }

    @Test
    public void testMultiProfileIncognitoTabScoping() {
        Profile.Natives profileNatives = mock(Profile.Natives.class);
        ProfileJni.setInstanceForTesting(profileNatives);

        Profile profileAOtr = mock(Profile.class);
        when(profileAOtr.isOffTheRecord()).thenReturn(true);
        Profile profileANonPrimaryOtr = mock(Profile.class);
        when(profileANonPrimaryOtr.isOffTheRecord()).thenReturn(true);
        Profile profileBOtr = mock(Profile.class);
        when(profileBOtr.isOffTheRecord()).thenReturn(true);
        Profile otherOtr = mock(Profile.class);
        when(otherOtr.isOffTheRecord()).thenReturn(true);

        AsyncTabParams profileAOtrTabParams =
                createMockAsyncTabParamsForProfile(/* isIncognito= */ true, profileAOtr);
        AsyncTabParams profileAOtrWebContentsParams =
                createMockAsyncTabParamsWithWebContents(/* isIncognito= */ true);
        when(profileNatives.fromWebContents(profileAOtrWebContentsParams.getWebContents()))
                .thenReturn(profileAOtr);
        AsyncTabParams profileBOtrTabParams =
                createMockAsyncTabParamsForProfile(/* isIncognito= */ true, profileBOtr);
        AsyncTabParams profileANonPrimaryOtrTabParams =
                createMockAsyncTabParamsForProfile(/* isIncognito= */ true, profileANonPrimaryOtr);

        mManager.add(/* tabId= */ 1, profileAOtrTabParams);
        mManager.add(/* tabId= */ 2, mRegularParams);
        mManager.add(/* tabId= */ 3, profileAOtrWebContentsParams);
        mManager.add(/* tabId= */ 4, profileBOtrTabParams);
        mManager.add(/* tabId= */ 5, profileANonPrimaryOtrTabParams);

        assertTrue(IncognitoTabHostUtils.doIncognitoTabsExistForProfile(profileAOtr));
        assertTrue(IncognitoTabHostUtils.doIncognitoTabsExistForProfile(profileANonPrimaryOtr));
        assertTrue(IncognitoTabHostUtils.doIncognitoTabsExistForProfile(profileBOtr));
        assertFalse(IncognitoTabHostUtils.doIncognitoTabsExistForProfile(otherOtr));
        assertFalse(IncognitoTabHostUtils.isIncognitoTabModelActive(profileAOtr));

        // Removing the Tab-backed entry leaves the WebContents-backed entry matching profileAOtr;
        // removing it then clears profileAOtr while keeping other OTR profiles true.
        mManager.remove(/* tabId= */ 1);
        assertTrue(IncognitoTabHostUtils.doIncognitoTabsExistForProfile(profileAOtr));
        mManager.remove(/* tabId= */ 3);
        assertFalse(IncognitoTabHostUtils.doIncognitoTabsExistForProfile(profileAOtr));
        assertTrue(IncognitoTabHostUtils.doIncognitoTabsExistForProfile(profileANonPrimaryOtr));
        assertTrue(IncognitoTabHostUtils.doIncognitoTabsExistForProfile(profileBOtr));
    }

    @Test
    public void testCloseAllIncognitoTabsForProfile_scopingAndSiblingOtrPreservation() {
        Profile.Natives profileNatives = mock(Profile.Natives.class);
        ProfileJni.setInstanceForTesting(profileNatives);

        Profile profileARegular = mock(Profile.class);
        Profile profileAOtr = mock(Profile.class);
        when(profileAOtr.isOffTheRecord()).thenReturn(true);
        when(profileAOtr.getOtrProfileId()).thenReturn(OtrProfileId.getPrimaryOtrProfileId());
        when(profileAOtr.getOriginalProfile()).thenReturn(profileARegular);

        Profile profileANonPrimaryOtr = mock(Profile.class);
        when(profileANonPrimaryOtr.isOffTheRecord()).thenReturn(true);
        when(profileANonPrimaryOtr.getOtrProfileId()).thenReturn(new OtrProfileId("cct::unique_1"));
        when(profileANonPrimaryOtr.getOriginalProfile()).thenReturn(profileARegular);

        Profile profileBRegular = mock(Profile.class);
        Profile profileBOtr = mock(Profile.class);
        when(profileBOtr.isOffTheRecord()).thenReturn(true);
        when(profileBOtr.getOtrProfileId()).thenReturn(OtrProfileId.getPrimaryOtrProfileId());
        when(profileBOtr.getOriginalProfile()).thenReturn(profileBRegular);

        AsyncTabParams profileAOtrTabParams =
                createMockAsyncTabParamsForProfile(/* isIncognito= */ true, profileAOtr);
        AsyncTabParams profileARegularTabParams =
                createMockAsyncTabParamsForProfile(/* isIncognito= */ false, profileARegular);
        AsyncTabParams profileAOtrWebContentsParams =
                createMockAsyncTabParamsWithWebContents(/* isIncognito= */ true);
        when(profileNatives.fromWebContents(profileAOtrWebContentsParams.getWebContents()))
                .thenReturn(profileAOtr);
        AsyncTabParams profileBOtrTabParams =
                createMockAsyncTabParamsForProfile(/* isIncognito= */ true, profileBOtr);
        AsyncTabParams profileANonPrimaryOtrTabParams =
                createMockAsyncTabParamsForProfile(/* isIncognito= */ true, profileANonPrimaryOtr);

        mManager.add(/* tabId= */ 1, profileAOtrTabParams);
        mManager.add(/* tabId= */ 2, profileARegularTabParams);
        mManager.add(/* tabId= */ 3, profileAOtrWebContentsParams);
        mManager.add(/* tabId= */ 4, profileBOtrTabParams);
        mManager.add(/* tabId= */ 5, profileANonPrimaryOtrTabParams);

        // Closing primary OTR closes only primary OTR entries for Profile A, preserving sibling
        // non-primary OTR entries under Profile A, Profile B, and regular entries.
        IncognitoTabHostUtils.closeAllIncognitoTabsForProfile(profileAOtr);

        verify(profileAOtrTabParams).destroy();
        verify(profileAOtrWebContentsParams).destroy();
        verify(profileANonPrimaryOtrTabParams, never()).destroy();
        verify(profileARegularTabParams, never()).destroy();
        verify(profileBOtrTabParams, never()).destroy();

        // Closing the regular profile closes remaining OTR entries under Profile A only.
        IncognitoTabHostUtils.closeAllIncognitoTabsOnInitForProfile(profileARegular);

        verify(profileANonPrimaryOtrTabParams).destroy();
        verify(profileARegularTabParams, never()).destroy();
        verify(profileBOtrTabParams, never()).destroy();
    }

    private AsyncTabParams createMockAsyncTabParamsForProfile(
            boolean isIncognito, Profile profile) {
        AsyncTabParams params =
                createMockAsyncTabParams(
                        /* isIncognitoBranded= */ isIncognito, /* isOffTheRecord= */ isIncognito);
        when(assertNonNull(params.getTabToReparent()).getProfile()).thenReturn(profile);
        return params;
    }

    private AsyncTabParams createMockAsyncTabParams(
            boolean isIncognitoBranded, boolean isOffTheRecord) {
        AsyncTabParams params = mock(AsyncTabParams.class);
        Tab tab = mock(Tab.class);
        when(params.getTabToReparent()).thenReturn(tab);
        when(tab.isIncognitoBranded()).thenReturn(isIncognitoBranded);
        when(tab.isOffTheRecord()).thenReturn(isOffTheRecord);
        return params;
    }

    private AsyncTabParams createMockAsyncTabParamsWithWebContents(boolean isIncognito) {
        AsyncTabParams params = mock(AsyncTabParams.class);
        WebContents webContents = mock(WebContents.class);
        when(params.getTabToReparent()).thenReturn(null);
        when(params.getWebContents()).thenReturn(webContents);
        when(webContents.isIncognito()).thenReturn(isIncognito);
        return params;
    }

    private AsyncTabParams createMockAsyncTabParamsWithNullTab() {
        AsyncTabParams params = mock(AsyncTabParams.class);
        when(params.getTabToReparent()).thenReturn(null);
        when(params.getWebContents()).thenReturn(null);
        return params;
    }
}
