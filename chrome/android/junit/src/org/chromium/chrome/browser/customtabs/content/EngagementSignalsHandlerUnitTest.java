// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.content;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.cc.mojom.RootScrollOffsetUpdateFrequency.ON_SCROLL_END;

import android.os.Bundle;

import androidx.browser.customtabs.CustomTabsSessionToken;
import androidx.browser.customtabs.EngagementSignalsCallback;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.UserDataHost;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.customtabs.CustomTabsConnection;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar.CustomTabTabObserver;
import org.chromium.chrome.browser.customtabs.features.TabInteractionRecorder;
import org.chromium.chrome.browser.privacy.settings.PrivacyPreferencesManagerImpl;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content.browser.GestureListenerManagerImpl;
import org.chromium.content.browser.RenderCoordinatesImpl;
import org.chromium.content_public.browser.GestureStateListener;
import org.chromium.content_public.browser.NavigationController;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.test.mock.MockWebContents;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

/** Unit tests for {@link EngagementSignalsHandler}. */
@RunWith(BaseRobolectricTestRunner.class)
public class EngagementSignalsHandlerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private CustomTabsSessionToken mSession;
    @Mock private EngagementSignalsCallback mCallback;
    @Mock private TabObserverRegistrar mTabObserverRegistrar;
    @Mock private TabObserverRegistrar mTabObserverRegistrar2;
    @Mock private PrivacyPreferencesManagerImpl mPrivacyPreferencesManager;
    @Mock private TabInteractionRecorder mTabInteractionRecorder;
    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;

    private EngagementSignalsHandler mEngagementSignalsHandler;
    private final SettableNonNullObservableSupplier<Boolean> mCrashUploadPermittedSupplier =
            ObservableSuppliers.createNonNull(false);

    @Before
    public void setUp() {
        PrivacyPreferencesManagerImpl.setInstanceForTesting(mPrivacyPreferencesManager);
        TabInteractionRecorder.setInstanceForTesting(mTabInteractionRecorder);
        lenient()
                .when(
                        mPrivacyPreferencesManager
                                .getUsageAndCrashReportingPermittedObservableSupplier())
                .thenReturn(mCrashUploadPermittedSupplier);
        when(mPrivacyPreferencesManager.isUsageAndCrashReportingPermitted())
                .thenAnswer(inv -> mCrashUploadPermittedSupplier.get());
        mCrashUploadPermittedSupplier.set(true);
        mEngagementSignalsHandler = new EngagementSignalsHandler(mSession);
    }

    @Test
    public void testCreatesObserver_SetCallbackFirst() {
        mEngagementSignalsHandler.setEngagementSignalsCallback(mCallback);
        assertNull(mEngagementSignalsHandler.getEngagementSignalsObserverForTesting());
        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar);
        assertNotNull(mEngagementSignalsHandler.getEngagementSignalsObserverForTesting());
    }

    @Test
    public void testCreatesObserver_SetCallbackLast() {
        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar);
        assertNull(mEngagementSignalsHandler.getEngagementSignalsObserverForTesting());
        mEngagementSignalsHandler.setEngagementSignalsCallback(mCallback);
        assertNotNull(mEngagementSignalsHandler.getEngagementSignalsObserverForTesting());
    }

    @Test
    public void testDoesNotCreateObserverIfReportingNotPermitted() {
        mCrashUploadPermittedSupplier.set(false);
        mEngagementSignalsHandler.setEngagementSignalsCallback(mCallback);
        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar);
        assertNull(mEngagementSignalsHandler.getEngagementSignalsObserverForTesting());
    }

    @Test
    public void testDisableReportingDestroysObserver() {
        mEngagementSignalsHandler.setEngagementSignalsCallback(mCallback);
        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar);
        assertTrue(mCrashUploadPermittedSupplier.hasObservers());

        mCrashUploadPermittedSupplier.set(false);
        verify(mCallback).onSessionEnded(eq(false), any(Bundle.class));
        assertNull(mEngagementSignalsHandler.getEngagementSignalsObserverForTesting());
    }

    @Test
    public void testCloseCustomTabDestroysEverything() {
        mEngagementSignalsHandler.setEngagementSignalsCallback(mCallback);
        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar);
        ArgumentCaptor<CustomTabTabObserver> tabObserver =
                ArgumentCaptor.forClass(CustomTabTabObserver.class);
        assertTrue(mCrashUploadPermittedSupplier.hasObservers());
        verify(mTabObserverRegistrar, times(2)).registerActivityTabObserver(tabObserver.capture());
        var observer = mEngagementSignalsHandler.getEngagementSignalsObserverForTesting();
        // Simulate closing custom tab.
        tabObserver.getValue().onAllTabsClosed();
        // Verify observers are removed.
        assertFalse(mCrashUploadPermittedSupplier.hasObservers());
        var tabObserverInHandler =
                tabObserver.getAllValues().stream()
                        .filter(o -> !o.equals(observer))
                        .findFirst()
                        .orElseThrow();
        verify(mTabObserverRegistrar).unregisterActivityTabObserver(tabObserverInHandler);
        assertNull(mEngagementSignalsHandler.getEngagementSignalsObserverForTesting());
    }

    @Test
    public void testDestroyTabDestroysEverything() {
        mEngagementSignalsHandler.setEngagementSignalsCallback(mCallback);
        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar);
        ArgumentCaptor<CustomTabTabObserver> tabObserver =
                ArgumentCaptor.forClass(CustomTabTabObserver.class);
        assertTrue(mCrashUploadPermittedSupplier.hasObservers());
        verify(mTabObserverRegistrar, times(2)).registerActivityTabObserver(tabObserver.capture());
        var observer = mEngagementSignalsHandler.getEngagementSignalsObserverForTesting();
        var tabObserverInHandler =
                tabObserver.getAllValues().stream()
                        .filter(o -> !o.equals(observer))
                        .findFirst()
                        .orElseThrow();
        tabObserverInHandler.onDestroyed(mTab);
        assertFalse(mCrashUploadPermittedSupplier.hasObservers());
        verify(mTabObserverRegistrar).unregisterActivityTabObserver(tabObserverInHandler);
        assertNull(mEngagementSignalsHandler.getEngagementSignalsObserverForTesting());
    }

    @Test
    public void testSetTabObserverRegistrarUnregistersPreviousObserver() {
        mEngagementSignalsHandler.setEngagementSignalsCallback(mCallback);
        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar);
        ArgumentCaptor<CustomTabTabObserver> tabObserver =
                ArgumentCaptor.forClass(CustomTabTabObserver.class);
        verify(mTabObserverRegistrar, times(2)).registerActivityTabObserver(tabObserver.capture());
        var observer = mEngagementSignalsHandler.getEngagementSignalsObserverForTesting();
        var tabObserverInHandler =
                tabObserver.getAllValues().stream()
                        .filter(o -> !o.equals(observer))
                        .findFirst()
                        .orElseThrow();

        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar2);
        verify(mTabObserverRegistrar).unregisterActivityTabObserver(tabObserverInHandler);
        assertNotNull(mEngagementSignalsHandler.getEngagementSignalsObserverForTesting());
    }

    @Test
    public void testNotifyTabWillCloseAndReopenWithSessionReuse() {
        mEngagementSignalsHandler.setEngagementSignalsCallback(mCallback);
        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar);
        mEngagementSignalsHandler.notifyTabWillCloseAndReopenWithSessionReuse();
        var observer = mEngagementSignalsHandler.getEngagementSignalsObserverForTesting();
        // #notifyTabWillCloseAndReopenWithSessionReuse should suspend #onSessionEnded signals.
        assertTrue(observer.getSuspendSessionEndedForTesting());
    }

    @Test
    public void testNotifyOpenInBrowser_tabHadUserInteraction() {
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mTabInteractionRecorder.didGetUserInteraction()).thenReturn(false);
        mEngagementSignalsHandler.setEngagementSignalsCallback(mCallback);
        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar);
        when(mTabInteractionRecorder.didGetUserInteraction()).thenReturn(true);

        var observer = mEngagementSignalsHandler.getEngagementSignalsObserverForTesting();
        assertFalse(observer.getDidGetUserInteractionForTesting());

        mEngagementSignalsHandler.notifyOpenInBrowser(mTab);

        assertTrue(observer.getDidGetUserInteractionForTesting());
    }

    @Test
    public void testNotifyOpenInBrowser_tabDidNotHaveUserInteraction() {
        when(mTab.getWebContents()).thenReturn(mWebContents);
        when(mTabInteractionRecorder.didGetUserInteraction()).thenReturn(false);
        mEngagementSignalsHandler.setEngagementSignalsCallback(mCallback);
        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar);
        when(mTabInteractionRecorder.didGetUserInteraction()).thenReturn(false);

        mEngagementSignalsHandler.notifyOpenInBrowser(mTab);

        var observer = mEngagementSignalsHandler.getEngagementSignalsObserverForTesting();
        assertFalse(observer.getDidGetUserInteractionForTesting());
    }

    @Test
    public void testReRegisteringCallbackAfterFragmentAndReplaceStateKeepsSignalsPaused() {
        CustomTabsConnection connection = mock(CustomTabsConnection.class);
        CustomTabsConnection.setInstanceForTesting(connection);
        GestureListenerManagerImpl gestureManager = mock(GestureListenerManagerImpl.class);
        RenderCoordinatesImpl renderCoordinates = mock(RenderCoordinatesImpl.class);
        GestureListenerManagerImpl.setInstanceForTesting(gestureManager);
        RenderCoordinatesImpl.setInstanceForTesting(renderCoordinates);
        when(renderCoordinates.getMaxVerticalScrollPixInt()).thenReturn(100);

        MockWebContents webContents = mock(MockWebContents.class);
        NavigationController navigationController = mock(NavigationController.class);
        when(webContents.getNavigationController()).thenReturn(navigationController);
        when(webContents.getLastCommittedUrl()).thenReturn(GURL.emptyGURL());
        when(mTab.getWebContents()).thenReturn(webContents);
        when(mTab.getUserDataHost()).thenReturn(new UserDataHost());

        doAnswer(
                        inv -> {
                            CustomTabTabObserver obs = inv.getArgument(0);
                            obs.onAttachedToInitialTab(mTab);
                            return null;
                        })
                .when(mTabObserverRegistrar)
                .registerActivityTabObserver(any());

        mEngagementSignalsHandler.setEngagementSignalsCallback(mCallback);
        mEngagementSignalsHandler.setTabObserverRegistrar(mTabObserverRegistrar);

        ArgumentCaptor<WebContentsObserver> wcObserverCaptor =
                ArgumentCaptor.forClass(WebContentsObserver.class);
        verify(webContents).addObserver(wcObserverCaptor.capture());

        // Navigate to fragment, then strip it via replaceState.
        NavigationHandle fragNav =
                NavigationHandle.createForTesting(
                        JUnitTestGURLs.TEXT_FRAGMENT_URL,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ false,
                        /* isRendererInitiated= */ false,
                        /* transition= */ 0,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false);
        fragNav.callDidFinishForTesting(JUnitTestGURLs.TEXT_FRAGMENT_URL);
        wcObserverCaptor.getValue().didFinishNavigationInPrimaryMainFrame(fragNav);

        NavigationHandle replaceStateNav =
                NavigationHandle.createForTesting(
                        JUnitTestGURLs.HTTP_URL,
                        /* isInPrimaryMainFrame= */ true,
                        /* isSameDocument= */ true,
                        /* isRendererInitiated= */ true,
                        /* transition= */ 0,
                        /* hasUserGesture= */ false,
                        /* isReload= */ false);
        replaceStateNav.callDidFinishForTesting(JUnitTestGURLs.HTTP_URL);
        wcObserverCaptor.getValue().didFinishNavigationInPrimaryMainFrame(replaceStateNav);

        // Client re-registers a new callback -> replacement observer must keep signals paused.
        EngagementSignalsCallback callback2 = mock(EngagementSignalsCallback.class);
        clearInvocations(gestureManager);
        mEngagementSignalsHandler.setEngagementSignalsCallback(callback2);

        ArgumentCaptor<GestureStateListener> listenerCaptor =
                ArgumentCaptor.forClass(GestureStateListener.class);
        verify(gestureManager, atLeastOnce())
                .addListener(listenerCaptor.capture(), eq(ON_SCROLL_END));
        GestureStateListener listener2 = listenerCaptor.getValue();
        listener2.onScrollStarted(0, 100, false);
        when(renderCoordinates.getScrollYPixInt()).thenReturn(50);
        listener2.onScrollOffsetOrExtentChanged(50, 100);
        listener2.onScrollEnded(50, 100);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(callback2, never()).onVerticalScrollEvent(anyBoolean(), any(Bundle.class));
        verify(callback2, never()).onGreatestScrollPercentageIncreased(anyInt(), any(Bundle.class));
    }
}
