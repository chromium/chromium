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
import static org.mockito.ArgumentMatchers.isNull;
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
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.autofill.AndroidAutofillAvailabilityStatus;
import org.chromium.chrome.browser.autofill.AutofillClientProviderUtils;
import org.chromium.chrome.browser.compositor.CompositorView;
import org.chromium.chrome.browser.compositor.CompositorViewHolder;
import org.chromium.chrome.browser.cookies.CookiesFetcher;
import org.chromium.chrome.browser.cookies.CookiesFetcherJni;
import org.chromium.chrome.browser.customtabs.CustomTabResumeManager;
import org.chromium.chrome.browser.customtabs.HiddenTabHolder.HiddenTab;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.price_tracking.PriceTrackingFeatures;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabAssociatedApp;
import org.chromium.chrome.browser.tab.TabCreationState;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateAttributes;
import org.chromium.chrome.browser.tab.TabStateAttributes.DirtinessState;
import org.chromium.chrome.browser.tab.TabStateAttributesRegistry;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.browser.tab.WebContentsState;
import org.chromium.chrome.browser.tabmodel.AsyncTabParams;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabPersistentStoreImpl;
import org.chromium.chrome.browser.tabmodel.TabRemover;
import org.chromium.chrome.browser.tabmodel.TabReparentingParams;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.WebContents;
import org.chromium.net.NetId;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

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
        when(env.sessionStateCryptor.restoreFromBundle(any())).thenReturn(true);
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
        when(env.sessionStateCryptor.restoreFromBundle(any())).thenReturn(false);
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
        when(env.sessionStateCryptor.restoreFromBundle(any())).thenReturn(false);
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
        when(env.sessionStateCryptor.restoreFromBundle(any())).thenReturn(true);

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
        when(env.sessionStateCryptor.restoreFromBundle(any())).thenReturn(true);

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
        // CustomTabActivityTabController#createTab is the only entrypoint that can correctly
        // handle IntentDataProvider#targetNetwork. As such, we expect it to always create a
        // WebContents, targeting that network, when a network is specified in the intent.
        // What does this mean? In practice, with the current code layout, we expect
        // CustomTabActivityTabFactory#createTab to
        // be called with a pre-existing WebContents. More specifically, we expect
        // WebContentsFactory#createWebContentsWithWarmRenderer, within
        // CustomTabActivityTabController#createTab to have handled that (for the reasons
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
    public void preservesTabReparentingParams_WhenFallbackCreatesWebContents() {
        Tab tab = env.prepareTransferredTab();
        env.saveTab(tab);
        when(env.tabModelOrchestrator.getCurrentTab()).thenReturn(null);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        assertEquals(env.tabFromFactory, env.tabProvider.getTab());
        assertTrue(AsyncTabParamsManagerSingleton.getInstance().hasParamsForTabId(tab.getId()));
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
    public void registerAndUnregisterActivityTabObserver_forwardsToRegistrar() {
        TabObserverRegistrar.CustomTabTabObserver observer =
                mock(TabObserverRegistrar.CustomTabTabObserver.class);
        mTabController.registerActivityTabObserver(observer);
        verify(env.tabObserverRegistrar).registerActivityTabObserver(observer);

        mTabController.unregisterActivityTabObserver(observer);
        verify(env.tabObserverRegistrar).unregisterActivityTabObserver(observer);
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
                spy(new CustomTabResumeManager(env.intentDataProvider, env.sessionStateCryptor));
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
        inOrder.verify(env.tabModelOrchestrator).destroyTabPersistentStore();
        inOrder.verify(env.tabFactory).releaseAppTabModelOrchestrator();
    }

    @Test
    public void retainTabsOnFinish_calledTwice_isIdempotent() {
        Tab realTab = env.prepareTab();
        setUpRegularTabModelForRetain(new ArrayList<>(List.of(realTab)));

        mTabController.retainTabsOnFinish();
        mTabController.retainTabsOnFinish();

        verify(env.tabModelOrchestrator, times(1)).saveState();
        verify(env.tabPersistencePolicy, times(1)).retireMetadataStateFileAsync();
        verify(env.tabModelOrchestrator, times(1)).destroyTabPersistentStore();
        verify(env.tabFactory, times(1)).releaseAppTabModelOrchestrator();
    }

    @Test
    public void retainTabsOnFinish_nullSelector_releasesOrchestratorWithoutSavingOrDeleting() {
        when(env.tabFactory.getTabModelSelectorIfInitialized()).thenReturn(null);

        mTabController.retainTabsOnFinish();

        verify(env.tabFactory).releaseAppTabModelOrchestrator();
        verify(env.tabModelOrchestrator, never()).saveState();
        verify(env.tabModelOrchestrator, never()).clearCurrentWindow();
        verify(env.tabModelOrchestrator, never()).destroyTabPersistentStore();
        verify(env.tabPersistencePolicy, never()).retireMetadataStateFileAsync();
        verify(env.tabPersistencePolicy, never()).deleteMetadataStateFileAsync();
    }

    @Test
    public void retainTabsOnFinish_uninitializedTabState_retiresAndReleasesWithoutSaving() {
        when(env.tabFactory.getTabModelSelectorIfInitialized()).thenReturn(env.tabModelSelector);
        when(env.tabModelSelector.isTabStateInitialized()).thenReturn(false);

        mTabController.retainTabsOnFinish();

        InOrder inOrder =
                inOrder(env.tabModelOrchestrator, env.tabPersistencePolicy, env.tabFactory);
        inOrder.verify(env.tabPersistencePolicy).retireMetadataStateFileAsync();
        inOrder.verify(env.tabModelOrchestrator).destroyTabPersistentStore();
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
        inOrder.verify(env.tabModelOrchestrator).destroyTabPersistentStore();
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
        inOrder.verify(env.tabModelOrchestrator).destroyTabPersistentStore();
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
        verify(env.tabModelOrchestrator).destroyTabPersistentStore();
        verify(env.tabFactory).releaseAppTabModelOrchestrator();
        verify(env.tabPersistencePolicy, never()).deleteMetadataStateFileAsync();
    }

    @Test
    public void closePlaceholderTabs_detachesObserversAndClosesOnlyPlaceholderTabs() {
        Tab realTab = env.prepareTab();
        Tab placeholderTab = env.prepareTab();
        AppTabsPlaceholder.mark(placeholderTab);
        List<Tab> tabs = new ArrayList<>(List.of(placeholderTab, realTab));
        TabRemover tabRemover = setUpRegularTabModelForRetain(tabs);

        mTabController.closePlaceholderTabs();

        InOrder inOrder = inOrder(env.tabObserverRegistrar, tabRemover);
        inOrder.verify(env.tabObserverRegistrar).removeObserversForTab(placeholderTab);
        inOrder.verify(tabRemover)
                .closeTabs(
                        eq(
                                TabClosureParams.closeTabs(List.of(placeholderTab))
                                        .allowUndo(false)
                                        .saveToTabRestoreService(false)
                                        .allowUnloadHandlers(false)
                                        .build()),
                        eq(false));
        verify(env.tabObserverRegistrar, never()).removeObserversForTab(realTab);
        assertEquals(List.of(realTab), tabs);
    }

    @Test
    public void closePlaceholderTabs_uninitializedOrNoPlaceholders_isNoOp() {
        when(env.tabFactory.getTabModelSelectorIfInitialized()).thenReturn(null);
        mTabController.closePlaceholderTabs();

        Tab realTab = env.prepareTab();
        TabRemover tabRemover = setUpRegularTabModelForRetain(new ArrayList<>(List.of(realTab)));
        mTabController.closePlaceholderTabs();

        verify(tabRemover, never()).closeTabs(any(), anyBoolean());
    }

    @Test
    public void saveState_onlyPlaceholderTab_skipsSaving() {
        Tab placeholderTab = env.prepareTab();
        AppTabsPlaceholder.mark(placeholderTab);
        setUpRegularTabModelForRetain(new ArrayList<>(List.of(placeholderTab)));

        mTabController.saveState();

        verify(env.tabModelOrchestrator, never()).saveState();
    }

    @Test
    public void saveState_withRealTab_savesState() {
        Tab realTab = env.prepareTab();
        setUpRegularTabModelForRetain(new ArrayList<>(List.of(realTab)));

        mTabController.saveState();

        verify(env.tabModelOrchestrator).saveState();
    }

    @Test
    public void adoptReparentedTabs_closesPlaceholderBeforeSavingState() {
        Tab placeholderTab = env.prepareTab();
        AppTabsPlaceholder.mark(placeholderTab);
        Tab movedTab = env.prepareTab();
        when(movedTab.getId()).thenReturn(10);
        when(movedTab.getParentId()).thenReturn(Tab.INVALID_TAB_ID);
        List<Tab> tabs = new ArrayList<>(List.of(placeholderTab, movedTab));
        TabRemover tabRemover = setUpRegularTabModelForRetain(tabs);
        when(env.tabModel.indexOf(movedTab)).thenReturn(1);
        when(env.tabModel.index()).thenReturn(0);

        mTabController.adoptReparentedTabs(List.of(movedTab), movedTab);

        InOrder inOrder = inOrder(env.tabModel, tabRemover, env.tabModelOrchestrator);
        inOrder.verify(env.tabModel).setIndex(1, TabSelectionType.FROM_USER);
        inOrder.verify(tabRemover).closeTabs(any(), eq(false));
        inOrder.verify(env.tabModelOrchestrator).saveState();
        assertEquals(List.of(movedTab), tabs);
    }

    @Test
    public void switcherOnlyLaunch_marksTabCreatedWithoutRendererOrSpareTab() {
        when(env.intentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        when(env.warmupManager.hasSpareTab(any(), anyBoolean())).thenReturn(true);
        env.resumeManager = mock(CustomTabResumeManager.class);
        when(env.resumeManager.getTabCreationMode(any(), anyInt()))
                .thenAnswer(inv -> inv.getArgument(1));
        mTabController = spy(env.createTabController());

        assertFalse(mTabController.shouldAllocateChildConnection());

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        assertEquals(env.tabFromFactory, env.tabProvider.getTab());
        assertTrue(AppTabsPlaceholder.is(env.tabFromFactory));
        verify(env.warmupManager, never()).takeSpareTab(any(), anyBoolean(), anyInt());
        verify(env.mWebContentsFactoryJni)
                .createWebContents(
                        /* profile= */ any(),
                        /* initiallyHidden= */ eq(true),
                        /* initializeRenderer= */ eq(false),
                        /* usesPlatformAutofill= */ eq(false),
                        /* targetNetwork= */ eq((long) NetId.INVALID),
                        any());
        verify(env.resumeManager, never())
                .maybeRestoreTab(any(), any(), any(), anyBoolean(), any(), any(), any());
        verify(env.resumeManager, never()).registerTabIfResumptionEnabled(any());
    }

    @Test
    public void switcherOnlyLaunch_marksEarlyCreatedTabAsPlaceholder() {
        env.warmUp();
        when(env.intentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);

        mTabController.setUpInitialTab(null);

        assertEquals(TabCreationMode.EARLY, env.tabProvider.getInitialTabCreationMode());
        assertTrue(AppTabsPlaceholder.is(env.tabProvider.getTab()));
    }

    @Test
    public void switcherOnlyLaunch_recreatedAfterRealTabShown_doesNotMarkNewTabAsPlaceholder() {
        // The saved state has no placeholder flag because a real tab was shown. Without a tab to
        // restore, the recreated activity falls back to creating a regular tab.
        env.saveTab(env.prepareTab());
        when(env.tabModelOrchestrator.getCurrentTab()).thenReturn(null);
        when(env.intentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        assertEquals(env.tabFromFactory, env.tabProvider.getTab());
        assertFalse(AppTabsPlaceholder.is(env.tabFromFactory));
    }

    @Test
    public void switcherOnlyLaunch_recreatedWhilePlaceholder_skipsRestoreAndDeletesMetadata() {
        // Even if stale persisted tab metadata exists on disk, recreating a switcher-only
        // placeholder activity must discard it and create a fresh placeholder instead of restoring
        // an unmarked tab.
        env.saveTab(env.prepareTab());
        Bundle savedInstanceState = new Bundle();
        savedInstanceState.putBoolean(
                CustomTabActivityTabController.KEY_IS_SWITCHER_ONLY_PLACEHOLDER, true);
        env.setSavedInstanceState(savedInstanceState);
        when(env.intentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);

        assertFalse(mTabController.shouldAllocateChildConnection());
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        verify(env.tabModelOrchestrator, never()).loadState(anyBoolean(), anyBoolean(), any());
        verify(env.tabModelOrchestrator, never()).restoreTabs(anyBoolean());
        verify(env.tabModelOrchestrator).clearCurrentWindow();
        verify(env.tabPersistencePolicy).deleteMetadataStateFileAsync();
        assertEquals(env.tabFromFactory, env.tabProvider.getTab());
        assertTrue(AppTabsPlaceholder.is(env.tabFromFactory));
    }

    @Test
    public void switcherOnlyLaunch_savesPlaceholderFlagOnlyWhilePlaceholderIsShown() {
        when(env.intentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);

        // Before the initial tab is created, the flag follows the launch mode.
        Bundle beforeTabState = new Bundle();
        mTabController.onSaveInstanceState(beforeTabState);
        assertTrue(
                beforeTabState.getBoolean(
                        CustomTabActivityTabController.KEY_IS_SWITCHER_ONLY_PLACEHOLDER));

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        Bundle placeholderState = new Bundle();
        mTabController.onSaveInstanceState(placeholderState);
        assertTrue(
                placeholderState.getBoolean(
                        CustomTabActivityTabController.KEY_IS_SWITCHER_ONLY_PLACEHOLDER));

        // After a real tab is shown, recreation restores it rather than a placeholder.
        env.changeTab(env.prepareTab());
        Bundle realTabState = new Bundle();
        mTabController.onSaveInstanceState(realTabState);
        assertFalse(
                realTabState.containsKey(
                        CustomTabActivityTabController.KEY_IS_SWITCHER_ONLY_PLACEHOLDER));
    }

    @Test
    public void regularLaunch_doesNotSavePlaceholderFlag() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        Bundle savedInstanceState = new Bundle();
        mTabController.onSaveInstanceState(savedInstanceState);
        assertFalse(
                savedInstanceState.containsKey(
                        CustomTabActivityTabController.KEY_IS_SWITCHER_ONLY_PLACEHOLDER));
    }

    @Test
    public void regularLaunch_doesNotMarkInitialTabAsPlaceholder() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        assertEquals(env.tabFromFactory, env.tabProvider.getTab());
        assertFalse(AppTabsPlaceholder.is(env.tabFromFactory));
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

    @Test
    public void selectTab_switchesToForegroundAndSavesState() {
        Tab tab = env.prepareTab();
        when(env.tabModel.indexOf(tab)).thenReturn(1);
        when(env.tabModel.index()).thenReturn(0);

        mTabController.selectTab(tab);

        verify(env.tabModel).setIndex(1, TabSelectionType.FROM_USER);
        verify(env.tabModelOrchestrator).saveState();
    }

    @Test
    public void selectTab_alreadySelected_isNoOp() {
        Tab tab = env.prepareTab();
        when(env.tabModel.indexOf(tab)).thenReturn(0);
        when(env.tabModel.index()).thenReturn(0);

        mTabController.selectTab(tab);

        verify(env.tabModel, never()).setIndex(anyInt(), anyInt());
        verify(env.tabModelOrchestrator, never()).saveState();
    }

    @Test
    public void selectTab_notInModel_isNoOp() {
        Tab tab = env.prepareTab();
        when(env.tabModel.indexOf(tab)).thenReturn(TabModel.INVALID_TAB_INDEX);

        mTabController.selectTab(tab);

        verify(env.tabModel, never()).setIndex(anyInt(), anyInt());
        verify(env.tabModelOrchestrator, never()).saveState();
    }

    @Test
    public void detachTabsForMove_entersReparentingModeDetachesAllAndClearsTabProvider() {
        Tab openerTab = env.prepareTab();
        Tab activeTab = env.prepareTab();
        env.tabProvider.setInitialTab(activeTab, TabCreationMode.DEFAULT);
        when(openerTab.isHidden()).thenReturn(true);
        when(activeTab.isHidden()).thenReturn(false);

        mTabController.detachTabsForMove(List.of(openerTab, activeTab));

        // Detaching via detachTabForReparenting(tab) before ReparentingTask#detach() prevents
        // TabModelSelector from falling back to TabRemover#removeTab() (which would call show() on
        // doomed sibling tabs). Observers must also be removed before hide() so
        // CustomTabObserver#onHidden() does not schedule a navigation-info capture on the departing
        // tab.
        InOrder order =
                inOrder(
                        env.tabModelSelector,
                        env.tabObserverRegistrar,
                        activeTab,
                        env.reparentingTask,
                        env.customTabObserver);
        order.verify(env.tabModelSelector).enterReparentingMode();
        order.verify(env.tabObserverRegistrar).removeObserversForTab(activeTab);
        order.verify(activeTab).hide(TabHidingType.CHANGED_TABS);
        order.verify(env.tabModelSelector).detachTabForReparenting(activeTab);
        order.verify(env.reparentingTask).detach();
        order.verify(env.customTabObserver).destroy();

        verify(openerTab, never()).hide(anyInt());
        verify(env.tabObserverRegistrar).removeObserversForTab(openerTab);
        verify(env.reparentingTask, times(2)).detach();
        verify(env.tabModelSelector).detachTabForReparenting(openerTab);
        verify(env.tabModelSelector).detachTabForReparenting(activeTab);
        assertNull(env.tabProvider.getTab());
        verify(openerTab, never()).show(anyInt());
        verify(activeTab, never()).show(anyInt());
        verify(openerTab, never()).destroy();
        verify(activeTab, never()).destroy();
    }

    @Test
    public void detachTabsForMove_emptyList_isNoOp() {
        mTabController.detachTabsForMove(List.of());

        verify(env.tabModelSelector, never()).enterReparentingMode();
        verify(env.reparentingTask, never()).detach();
    }

    @Test
    public void detachTabsForMove_removesClientDataHeaderObserver() {
        Tab tab = env.prepareTab();
        when(tab.getId()).thenReturn(1);
        when(tab.getParentId()).thenReturn(Tab.INVALID_TAB_ID);
        when(tab.isHidden()).thenReturn(true);
        when(env.tabModel.getCount()).thenReturn(1);
        when(env.tabModel.indexOf(tab)).thenReturn(0);
        when(env.tabModel.index()).thenReturn(0);

        mTabController.adoptReparentedTabs(List.of(tab), tab);
        verify(tab).addObserver(mTabObserverCaptor.capture());

        mTabController.detachTabsForMove(List.of(tab));

        verify(tab).removeObserver(mTabObserverCaptor.getValue());
    }

    @Test
    public void adoptReparentedTabs_attachesClearsExternalParentAddsSelectsAndSavesState() {
        Tab tab = env.prepareTab();
        when(tab.getId()).thenReturn(10);
        when(tab.getParentId()).thenReturn(99);
        View tabView = new View(ApplicationProvider.getApplicationContext());
        tabView.setFocusableInTouchMode(true);
        when(tab.getView()).thenReturn(tabView);
        when(env.tabModel.getCount()).thenReturn(1);
        when(env.tabModel.indexOf(tab)).thenReturn(1);
        when(env.tabModel.index()).thenReturn(0);

        mTabController.adoptReparentedTabs(List.of(tab), tab);

        verify(env.reparentingTask)
                .finish(env.compositorViewHolder, null, env.customTabDelegateFactory, null);
        verify(tab).setParentId(Tab.INVALID_TAB_ID);
        verify(mTabController, never()).updateIntentInTab(eq(tab), anyBoolean());
        verify(env.connection).setClientDataHeaderForNewTab(env.session, tab.getWebContents());
        verify(env.tabObserverRegistrar).registerTabObserver(env.customTabObserver);
        verify(env.tabObserverRegistrar).registerTabObserver(env.navigationEventObserver);
        verify(env.tabModel)
                .addTab(
                        tab,
                        1,
                        TabLaunchType.FROM_REPARENTING_BACKGROUND,
                        TabCreationState.LIVE_IN_BACKGROUND);
        verify(env.tabModel).setIndex(1, TabSelectionType.FROM_USER);
        verify(tab, never()).show(anyInt());
        assertTrue(tabView.isFocused());
        verify(env.tabModelOrchestrator).saveState();
    }

    @Test
    public void adoptReparentedTabs_multipleTabs_preservesInternalParentIdAndSelectsTarget() {
        Tab openerTab = env.prepareTab();
        Tab childTab = env.prepareTab();
        when(openerTab.getId()).thenReturn(10);
        when(openerTab.getParentId()).thenReturn(99);
        when(childTab.getId()).thenReturn(11);
        when(childTab.getParentId()).thenReturn(10);
        View openerView = new View(ApplicationProvider.getApplicationContext());
        openerView.setFocusableInTouchMode(true);
        when(openerTab.getView()).thenReturn(openerView);
        View childView = new View(ApplicationProvider.getApplicationContext());
        childView.setFocusableInTouchMode(true);
        when(childTab.getView()).thenReturn(childView);
        when(env.tabModel.getCount()).thenReturn(1, 2);
        when(env.tabModel.indexOf(childTab)).thenReturn(2);
        when(env.tabModel.index()).thenReturn(0);

        mTabController.adoptReparentedTabs(List.of(openerTab, childTab), childTab);

        verify(env.reparentingTask, times(2))
                .finish(env.compositorViewHolder, null, env.customTabDelegateFactory, null);
        verify(openerTab).setParentId(Tab.INVALID_TAB_ID);
        verify(childTab, never()).setParentId(anyInt());
        verify(env.tabModel)
                .addTab(
                        openerTab,
                        1,
                        TabLaunchType.FROM_REPARENTING_BACKGROUND,
                        TabCreationState.LIVE_IN_BACKGROUND);
        verify(env.tabModel)
                .addTab(
                        childTab,
                        2,
                        TabLaunchType.FROM_REPARENTING_BACKGROUND,
                        TabCreationState.LIVE_IN_BACKGROUND);
        verify(env.tabModel).setIndex(2, TabSelectionType.FROM_USER);
        assertFalse(openerView.isFocused());
        assertTrue(childView.isFocused());
        verify(env.tabModelOrchestrator).saveState();
    }

    @Test
    public void adoptReparentedTabs_withResumeManager_doesNotRegisterForResumption() {
        env.resumeManager = mock(CustomTabResumeManager.class);
        mTabController = spy(env.createTabController());
        Tab tab = env.prepareTab();
        when(tab.getId()).thenReturn(10);
        when(tab.getParentId()).thenReturn(Tab.INVALID_TAB_ID);
        when(env.tabModel.getCount()).thenReturn(1);
        when(env.tabModel.indexOf(tab)).thenReturn(1);
        when(env.tabModel.index()).thenReturn(0);

        mTabController.adoptReparentedTabs(List.of(tab), tab);

        verify(env.resumeManager, never()).registerTabIfResumptionEnabled(any());
        verify(env.resumeManager).requestFocus(tab);
    }

    @Test
    public void adoptReparentedTabs_alreadySelected_skipsRedundantSetIndex() {
        Tab tab = env.prepareTab();
        when(tab.getId()).thenReturn(10);
        when(tab.getParentId()).thenReturn(Tab.INVALID_TAB_ID);
        View tabView = new View(ApplicationProvider.getApplicationContext());
        tabView.setFocusableInTouchMode(true);
        when(tab.getView()).thenReturn(tabView);
        when(env.tabModel.getCount()).thenReturn(1);
        when(env.tabModel.indexOf(tab)).thenReturn(1);
        when(env.tabModel.index()).thenReturn(1);

        mTabController.adoptReparentedTabs(List.of(tab), tab);

        verify(env.tabModel, never()).setIndex(anyInt(), anyInt());
        verify(tab, never()).show(anyInt());
        assertTrue(tabView.isFocused());
        verify(env.tabModelOrchestrator).saveState();
    }

    @Test
    public void applyInitialTabBackground_detachesAndClearsBackgroundOnActivityDetach() {
        when(env.intentDataProvider.isTrustedIntent()).thenReturn(true);
        when(env.colorProvider.getInitialBackgroundColor()).thenReturn(Color.BLUE);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        Tab tab = env.tabProvider.getTab();
        assertNotNull(tab);
        View tabView = tab.getView();
        assertNotNull(tabView);
        assertTrue(tabView.getBackground() instanceof ColorDrawable);

        verify(tab, atLeastOnce()).addObserver(mTabObserverCaptor.capture());
        List<TabObserver> observers = new ArrayList<>(mTabObserverCaptor.getAllValues());
        for (TabObserver observer : observers) {
            observer.onActivityAttachmentChanged(tab, null);
        }

        assertNull(tabView.getBackground());
        for (TabObserver observer : observers) {
            verify(tab).removeObserver(observer);
        }
    }

    @Test
    public void applyInitialTabBackground_nullCompositorViewHolder_doesNotCrashOnFirstPaint() {
        when(env.intentDataProvider.isTrustedIntent()).thenReturn(true);
        when(env.colorProvider.getInitialBackgroundColor()).thenReturn(Color.BLUE);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        Tab tab = env.tabProvider.getTab();
        assertNotNull(tab);
        when(tab.isInitialized()).thenReturn(true);
        View tabView = tab.getView();
        assertNotNull(tabView);
        assertTrue(tabView.getBackground() instanceof ColorDrawable);

        env.compositorViewHolder = null;
        verify(tab, atLeastOnce()).addObserver(mTabObserverCaptor.capture());
        for (TabObserver observer : new ArrayList<>(mTabObserverCaptor.getAllValues())) {
            observer.didFirstVisuallyNonEmptyPaint(tab);
        }

        assertNull(tabView.getBackground());
    }

    @Test
    public void applyInitialTabBackground_reparentBeforeFrameSwap_clearsBackgroundAndDetaches() {
        when(env.intentDataProvider.isTrustedIntent()).thenReturn(true);
        when(env.colorProvider.getInitialBackgroundColor()).thenReturn(Color.BLUE);
        AtomicReference<Runnable> pendingRedrawCallback = new AtomicReference<>();
        env.compositorViewHolder =
                new CompositorViewHolder(env.activity, /* attrs= */ null) {
                    private final CompositorView mCompositorView =
                            new CompositorView(env.activity, /* host= */ this) {
                                @Override
                                public void surfaceRedrawNeededAsync(Runnable drawingFinished) {
                                    pendingRedrawCallback.set(drawingFinished);
                                }
                            };

                    @Override
                    public CompositorView getCompositorView() {
                        return mCompositorView;
                    }
                };

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        Tab tab = env.tabProvider.getTab();
        assertNotNull(tab);
        when(tab.isInitialized()).thenReturn(true);
        View tabView = tab.getView();
        assertNotNull(tabView);
        assertTrue(tabView.getBackground() instanceof ColorDrawable);

        verify(tab, atLeastOnce()).addObserver(mTabObserverCaptor.capture());
        List<TabObserver> observers = new ArrayList<>(mTabObserverCaptor.getAllValues());
        for (TabObserver observer : observers) {
            observer.didFirstVisuallyNonEmptyPaint(tab);
        }

        // Observer stays attached while awaiting the compositor frame swap.
        assertNotNull(pendingRedrawCallback.get());
        assertTrue(tabView.getBackground() instanceof ColorDrawable);
        verify(tab, never()).removeObserver(any());

        // Detaching before the frame swap must clear the background and unregister the observer.
        for (TabObserver observer : observers) {
            observer.onActivityAttachmentChanged(tab, null);
        }
        assertNull(tabView.getBackground());
        for (TabObserver observer : observers) {
            verify(tab).removeObserver(observer);
        }

        // Running the deferred callback after the source activity finishes is a safe no-op.
        env.activity.finish();
        pendingRedrawCallback.get().run();
        assertNull(tabView.getBackground());
        for (TabObserver observer : observers) {
            verify(tab, times(1)).removeObserver(observer);
        }
    }

    @Test
    public void runWhenTabViewAvailable_detachesOnActivityDetach() {
        when(env.intentDataProvider.isTrustedIntent()).thenReturn(true);
        when(env.colorProvider.getInitialBackgroundColor()).thenReturn(Color.RED);

        Tab savedTab = env.prepareTab();
        when(savedTab.getView()).thenReturn(null);
        env.saveTab(savedTab);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        verify(savedTab, atLeastOnce()).addObserver(mTabObserverCaptor.capture());
        List<TabObserver> observers = new ArrayList<>(mTabObserverCaptor.getAllValues());
        for (TabObserver observer : observers) {
            observer.onActivityAttachmentChanged(savedTab, null);
            verify(savedTab).removeObserver(observer);
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.LOAD_ALL_TABS_AT_STARTUP)
    public void
            restoreFrozenAppTab_loadAllTabsAtStartupDisabled_restoresLazyTabAddsSelectsAndSaves() {
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(
                /* isSignedInAndSyncEnabled= */ false);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(/* enabled= */ false);
        TabTestUtils.mockTabJni();

        when(env.tabModel.getCount()).thenReturn(1);
        when(env.tabModel.indexOf(any(Tab.class))).thenReturn(1);
        when(env.tabModel.index()).thenReturn(0);

        Tab restored =
                mTabController.restoreFrozenAppTab(
                        /* tabId= */ 42,
                        /* tabState= */ null,
                        "https://frozen42.example.com/",
                        "com.example.client");

        assertNotNull(restored);
        assertTrue(restored.isFrozen());
        assertEquals(42, restored.getId());
        assertEquals(Tab.INVALID_TAB_ID, restored.getParentId());
        assertEquals("com.example.client", TabAssociatedApp.getAppId(restored));
        verify(mTabController)
                .createRestoredAppTab(
                        any(Profile.class),
                        eq(42),
                        isNull(),
                        eq("https://frozen42.example.com/"),
                        /* deferContentView= */ eq(false),
                        eq("com.example.client"));
        verify(mTabController, never()).updateIntentInTab(eq(restored), anyBoolean());
        verify(env.tabObserverRegistrar).registerTabObserver(env.customTabObserver);
        verify(env.tabObserverRegistrar).registerTabObserver(env.navigationEventObserver);
        verify(env.tabModel)
                .addTab(
                        eq(restored),
                        eq(1),
                        eq(TabLaunchType.FROM_RESTORE),
                        eq(TabCreationState.FROZEN_FOR_LAZY_LOAD));
        verify(env.tabModel).setIndex(1, TabSelectionType.FROM_USER);
        verify(env.tabModelOrchestrator).saveState();
        restored.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.LOAD_ALL_TABS_AT_STARTUP)
    public void restoreFrozenAppTab_loadAllTabsAtStartupEnabled_defersContentViewAndSkipsResume() {
        env.resumeManager = mock(CustomTabResumeManager.class);
        mTabController = spy(env.createTabController());
        Tab restoredTab = env.prepareTab();
        doReturn(restoredTab)
                .when(mTabController)
                .createRestoredAppTab(
                        any(Profile.class),
                        eq(42),
                        isNull(),
                        eq("https://frozen42.example.com/"),
                        /* deferContentView= */ eq(true),
                        eq("com.example.client"));
        when(env.tabModel.getCount()).thenReturn(1);
        when(env.tabModel.indexOf(restoredTab)).thenReturn(1);
        when(env.tabModel.index()).thenReturn(0);

        Tab restored =
                mTabController.restoreFrozenAppTab(
                        /* tabId= */ 42,
                        /* tabState= */ null,
                        "https://frozen42.example.com/",
                        "com.example.client");

        assertEquals(restoredTab, restored);
        assertEquals("com.example.client", TabAssociatedApp.getAppId(restored));
        verify(restoredTab).setParentId(Tab.INVALID_TAB_ID);
        verify(env.resumeManager, never()).registerTabIfResumptionEnabled(any());
        verify(env.resumeManager).requestFocus(restoredTab);
        verify(env.tabModel)
                .addTab(
                        eq(restoredTab),
                        eq(1),
                        eq(TabLaunchType.FROM_RESTORE),
                        eq(TabCreationState.FROZEN_FOR_LAZY_LOAD));
        verify(env.tabModel).setIndex(1, TabSelectionType.FROM_USER);
        verify(env.tabModelOrchestrator).saveState();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.LOAD_ALL_TABS_AT_STARTUP)
    public void restoreFrozenAppTab_withValidTabState_usesFrozenOnRestoreAndClearsParentId() {
        PriceTrackingFeatures.setIsSignedInAndSyncEnabledForTesting(
                /* isSignedInAndSyncEnabled= */ false);
        PriceTrackingFeatures.setPriceAnnotationsEnabledForTesting(/* enabled= */ false);
        TabTestUtils.mockTabJni();

        TabState tabState = new TabState();
        tabState.parentId = 99;
        tabState.openerAppId = "com.stale.app";
        WebContentsState contentsState = mock(WebContentsState.class);
        when(contentsState.getMetadata())
                .thenReturn(
                        new WebContentsState.WebContentsStateMetadata(
                                "Title",
                                "https://frozen43.example.com/",
                                /* isOffTheRecord= */ false,
                                1));
        when(contentsState.getVirtualUrlFromState()).thenReturn("https://frozen43.example.com/");
        when(contentsState.getDisplayTitleFromState()).thenReturn("Title");
        tabState.contentsState = contentsState;

        when(env.tabModel.getCount()).thenReturn(1);
        when(env.tabModel.indexOf(any(Tab.class))).thenReturn(1);
        when(env.tabModel.index()).thenReturn(0);
        AtomicReference<Tab> addedTab = new AtomicReference<>();
        doAnswer(
                        inv -> {
                            addedTab.set(inv.getArgument(0));
                            return null;
                        })
                .when(env.tabModel)
                .addTab(any(Tab.class), anyInt(), anyInt(), anyInt());
        AtomicBoolean dirtyBeforeSetIndex = new AtomicBoolean();
        doAnswer(
                        inv -> {
                            Tab tab = addedTab.get();
                            assertNotNull(tab);
                            TabStateAttributes attrs =
                                    TabStateAttributesRegistry.getAttributesFor(
                                            tab, TabPersistentStoreImpl.class);
                            dirtyBeforeSetIndex.set(
                                    attrs != null
                                            && attrs.getDirtinessState() == DirtinessState.DIRTY);
                            return null;
                        })
                .when(env.tabModel)
                .setIndex(1, TabSelectionType.FROM_USER);

        Tab restored =
                mTabController.restoreFrozenAppTab(
                        /* tabId= */ 43,
                        tabState,
                        "https://frozen43.example.com/",
                        "com.example.client");

        assertNotNull(restored);
        assertTrue(restored.isFrozen());
        assertEquals(43, restored.getId());
        assertEquals(Tab.INVALID_TAB_ID, restored.getParentId());
        assertEquals("com.example.client", TabAssociatedApp.getAppId(restored));
        assertTrue(dirtyBeforeSetIndex.get());
        verify(contentsState).setFallbackUrlForRestorationFailure("https://frozen43.example.com/");
        verify(env.tabModel)
                .addTab(
                        eq(restored),
                        eq(1),
                        eq(TabLaunchType.FROM_RESTORE),
                        eq(TabCreationState.FROZEN_ON_RESTORE));
        verify(env.tabModel).setIndex(1, TabSelectionType.FROM_USER);
        verify(env.tabModelOrchestrator).saveState();
        restored.destroy();
    }

    @Test
    public void restoreFrozenAppTab_invalidPreconditions_returnsNull() {
        // Missing both TabState and fallback URL returns null.
        assertNull(
                mTabController.restoreFrozenAppTab(
                        /* tabId= */ 44,
                        /* tabState= */ null,
                        /* fallbackUrl= */ "",
                        "com.example.client"));

        // Shutting-down profile returns null.
        when(env.profileProvider.getOriginalProfile().shutdownStarted()).thenReturn(true);
        assertNull(
                mTabController.restoreFrozenAppTab(
                        /* tabId= */ 44,
                        /* tabState= */ null,
                        "https://frozen44.example.com/",
                        "com.example.client"));
        when(env.profileProvider.getOriginalProfile().shutdownStarted()).thenReturn(false);

        // Tab ID already live in regular TabModel returns null.
        Tab existingTab = mock(Tab.class);
        when(env.tabModel.getTabById(44)).thenReturn(existingTab);
        assertNull(
                mTabController.restoreFrozenAppTab(
                        /* tabId= */ 44,
                        /* tabState= */ null,
                        "https://frozen44.example.com/",
                        "com.example.client"));
        when(env.tabModel.getTabById(44)).thenReturn(null);

        // Off-the-record CCT returns null.
        when(env.intentDataProvider.isOffTheRecord()).thenReturn(true);
        assertNull(
                mTabController.restoreFrozenAppTab(
                        /* tabId= */ 44,
                        /* tabState= */ null,
                        "https://frozen44.example.com/",
                        "com.example.client"));

        verify(env.tabModel, never()).addTab(any(), anyInt(), anyInt(), anyInt());
        verify(env.tabModelOrchestrator, never()).saveState();
    }

    @Test
    public void finishNativeInitialization_skipsAddingEarlyTab_whenReparented() {
        env.warmUp();
        mTabController.setUpInitialTab(null);
        CustomTabActivityTabProvider.Observer observer =
                spy(new CustomTabActivityTabProvider.Observer() {});
        env.tabProvider.addObserver(observer);

        verify(env.tabFromFactory, atLeastOnce()).addObserver(mTabObserverCaptor.capture());
        List<TabObserver> observers = new ArrayList<>(mTabObserverCaptor.getAllValues());
        for (TabObserver obs : observers) {
            obs.onActivityAttachmentChanged(env.tabFromFactory, null);
        }

        for (TabObserver obs : observers) {
            verify(env.tabFromFactory, atLeastOnce()).removeObserver(obs);
        }
        verify(env.tabObserverRegistrar).removeObserversForTab(env.tabFromFactory);
        verify(env.customTabObserver).destroy();
        assertNull(env.tabProvider.getTab());
        verify(observer).onAllTabsClosed();

        clearInvocations(env.tabFactory);
        mTabController.finishNativeInitialization();

        verify(env.tabModel, never()).addTab(any(), anyInt(), anyInt(), anyInt());
        verify(env.tabFactory, never()).createTab(any(), any(), any());
        verify(env.tabModelSelector).markTabStateInitialized();
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void addTabNavigationObservers_registersPauseStateObserverAndRecordsCurrentFragment() {
        Tab tab = env.prepareTab();
        NavigationController navigationController = tab.getWebContents().getNavigationController();
        when(navigationController.getLastCommittedEntryIndex()).thenReturn(0);
        when(env.webContents.getLastCommittedUrl()).thenReturn(JUnitTestGURLs.TEXT_FRAGMENT_URL);

        CustomTabActivityTabController.addTabNavigationObservers(
                env.tabObserverRegistrar,
                env.customTabObserver,
                env.navigationEventObserver,
                tab,
                env.session);

        InOrder order = inOrder(env.tabObserverRegistrar);
        order.verify(env.tabObserverRegistrar)
                .registerTabObserver(
                        RealtimeEngagementSignalObserver.ScrollState.getPauseStateTabObserver());
        order.verify(env.tabObserverRegistrar).addObserversForTab(tab);
        verify(navigationController)
                .setEntryExtraData(
                        0,
                        RealtimeEngagementSignalObserver.ScrollState
                                .ENTRY_EXTRA_DATA_SIGNALS_PAUSED_KEY,
                        "1");
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void addTabNavigationObservers_marksCleanUrlUnpaused() {
        Tab tab = env.prepareTab();
        NavigationController navigationController = tab.getWebContents().getNavigationController();
        when(navigationController.getLastCommittedEntryIndex()).thenReturn(0);
        when(env.webContents.getLastCommittedUrl()).thenReturn(JUnitTestGURLs.HTTP_URL);

        CustomTabActivityTabController.addTabNavigationObservers(
                env.tabObserverRegistrar,
                env.customTabObserver,
                env.navigationEventObserver,
                tab,
                env.session);

        verify(navigationController)
                .setEntryExtraData(
                        0,
                        RealtimeEngagementSignalObserver.ScrollState
                                .ENTRY_EXTRA_DATA_SIGNALS_PAUSED_KEY,
                        "0");
    }

    @Test
    public void finishNativeInitialization_registersPauseStateObserverBeforeRestoringTabs() {
        Tab savedTab = env.prepareTab();
        env.saveTab(savedTab);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        InOrder order = inOrder(env.tabObserverRegistrar, env.tabModel, env.tabModelOrchestrator);
        order.verify(env.tabObserverRegistrar)
                .registerTabObserver(
                        RealtimeEngagementSignalObserver.ScrollState.getPauseStateTabObserver());
        order.verify(env.tabModel).addObserver(env.tabObserverRegistrar);
        order.verify(env.tabModelOrchestrator).restoreTabs(true);
    }
}
