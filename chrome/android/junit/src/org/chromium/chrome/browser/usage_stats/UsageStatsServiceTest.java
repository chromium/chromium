// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.usage_stats;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyList;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.MockitoAnnotations;
import org.robolectric.Robolectric;

import org.chromium.base.Callback;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.ActivityTabProvider;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.DestroyObserver;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabHidingType;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.TestActivity;
import org.chromium.url.JUnitTestGURLs;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link UsageStatsService}. */
@RunWith(BaseRobolectricTestRunner.class)
public class UsageStatsServiceTest {
    @Mock private UsageStatsBridge.Natives mBridgeNatives;
    @Mock private Profile mProfile;
    @Mock private PrefService mPrefService;
    @Mock private DigitalWellbeingClient mClient;
    @Mock private ActivityLifecycleDispatcher mLifecycleDispatcher;
    @Mock private Tab mTab;
    @Mock private TabContentManager mTabContentManager;

    private UsageStatsService mService;
    private AutoCloseable mCloseable;

    @Before
    public void setUp() {
        mCloseable = MockitoAnnotations.openMocks(this);
        UsageStatsBridgeJni.setInstanceForTesting(mBridgeNatives);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        ServiceLoaderUtil.setInstanceForTesting(DigitalWellbeingClient.class, mClient);

        // Mock basic bridge JNI calls.
        when(mBridgeNatives.init(any(), any())).thenReturn(1L);
        doAnswer(
                        invocation -> {
                            Callback<String[]> callback = invocation.getArgument(1);
                            callback.onResult(new String[0]);
                            return null;
                        })
                .when(mBridgeNatives)
                .getAllSuspensions(eq(1L), any());
        doAnswer(
                        invocation -> {
                            Callback<Map<String, String>> callback = invocation.getArgument(1);
                            callback.onResult(new HashMap<>());
                            return null;
                        })
                .when(mBridgeNatives)
                .getAllTokenMappings(eq(1L), any());

        // Mock event deletion JNI calls to avoid promise hangs.
        doAnswer(
                        invocation -> {
                            Callback<Boolean> callback = invocation.getArgument(1);
                            callback.onResult(true);
                            return null;
                        })
                .when(mBridgeNatives)
                .deleteAllEvents(eq(1L), any());
        doAnswer(
                        invocation -> {
                            Callback<Boolean> callback = invocation.getArgument(3);
                            callback.onResult(true);
                            return null;
                        })
                .when(mBridgeNatives)
                .deleteEventsInRange(eq(1L), anyLong(), anyLong(), any());
        doAnswer(
                        invocation -> {
                            Callback<Boolean> callback = invocation.getArgument(2);
                            callback.onResult(true);
                            return null;
                        })
                .when(mBridgeNatives)
                .deleteEventsWithMatchingDomains(eq(1L), any(), any());
    }

    @After
    public void tearDown() throws Exception {
        mCloseable.close();
    }

    private void createService() {
        mService = new UsageStatsService(mProfile);
    }

    @Test
    public void testOnAllHistoryDeleted_OptedIn_CallsClient() {
        when(mPrefService.getBoolean(Pref.USAGE_STATS_ENABLED)).thenReturn(true);
        createService();

        mService.onAllHistoryDeleted();

        verify(mClient).notifyAllHistoryCleared();
    }

    @Test
    public void testOnAllHistoryDeleted_OptedOut_DoesNotCallClient() {
        when(mPrefService.getBoolean(Pref.USAGE_STATS_ENABLED)).thenReturn(false);
        createService();

        mService.onAllHistoryDeleted();

        verify(mClient, never()).notifyAllHistoryCleared();
    }

    @Test
    public void testOnHistoryDeletedInRange_OptedIn_CallsClient() {
        when(mPrefService.getBoolean(Pref.USAGE_STATS_ENABLED)).thenReturn(true);
        createService();

        mService.onHistoryDeletedInRange(1000L, 2000L);

        verify(mClient).notifyHistoryDeletion(eq(1000L), anyLong());
    }

    @Test
    public void testOnHistoryDeletedInRange_OptedOut_DoesNotCallClient() {
        when(mPrefService.getBoolean(Pref.USAGE_STATS_ENABLED)).thenReturn(false);
        createService();

        mService.onHistoryDeletedInRange(1000L, 2000L);

        verify(mClient, never()).notifyHistoryDeletion(anyLong(), anyLong());
    }

    @Test
    public void testOnHistoryDeletedForDomains_OptedIn_CallsClient() {
        when(mPrefService.getBoolean(Pref.USAGE_STATS_ENABLED)).thenReturn(true);
        createService();

        mService.onHistoryDeletedForDomains(Arrays.asList("google.com", "chromium.org"));

        verify(mClient).notifyHistoryDeletion(Arrays.asList("google.com", "chromium.org"));
    }

    @Test
    public void testOnHistoryDeletedForDomains_OptedOut_DoesNotCallClient() {
        when(mPrefService.getBoolean(Pref.USAGE_STATS_ENABLED)).thenReturn(false);
        createService();

        mService.onHistoryDeletedForDomains(Arrays.asList("google.com", "chromium.org"));

        verify(mClient, never()).notifyHistoryDeletion(anyList());
    }

    @Test
    public void testDestroy_isIdempotentAndGuardsPostDestroyCalls() {
        when(mPrefService.getBoolean(Pref.USAGE_STATS_ENABLED)).thenReturn(true);
        createService();

        mService.destroy();
        mService.destroy();

        verify(mBridgeNatives, times(1)).destroy(1L);
        assertFalse(mService.getOptInState());
        mService.onAllHistoryDeleted();
        verify(mClient, never()).notifyAllHistoryCleared();

        UsageStatsBridge bridge = new UsageStatsBridge(mProfile, mService);
        bridge.destroy();
        assertTrue(bridge.isDestroyed());
        AtomicBoolean writeResult = new AtomicBoolean(true);
        bridge.deleteAllEvents(writeResult::set);
        assertFalse(writeResult.get());
        verify(mBridgeNatives, never()).deleteAllEvents(anyLong(), any());
    }

    @Test
    public void testDestroy_destroysObserverAndIgnoresOnHidden() {
        createService();
        Activity activity = Robolectric.buildActivity(TestActivity.class).get();
        ActivityTabProvider tabProvider = new ActivityTabProvider();
        doReturn(true).when(mTab).isInitialized();
        doReturn(new UserDataHost()).when(mTab).getUserDataHost();
        doReturn(JUnitTestGURLs.URL_1).when(mTab).getUrl();
        tabProvider.setForTesting(mTab);

        PageViewObserver observer =
                mService.createPageViewObserver(
                        activity, mLifecycleDispatcher, tabProvider, () -> mTabContentManager);
        ArgumentCaptor<DestroyObserver> captor = ArgumentCaptor.forClass(DestroyObserver.class);
        verify(mLifecycleDispatcher).register(captor.capture());

        mService.destroy();
        verify(mLifecycleDispatcher).unregister(captor.getValue());
        verify(mTab).removeObserver(observer);
        observer.onHidden(mTab, TabHidingType.ACTIVITY_HIDDEN);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mBridgeNatives, never()).addEvents(anyLong(), any(), any());
    }

    @Test
    public void testDestroy_unblocksReadsWaitingForInitialLoad() {
        doNothing().when(mBridgeNatives).getAllTokenMappings(eq(1L), any());
        doNothing().when(mBridgeNatives).getAllSuspensions(eq(1L), any());
        createService();
        var tokens = mService.getAllTrackedTokensAsync();
        var sites = mService.getAllSuspendedWebsitesAsync();

        mService.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(tokens.getResult().isEmpty());
        assertTrue(sites.getResult().isEmpty());
    }

    private PageViewObserver createObserver() {
        return mService.createPageViewObserver(
                Robolectric.buildActivity(TestActivity.class).get(),
                mLifecycleDispatcher,
                new ActivityTabProvider(),
                () -> mTabContentManager);
    }

    @Test
    public void testCreateObserver_skipsClosingActivityOrDestroyedService() {
        createService();
        when(mLifecycleDispatcher.isActivityFinishingOrDestroyed()).thenReturn(true);
        assertNull(createObserver());

        when(mLifecycleDispatcher.isActivityFinishingOrDestroyed()).thenReturn(false);
        mService.destroy();
        assertNull(createObserver());
        verify(mLifecycleDispatcher, never()).register(any());
    }

    @Test
    public void testActivityDestroyedFirst_removesObserverFromService() {
        createService();
        createObserver();
        ArgumentCaptor<DestroyObserver> captor = ArgumentCaptor.forClass(DestroyObserver.class);
        verify(mLifecycleDispatcher).register(captor.capture());

        captor.getValue().onDestroy();
        mService.destroy();

        verify(mLifecycleDispatcher, never()).unregister(any());
    }

    @Test
    public void testDestroy_skipsHistoryClearRetriesAndQueuedWrites() {
        doAnswer(
                        invocation -> {
                            Callback<List<WebsiteEventProtos.WebsiteEvent>> cb =
                                    invocation.getArgument(1);
                            cb.onResult(new ArrayList<>());
                            return null;
                        })
                .when(mBridgeNatives)
                .getAllEvents(eq(1L), any());
        AtomicReference<Callback<Boolean>> deleteCb = new AtomicReference<>();
        doAnswer(
                        invocation -> {
                            deleteCb.set(invocation.getArgument(1));
                            return null;
                        })
                .when(mBridgeNatives)
                .deleteAllEvents(eq(1L), any());
        createService();
        RobolectricUtil.runAllBackgroundAndUi();

        mService.onAllHistoryDeleted();
        RobolectricUtil.runAllBackgroundAndUi();
        AtomicBoolean tokenRejected = new AtomicBoolean();
        AtomicBoolean suspendRejected = new AtomicBoolean();
        mService.startTrackingWebsiteAsync("a.com").then((t) -> {}, (e) -> tokenRejected.set(true));
        mService.setWebsitesSuspendedAsync(Collections.singletonList("a.com"), true)
                .then((v) -> {}, (e) -> suspendRejected.set(true));

        mService.destroy();
        deleteCb.get().onResult(false);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(tokenRejected.get());
        assertTrue(suspendRejected.get());
        assertTrue(mService.startTrackingWebsiteAsync("b.com").isRejected());
        assertTrue(mService.stopTrackingTokenAsync("1").isRejected());
        assertTrue(
                mService.setWebsitesSuspendedAsync(Collections.singletonList("b.com"), true)
                        .isRejected());
        verify(mBridgeNatives, times(1)).deleteAllEvents(eq(1L), any());
        verify(mBridgeNatives, never()).setTokenMappings(anyLong(), any(), any(), any());
        verify(mBridgeNatives, never()).setSuspensions(anyLong(), any(), any());
    }

    @Test
    public void testDestroy_rejectsInFlightAndChainedWrites() {
        createService();
        RobolectricUtil.runAllBackgroundAndUi();

        // Leave the bridge write callbacks uninvoked to simulate native WeakPtr cancellation.
        var tokenWrite = mService.startTrackingWebsiteAsync("a.com");
        var firstSuspend =
                mService.setWebsitesSuspendedAsync(Collections.singletonList("a.com"), true);
        var secondSuspend =
                mService.setWebsitesSuspendedAsync(Collections.singletonList("b.com"), true);
        RobolectricUtil.runAllBackgroundAndUi();

        mService.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(tokenWrite.isRejected());
        assertTrue(firstSuspend.isRejected());
        assertTrue(secondSuspend.isRejected());
        verify(mBridgeNatives, times(1)).setTokenMappings(eq(1L), any(), any(), any());
        verify(mBridgeNatives, times(1)).setSuspensions(eq(1L), any(), any());
    }
}
