// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.content;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import static org.mockito.AdditionalMatchers.not;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Intent;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.os.Bundle;
import android.view.View;

import androidx.test.core.app.ApplicationProvider;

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

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.autofill.AndroidAutofillAvailabilityStatus;
import org.chromium.chrome.browser.autofill.AutofillClientProviderUtils;
import org.chromium.chrome.browser.cookies.CookiesFetcher;
import org.chromium.chrome.browser.cookies.CookiesFetcherJni;
import org.chromium.chrome.browser.customtabs.CustomTabResumeManager;
import org.chromium.chrome.browser.customtabs.HiddenTabHolder.HiddenTab;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tabmodel.AsyncTabParams;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.browser.tabmodel.TabReparentingParams;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.content_public.browser.WebContents;
import org.chromium.net.NetId;

import java.util.ArrayList;
import java.util.List;

/** Tests for {@link CustomTabActivityTabController}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabActivityTabControllerUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final CustomTabActivityContentTestEnvironment env =
            new CustomTabActivityContentTestEnvironment();

    private CustomTabActivityTabController mTabController;

    @Mock private PrivacyPreferencesManagerImpl mPrivacyPreferencesManager;
    @Mock private UserPrefsJni mMockUserPrefsJni;

    @Mock private CookiesFetcher.Natives mCookiesFetcherJni;

    @Captor private ArgumentCaptor<TabObserver> mTabObserverCaptor;

    private static final long TEST_TARGET_NETWORK = 1000;

    @Before
    public void setUp() {
        when(env.intentDataProvider.getTargetNetwork()).thenReturn((long) NetId.INVALID);

        // Ensure the test can read the Autofill pref. Assume it's turned off by default.
        AutofillClientProviderUtils.setAutofillAvailabilityToUseForTesting(
                AndroidAutofillAvailabilityStatus.SETTING_TURNED_OFF);
        UserPrefsJni.setInstanceForTesting(mMockUserPrefsJni);
        doReturn(mock(PrefService.class)).when(mMockUserPrefsJni).get(any());

        mTabController = spy(env.createTabController());
        PrivacyPreferencesManagerImpl.setInstanceForTesting(mPrivacyPreferencesManager);

        CookiesFetcherJni.setInstanceForTesting(mCookiesFetcherJni);
    }

    @Test
    public void createsTabEarly_IfWarmUpIsFinished() {
        env.warmUp();
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertNotNull(env.tabProvider.getTab());
        assertEquals(TabCreationMode.EARLY, env.tabProvider.getInitialTabCreationMode());
    }

    // Some websites replace the tab with a new one.
    @Test
    public void returnsNewTab_IfTabChanges() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        mTabController.finishNativeInitialization();
        Tab newTab = env.prepareTab();
        env.changeTab(newTab);
        assertEquals(newTab, env.tabProvider.getTab());
    }

    @Test
    public void usesRestoredTab_IfAvailable() {
        Tab savedTab = env.prepareTab();
        env.saveTab(savedTab);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertEquals(savedTab, env.tabProvider.getTab());
        assertEquals(TabCreationMode.RESTORED, env.tabProvider.getInitialTabCreationMode());
    }

    @Test
    public void requestsFocusOnContentChanged_IfRestoredTabViewIsNull() {
        // A restored tab whose NativePage is still frozen (e.g. a PDF CCT recreated on rotation)
        // has no View yet. Initialization must not NPE in requestFocus() (crbug.com/568278676).
        Tab savedTab = env.prepareTab();
        when(savedTab.getView()).thenReturn(null);
        env.saveTab(savedTab);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertEquals(savedTab, env.tabProvider.getTab());
        verify(savedTab, atLeastOnce()).addObserver(mTabObserverCaptor.capture());
        List<TabObserver> observers = mTabObserverCaptor.getAllValues();

        // While the View is still null, onContentChanged() is a no-op that keeps observing.
        View view = new View(ApplicationProvider.getApplicationContext());
        view.setFocusableInTouchMode(true);
        notifyContentChanged(observers, savedTab);
        verify(savedTab, never()).removeObserver(any());
        assertFalse(view.isFocused());

        // Once the tab gains a View, focus should be requested on it and the observer removed.
        when(savedTab.getView()).thenReturn(view);
        notifyContentChanged(observers, savedTab);
        assertTrue(view.isFocused());
        verify(savedTab).removeObserver(any());
    }

    @Test
    public void setsBackgroundColorOnContentChanged_IfRestoredTabViewIsNull() {
        // prepareTabBackground() only runs for trusted CCTs with a non-transparent initial color.
        when(env.intentDataProvider.isTrustedIntent()).thenReturn(true);
        when(env.colorProvider.getInitialBackgroundColor()).thenReturn(Color.RED);

        // A restored tab whose NativePage is still frozen has no View yet; initialization must not
        // NPE when applying the initial background (crbug.com/568278676).
        Tab savedTab = env.prepareTab();
        when(savedTab.getView()).thenReturn(null);
        env.saveTab(savedTab);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertEquals(savedTab, env.tabProvider.getTab());
        verify(savedTab, atLeastOnce()).addObserver(mTabObserverCaptor.capture());
        List<TabObserver> observers = mTabObserverCaptor.getAllValues();

        // While the View is still null, onContentChanged() is a no-op that keeps observing.
        View view = new View(ApplicationProvider.getApplicationContext());
        notifyContentChanged(observers, savedTab);
        verify(savedTab, never()).removeObserver(any());
        assertNull(view.getBackground());

        // Once the tab gains a View, the initial background color should be applied to it. Both
        // deferred actions (requestFocus() and prepareTabBackground()) unregister their observer.
        when(savedTab.getView()).thenReturn(view);
        notifyContentChanged(observers, savedTab);
        assertTrue(view.getBackground() instanceof ColorDrawable);
        assertEquals(Color.RED, ((ColorDrawable) view.getBackground()).getColor());
        verify(savedTab, times(2)).removeObserver(any());
    }

    @Test
    public void setsInitialBackgroundColor_WhenIntentDataProviderIsTrusted() {
        assertNull(env.mIntent.getExtras());
        when(env.intentDataProvider.isTrustedIntent()).thenReturn(true);
        when(env.colorProvider.getInitialBackgroundColor()).thenReturn(Color.BLUE);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        Tab tab = env.tabProvider.getTab();
        assertNotNull(tab);
        View tabView = tab.getView();
        assertNotNull(tabView);
        assertTrue(tabView.getBackground() instanceof ColorDrawable);
        assertEquals(Color.BLUE, ((ColorDrawable) tabView.getBackground()).getColor());
    }

    @Test
    public void doesNotSetInitialBackgroundColor_WhenIntentDataProviderIsUntrusted() {
        when(env.connection.isFirstParty(any())).thenReturn(true);
        when(env.intentDataProvider.isTrustedIntent()).thenReturn(false);
        when(env.colorProvider.getInitialBackgroundColor()).thenReturn(Color.BLUE);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        Tab tab = env.tabProvider.getTab();
        assertNotNull(tab);
        View tabView = tab.getView();
        assertNotNull(tabView);
        assertNull(tabView.getBackground());
    }

    @Test
    public void unregistersDeferredViewObserver_IfRestoredTabDestroyedBeforeContentChanged() {
        Tab savedTab = env.prepareTab();
        when(savedTab.getView()).thenReturn(null);
        env.saveTab(savedTab);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        verify(savedTab, atLeastOnce()).addObserver(mTabObserverCaptor.capture());
        List<TabObserver> observers = mTabObserverCaptor.getAllValues();
        verify(savedTab, never()).removeObserver(any());

        // Destroying the tab before a View exists must unregister the deferred observer rather
        // than wait for an onContentChanged() that will never come.
        for (TabObserver observer : observers) {
            observer.onDestroyed(savedTab);
        }
        verify(savedTab).removeObserver(any());
    }

    private static void notifyContentChanged(List<TabObserver> observers, Tab tab) {
        for (TabObserver observer : observers) {
            observer.onContentChanged(tab);
        }
    }

    @Test
    public void usesRestoredTab_IfOffTheRecord_IfAvailable() {
        env.isOffTheRecord = true;
        Tab savedTab = env.prepareTab();
        env.saveTab(savedTab);
        when(env.cipherFactory.restoreFromBundle(any())).thenReturn(true);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertEquals(savedTab, env.tabProvider.getTab());
        assertEquals(TabCreationMode.RESTORED, env.tabProvider.getInitialTabCreationMode());
    }

    @Test
    public void doesntUseRestoredTab_IfOffTheRecord_NoCipherKey() {
        env.isOffTheRecord = true;
        Tab savedTab = env.prepareTab();
        env.saveTab(savedTab);
        when(env.cipherFactory.restoreFromBundle(any())).thenReturn(false);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertEquals(env.tabFromFactory, env.tabProvider.getTab());
        assertEquals(TabCreationMode.DEFAULT, env.tabProvider.getInitialTabCreationMode());
    }

    @Test
    public void usesRestoredTab_IfOffTheRecord_NoCipherKeyButTabAwaitsReparenting() {
        env.isOffTheRecord = true;
        Tab savedTab = env.prepareTab();
        env.saveTab(savedTab);
        mTabController = env.createTabController();
        when(env.intentDataProvider.isOffTheRecord()).thenReturn(true);
        when(env.cipherFactory.restoreFromBundle(any())).thenReturn(false);
        env.setOffTheRecordProfileExists(true);
        env.addTabAwaitingReparenting(savedTab);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        assertEquals(savedTab, env.tabProvider.getTab());
        assertEquals(TabCreationMode.RESTORED, env.tabProvider.getInitialTabCreationMode());
    }

    @Test
    public void doesntCreateTabAfterRestoreCookies_IfControllerDestroyed() {
        env.isOffTheRecord = true;
        mTabController = env.createTabController();
        when(env.intentDataProvider.isOffTheRecord()).thenReturn(true);
        when(env.cipherFactory.restoreFromBundle(any())).thenReturn(true);

        CookiesFetcher mockFetcher = mock(CookiesFetcher.class);
        mTabController.setCookiesFetcherForTesting(mockFetcher);

        mTabController.setUpInitialTab(null);
        clearInvocations(env.tabFactory);

        mTabController.finishNativeInitialization();
        ArgumentCaptor<Runnable> callbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mockFetcher).restoreCookies(callbackCaptor.capture());

        mTabController.destroy();
        callbackCaptor.getValue().run();

        verify(env.tabFactory, never()).createTab(any(), any(), any());
        verify(env.tabModel, never()).addTab(any(), anyInt(), anyInt(), anyInt());
    }

    /**
     * Sets up an off-the-record Custom Tab restored from a bundle with a cipher key, using a mock
     * {@link CookiesFetcher}, and returns that mock.
     */
    private CookiesFetcher setUpOffTheRecordRestoreWithCipherKey(Tab savedTab) {
        env.saveTab(savedTab);
        mTabController = env.createTabController();
        when(env.intentDataProvider.isOffTheRecord()).thenReturn(true);
        when(env.cipherFactory.restoreFromBundle(any())).thenReturn(true);

        CookiesFetcher mockFetcher = mock(CookiesFetcher.class);
        mTabController.setCookiesFetcherForTesting(mockFetcher);
        return mockFetcher;
    }

    @Test
    public void skipsCookieRestore_IfOffTheRecordTabAwaitsReparenting() {
        env.isOffTheRecord = true;
        Tab savedTab = env.prepareTab();
        CookiesFetcher mockFetcher = setUpOffTheRecordRestoreWithCipherKey(savedTab);
        env.setOffTheRecordProfileExists(true);
        env.addTabAwaitingReparenting(savedTab);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        verify(mockFetcher, never()).restoreCookies(any());
        assertEquals(savedTab, env.tabProvider.getTab());
        assertEquals(TabCreationMode.RESTORED, env.tabProvider.getInitialTabCreationMode());
    }

    @Test
    public void restoresCookies_IfProfileExistsButNoTabAwaitsReparenting() {
        // After process death, startup code may create the profile before
        // finishNativeInitialization(). The cookies must still be restored from the file.
        env.isOffTheRecord = true;
        Tab savedTab = env.prepareTab();
        CookiesFetcher mockFetcher = setUpOffTheRecordRestoreWithCipherKey(savedTab);
        env.setOffTheRecordProfileExists(true);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        ArgumentCaptor<Runnable> callbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mockFetcher).restoreCookies(callbackCaptor.capture());
        assertNull(env.tabProvider.getTab());

        callbackCaptor.getValue().run();
        assertEquals(savedTab, env.tabProvider.getTab());
    }

    @Test
    public void restoresCookies_IfTabAwaitingReparentingUsesAnotherProfile() {
        env.isOffTheRecord = true;
        Tab savedTab = env.prepareTab();
        CookiesFetcher mockFetcher = setUpOffTheRecordRestoreWithCipherKey(savedTab);
        env.setOffTheRecordProfileExists(true);
        Tab otherTab = env.prepareTab();
        when(otherTab.getId()).thenReturn(2);
        when(otherTab.getProfile()).thenReturn(mock(Profile.class));
        env.addTabAwaitingReparenting(otherTab);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        verify(mockFetcher).restoreCookies(any());
        assertNull(env.tabProvider.getTab());
    }

    @Test
    public void restoresCookies_IfProfileDoesNotExist() {
        env.isOffTheRecord = true;
        Tab savedTab = env.prepareTab();
        CookiesFetcher mockFetcher = setUpOffTheRecordRestoreWithCipherKey(savedTab);
        env.setOffTheRecordProfileExists(false);
        env.addTabAwaitingReparenting(savedTab);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        verify(mockFetcher).restoreCookies(any());
        assertNull(env.tabProvider.getTab());
    }

    @Test
    public void doesntCreateNewTab_IfRestored() {
        Tab savedTab = env.prepareTab();
        env.saveTab(savedTab);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        verify(env.tabFactory, never()).createTab(any(), any(), any());
    }

    @Test
    public void createsANewTabOnNativeInit_IfNoTabExists() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertEquals(env.tabFromFactory, env.tabProvider.getTab());
        assertEquals(TabCreationMode.DEFAULT, env.tabProvider.getInitialTabCreationMode());
    }

    @Test
    public void doesntCreateNewTabOnNativeInit_IfCreatedTabEarly() {
        env.warmUp();
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        clearInvocations(env.tabFactory);
        mTabController.finishNativeInitialization();
        verify(env.tabFactory, never()).createTab(any(), any(), any());
    }

    @Test
    public void addsEarlyCreatedTab_ToTabModel() {
        env.warmUp();
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        verify(env.tabModel).addTab(eq(env.tabFromFactory), anyInt(), anyInt(), anyInt());
    }

    @Test
    public void addsTabCreatedOnNativeInit_ToTabModel() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        verify(env.tabModel).addTab(eq(env.tabFromFactory), anyInt(), anyInt(), anyInt());
    }

    @Test
    public void usesHiddenTab_IfAvailable() {
        Tab hiddenTab = env.prepareHiddenTab();
        mTabController.setUpInitialTab(hiddenTab);
        mTabController.finishNativeInitialization();
        assertEquals(hiddenTab, env.tabProvider.getTab());
        assertEquals(TabCreationMode.HIDDEN, env.tabProvider.getInitialTabCreationMode());
    }

    @Test
    public void finishesReparentingHiddenTab() {
        Tab hiddenTab = env.prepareHiddenTab();
        mTabController.setUpInitialTab(hiddenTab);
        mTabController.finishNativeInitialization();
        verify(env.reparentingTask).finish(any(), any(), any(), any());
    }

    @Test
    public void usesWebContentsCreatedWithWarmRenderer_ByDefault() {
        WebContents webContents = mock(WebContents.class);
        when(env.mWebContentsFactoryJni.createWebContents(
                        /* profile= */ any(),
                        /* initiallyHidden= */ anyBoolean(),
                        /* initializeRenderer= */ eq(true),
                        /* usesPlatformAutofill= */ eq(false),
                        /* targetNetwork= */ anyLong(),
                        any()))
                .thenReturn(webContents);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertEquals(webContents, env.webContentsCaptor.getValue());
    }

    @Test
    public void usesWebContentsCreatedWithWarmRenderer_whenUsersOptInto3pAutofill() {
        AutofillClientProviderUtils.setAutofillAvailabilityToUseForTesting(
                AndroidAutofillAvailabilityStatus.AVAILABLE);
        WebContents webContents = mock(WebContents.class);
        when(env.mWebContentsFactoryJni.createWebContents(
                        /* profile= */ any(),
                        /* initiallyHidden= */ anyBoolean(),
                        /* initializeRenderer= */ eq(true),
                        /* usesPlatformAutofill= */ eq(true),
                        /* targetNetwork= */ anyLong(),
                        any()))
                .thenReturn(webContents);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertEquals(webContents, env.webContentsCaptor.getValue());
    }

    @Test
    public void propagatesTargetNetworkCorrectly_whenIntentDataProviderTargetsNetwork() {
        when(env.intentDataProvider.getTargetNetwork()).thenReturn(TEST_TARGET_NETWORK);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        verify(env.mWebContentsFactoryJni, never())
                .createWebContents(
                        /* profile= */ any(),
                        /* initiallyHidden= */ anyBoolean(),
                        /* initializeRenderer= */ eq(true),
                        /* usesPlatformAutofill= */ eq(false),
                        /* targetNetwork= */ not(eq(TEST_TARGET_NETWORK)),
                        any());
        verify(env.mWebContentsFactoryJni)
                .createWebContents(
                        /* profile= */ any(),
                        /* initiallyHidden= */ anyBoolean(),
                        /* initializeRenderer= */ eq(true),
                        /* usesPlatformAutofill= */ eq(false),
                        /* targetNetwork= */ eq(TEST_TARGET_NETWORK),
                        any());
    }

    @Test
    public void createsWebContentsFromScratch_whenIntentDataProviderTargetsNetwork() {
        WebContents webContents = mock(WebContents.class);
        when(env.intentDataProvider.getTargetNetwork()).thenReturn(TEST_TARGET_NETWORK);
        when(env.mWebContentsFactoryJni.createWebContents(
                        /* profile= */ any(),
                        /* initiallyHidden= */ anyBoolean(),
                        /* initializeRenderer= */ eq(true),
                        /* usesPlatformAutofill= */ eq(false),
                        /* targetNetwork= */ eq(TEST_TARGET_NETWORK),
                        any()))
                .thenReturn(webContents);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        // CustomTabActivityTabController#takeWebContents is the only entrypoint that can correctly
        // handle IntentDataProvider#targetNetwork. As such, we expect it to always create a
        // WebContents, targeting that network, when a network is specified in the intent.
        // What does this mean? In practice, with the current code layout, we expect
        // CustomTabActivityTabFactory#createTab to
        // be called with a pre-existing WebContents. More specifically, we expect
        // WebContentsFactory#createWebContentsWithWarmRenderer, within
        // CustomTabActivityTabController#takeWebContents to have handled that (for the reasons
        // stated above).
        // Note: This is a lot of ifs and poking into internal implementation details, which is
        // definitely not ideal. Unfortunately, this is the best we could come up to confirm that
        // IntentDataProvider#targetNetwork is being correctly handled.
        verify(env.tabFactory, never())
                .createTab(
                        /* webContents= */ eq(null),
                        /* delegateFactory= */ any(),
                        /* action= */ any());
        verify(env.tabFactory)
                .createTab(
                        /* webContents= */ eq(webContents),
                        /* delegateFactory= */ any(),
                        /* action= */ any());
        assertEquals(webContents, env.webContentsCaptor.getValue());
    }

    @Test
    public void usesTransferredWebContents_IfAvailable() {
        WebContents transferredWebcontents = env.prepareTransferredWebcontents();
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertEquals(transferredWebcontents, env.webContentsCaptor.getValue());
    }

    // This is important so that the tab doesn't get hidden, see ChromeActivity#onStopWithNative
    @Test
    public void clearsActiveTab_WhenStartsReparenting() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        mTabController.detachAndStartReparenting(new Intent(), new Bundle(), mock(Runnable.class));
        assertNull(env.tabProvider.getTab());
    }

    // Some websites replace the tab with a new one.
    @Test
    public void doesNotSetHeaderWhenIncognito() {
        doAnswer(
                        (mock) -> {
                            fail(
                                    "setClientDataHeaderForNewTab() should not be called for"
                                            + " incognito tabs");
                            return null;
                        })
                .when(env.connection)
                .setClientDataHeaderForNewTab(any(), any());
        env.isOffTheRecord = true;
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        mTabController.finishNativeInitialization();
        Tab tab = env.prepareTab();
        assertTrue(tab.isOffTheRecord());
    }

    @Test
    public void setsTabObserverRegistrarOnEngagementSignalsHandler() {
        var handler = mock(EngagementSignalsHandler.class);
        when(env.connection.getEngagementSignalsHandler(eq(env.session))).thenReturn(handler);
        when(mPrivacyPreferencesManager.isUsageAndCrashReportingPermitted()).thenReturn(true);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        verify(handler).setTabObserverRegistrar(env.tabObserverRegistrar);
    }

    @Test
    public void usesTabFromIntent_IfAvailable() {
        Tab tab = env.prepareTransferredTab();
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertEquals(tab, env.tabProvider.getTab());
    }

    @Test
    public void usesTabFromIntent_RunsFinalizeCallbackAndDetachesBeforeAddTab() {
        Tab tab = env.prepareTransferredTab();
        TabModelSelector sourceSelector = mock(TabModelSelector.class);
        Runnable finalizeCallback = mock(Runnable.class);
        AsyncTabParamsManagerSingleton.getInstance().remove(tab.getId());
        AsyncTabParamsManagerSingleton.getInstance()
                .add(
                        tab.getId(),
                        new TabReparentingParams(
                                tab,
                                sourceSelector,
                                /* shouldReload= */ false,
                                finalizeCallback,
                                /* recreationToken= */ AsyncTabParams.NO_RECREATION_TOKEN));
        doAnswer(
                        invocation -> {
                            Runnable callback = invocation.getArgument(3);
                            if (callback != null) callback.run();
                            return null;
                        })
                .when(env.reparentingTask)
                .finish(any(), any(), any(), any());

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        InOrder inOrder = inOrder(finalizeCallback, sourceSelector, env.tabModel);
        inOrder.verify(finalizeCallback).run();
        inOrder.verify(sourceSelector).detachTabForReparenting(tab);
        inOrder.verify(env.tabModel).addTab(eq(tab), anyInt(), anyInt(), anyInt());
    }

    @Test
    public void usesTabFromIntent_TakesPrecedenceOverRestoredTab() {
        Tab transferredTab = env.prepareTransferredTab();
        when(transferredTab.getLaunchType()).thenReturn(TabLaunchType.FROM_RESTORE);
        env.mIntent.putExtra(IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, true);
        env.mIntent.putExtra(CustomTabResumeManager.EXTRA_EMBEDDER_TAB_ID, "session-1");
        env.mIntent.putExtra(CustomTabResumeManager.EXTRA_RESTORE_TAB, true);
        when(env.intentDataProvider.getEmbedderTabId()).thenReturn("session-1");
        when(env.intentDataProvider.isRestoreTabRequested()).thenReturn(true);
        doAnswer(
                        invocation -> {
                            when(env.intentDataProvider.getEmbedderTabId()).thenReturn(null);
                            when(env.intentDataProvider.isRestoreTabRequested()).thenReturn(false);
                            return null;
                        })
                .when(env.intentDataProvider)
                .clearResumptionExtras();
        when(env.connection.getClientPackageNameForSession(env.session))
                .thenReturn("com.example.app");

        Tab hiddenTab = env.prepareTab();
        doReturn(
                        new HiddenTab(
                                hiddenTab,
                                env.tabObserverRegistrar,
                                env.customTabObserver,
                                env.navigationEventObserver,
                                CustomTabActivityContentTestEnvironment.INITIAL_URL))
                .when(env.connection)
                .takeHiddenTab(any(), any(), any());

        Tab restoredTab = env.prepareTab();
        env.resumeManager =
                spy(new CustomTabResumeManager(env.intentDataProvider, env.cipherFactory));
        doReturn(restoredTab)
                .when(env.resumeManager)
                .maybeRestoreTab(
                        any(), any(), any(), anyBoolean(), any(), any(), eq("com.example.app"));
        mTabController = env.createTabController();

        HiddenTab takenHiddenTab =
                CustomTabActivityTabController.takeHiddenTab(env.intentDataProvider);
        mTabController.setUpInitialTab(takenHiddenTab != null ? takenHiddenTab.tab : null);
        mTabController.finishNativeInitialization();

        assertNull(takenHiddenTab);
        verify(env.connection, never()).takeHiddenTab(any(), any(), any());
        assertEquals(transferredTab, env.tabProvider.getTab());
        assertEquals(TabCreationMode.EARLY, env.tabProvider.getInitialTabCreationMode());
        assertFalse(
                AsyncTabParamsManagerSingleton.getInstance()
                        .hasParamsForTabId(transferredTab.getId()));
        assertTrue(
                env.mIntent.getBooleanExtra(IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, false));
        assertFalse(env.mIntent.hasExtra(CustomTabResumeManager.EXTRA_EMBEDDER_TAB_ID));
        assertFalse(env.mIntent.hasExtra(CustomTabResumeManager.EXTRA_RESTORE_TAB));
        assertFalse(CustomTabResumeManager.shouldCreateTabResumeManager(env.intentDataProvider));
        assertFalse(CustomTabResumeManager.isTabResumptionRequested(env.intentDataProvider));
        verify(env.resumeManager, never())
                .maybeRestoreTab(any(), any(), any(), anyBoolean(), any(), any(), any());
    }

    @Test
    public void doesNotUseTabFromIntent_IfNotInAsyncParamsManager() {
        Tab tab = env.prepareTransferredTab();
        AsyncTabParamsManagerSingleton.getInstance().remove(tab.getId());
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertNotEquals(tab, env.tabProvider.getTab());
    }

    // If the Activity has been recreated, ignore the Tab ID provided in the Intent -- the Tab will
    // be restored using a different mechanism. See crbug.com/448865648.
    @Test
    public void doesNotUseTabFromIntent_IfActivityRecreated() {
        env.prepareTransferredTab();
        Tab savedTab = env.prepareTab();
        env.saveTab(savedTab);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertEquals(savedTab, env.tabProvider.getTab());
        assertEquals(TabCreationMode.RESTORED, env.tabProvider.getInitialTabCreationMode());
    }

    @Test
    public void getTabCount_noTabs() {
        when(env.tabModel.getCount()).thenReturn(0);
        assertEquals(0, mTabController.getTabCount());
    }

    @Test
    public void getTabCount_oneTab() {
        when(env.tabModel.getCount()).thenReturn(1);
        assertEquals(1, mTabController.getTabCount());
    }

    @Test
    public void getTabCount_multipleTabs() {
        when(env.tabModel.getCount()).thenReturn(5);
        assertEquals(5, mTabController.getTabCount());
    }

    @Test
    public void updatesIntentInTab_WhenNotWebapp() {
        env.warmUp();
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertNotNull(env.tabProvider.getTab());

        verify(mTabController).updateIntentInTab(eq(env.tabProvider.getTab()), eq(true));
        // Verify that RedirectHandlerTabHelper did not need to ask the tab if it was a custom tab.
        verify(env.tabFromFactory, never()).isCustomTab();
    }

    @Test
    public void doesNotUpdateIntentInTab_WhenIsWebapp() {
        env.warmUp();
        when(env.intentDataProvider.getActivityType()).thenReturn(ActivityType.WEBAPP);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertNotNull(env.tabProvider.getTab());

        verify(mTabController, never()).updateIntentInTab(any(), anyBoolean());
    }

    @Test
    public void restoresAllTabsInOrder_WhenMultipleTabsSaved() {
        Tab openerTab = env.prepareTab();
        when(openerTab.getId()).thenReturn(101);
        when(openerTab.getParentId()).thenReturn(Tab.INVALID_TAB_ID);
        Tab childTab = env.prepareTab();
        when(childTab.getId()).thenReturn(102);
        when(childTab.getParentId()).thenReturn(101);

        env.saveTab(childTab);
        when(env.tabModel.iterator()).thenAnswer(inv -> List.of(openerTab, childTab).iterator());
        when(env.tabModel.getTabById(101)).thenReturn(openerTab);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        verify(env.tabModelOrchestrator).loadState(false, false, null);
        verify(env.tabModelOrchestrator).restoreTabs(true);
        assertEquals(childTab, env.tabProvider.getTab());
        verify(mTabController).updateIntentInTab(eq(openerTab), eq(true));
        verify(mTabController, never()).updateIntentInTab(eq(childTab), anyBoolean());
    }

    @Test
    public void retainTabsOnFinish_savesRetiresAndReleasesAppTabModelOrchestrator() {
        Tab realTab = env.prepareTab();
        setUpRegularTabModelForRetain(new ArrayList<>(List.of(realTab)));

        mTabController.retainTabsOnFinish();

        InOrder inOrder =
                inOrder(env.tabModelOrchestrator, env.tabPersistencePolicy, env.tabFactory);
        inOrder.verify(env.tabModelOrchestrator).saveState();
        inOrder.verify(env.tabPersistencePolicy).retireMetadataStateFileAsync();
        inOrder.verify(env.tabFactory).releaseAppTabModelOrchestrator();
    }

    @Test
    public void retainTabsOnFinish_nullSelector_releasesOrchestratorWithoutSavingOrDeleting() {
        when(env.tabFactory.getTabModelSelectorIfInitialized()).thenReturn(null);

        mTabController.retainTabsOnFinish();

        verify(env.tabFactory).releaseAppTabModelOrchestrator();
        verify(env.tabModelOrchestrator, never()).saveState();
        verify(env.tabModelOrchestrator, never()).clearCurrentWindow();
        verify(env.tabPersistencePolicy, never()).retireMetadataStateFileAsync();
        verify(env.tabPersistencePolicy, never()).deleteMetadataStateFileAsync();
    }

    @Test
    public void retainTabsOnFinish_uninitializedTabState_retiresAndReleasesWithoutSaving() {
        when(env.tabFactory.getTabModelSelectorIfInitialized()).thenReturn(env.tabModelSelector);
        when(env.tabModelSelector.isTabStateInitialized()).thenReturn(false);

        mTabController.retainTabsOnFinish();

        InOrder inOrder = inOrder(env.tabPersistencePolicy, env.tabFactory);
        inOrder.verify(env.tabPersistencePolicy).retireMetadataStateFileAsync();
        inOrder.verify(env.tabFactory).releaseAppTabModelOrchestrator();
        verify(env.tabModelOrchestrator, never()).saveState();
        verify(env.tabModelOrchestrator, never()).clearCurrentWindow();
        verify(env.tabPersistencePolicy, never()).deleteMetadataStateFileAsync();
    }

    @Test
    public void retainTabsOnFinish_onlyPlaceholderTab_deletesMetadataInsteadOfRetiring() {
        Tab placeholderTab = env.prepareTab();
        AppTabsPlaceholder.mark(placeholderTab);
        List<Tab> tabs = new ArrayList<>(List.of(placeholderTab));
        TabRemover tabRemover = setUpRegularTabModelForRetain(tabs);

        mTabController.retainTabsOnFinish();

        verify(tabRemover)
                .closeTabs(
                        eq(
                                TabClosureParams.closeTabs(List.of(placeholderTab))
                                        .allowUndo(false)
                                        .saveToTabRestoreService(false)
                                        .allowUnloadHandlers(false)
                                        .build()),
                        eq(false));
        InOrder inOrder =
                inOrder(env.tabModelOrchestrator, env.tabPersistencePolicy, env.tabFactory);
        inOrder.verify(env.tabModelOrchestrator).clearCurrentWindow();
        inOrder.verify(env.tabPersistencePolicy).deleteMetadataStateFileAsync();
        inOrder.verify(env.tabFactory).releaseAppTabModelOrchestrator();
        verify(env.tabModelOrchestrator, never()).saveState();
        verify(env.tabPersistencePolicy, never()).retireMetadataStateFileAsync();
    }

    @Test
    public void retainTabsOnFinish_stripsPlaceholderAndRetiresRealTabs() {
        Tab realTab = env.prepareTab();
        Tab placeholderTab = env.prepareTab();
        AppTabsPlaceholder.mark(placeholderTab);
        List<Tab> tabs = new ArrayList<>(List.of(realTab, placeholderTab));
        TabRemover tabRemover = setUpRegularTabModelForRetain(tabs);

        mTabController.retainTabsOnFinish();

        verify(tabRemover)
                .closeTabs(
                        eq(
                                TabClosureParams.closeTabs(List.of(placeholderTab))
                                        .allowUndo(false)
                                        .saveToTabRestoreService(false)
                                        .allowUnloadHandlers(false)
                                        .build()),
                        eq(false));
        InOrder inOrder =
                inOrder(env.tabModelOrchestrator, env.tabPersistencePolicy, env.tabFactory);
        inOrder.verify(env.tabModelOrchestrator).saveState();
        inOrder.verify(env.tabPersistencePolicy).retireMetadataStateFileAsync();
        inOrder.verify(env.tabFactory).releaseAppTabModelOrchestrator();
        verify(env.tabModelOrchestrator, never()).clearCurrentWindow();
        verify(env.tabPersistencePolicy, never()).deleteMetadataStateFileAsync();
    }

    @Test
    public void retainTabsOnFinish_onlyRealTabs_retiresWithoutClosing() {
        Tab realTab = env.prepareTab();
        List<Tab> tabs = new ArrayList<>(List.of(realTab));
        TabRemover tabRemover = setUpRegularTabModelForRetain(tabs);

        mTabController.retainTabsOnFinish();

        verify(tabRemover, never()).closeTabs(any(), anyBoolean());
        verify(env.tabModelOrchestrator).saveState();
        verify(env.tabPersistencePolicy).retireMetadataStateFileAsync();
        verify(env.tabFactory).releaseAppTabModelOrchestrator();
        verify(env.tabPersistencePolicy, never()).deleteMetadataStateFileAsync();
    }

    private TabRemover setUpRegularTabModelForRetain(List<Tab> tabs) {
        when(env.tabFactory.getTabModelSelectorIfInitialized()).thenReturn(env.tabModelSelector);
        when(env.tabModelSelector.isTabStateInitialized()).thenReturn(true);
        TabRemover tabRemover = mock(TabRemover.class);
        when(env.tabModel.getTabRemover()).thenReturn(tabRemover);
        when(env.tabModel.iterator()).thenAnswer(inv -> new ArrayList<>(tabs).iterator());
        when(env.tabModel.getCount()).thenAnswer(inv -> tabs.size());
        doAnswer(
                        inv -> {
                            TabClosureParams params = inv.getArgument(0);
                            if (params.tabs != null) {
                                tabs.removeAll(params.tabs);
                            }
                            return null;
                        })
                .when(tabRemover)
                .closeTabs(any(), anyBoolean());
        return tabRemover;
    }
}
