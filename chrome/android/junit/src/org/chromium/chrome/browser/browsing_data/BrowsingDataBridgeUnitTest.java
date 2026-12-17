// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browsing_data;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge.ArchivedTabsLeaseDelegate;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge.OnClearBrowsingDataListener;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;

/** Unit tests for {@link BrowsingDataBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class BrowsingDataBridgeUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private BrowsingDataBridge.Natives mBrowsingDataBridgeJni;
    @Mock private Profile mProfile;
    @Mock private Profile mOtrProfile;
    @Mock private ArchivedTabsLeaseDelegate mDelegate;
    @Mock private OnClearBrowsingDataListener mListener;
    @Mock private Destroyable mLease;

    private BrowsingDataBridge mBridge;

    @Before
    public void setUp() {
        BrowsingDataBridgeJni.setInstanceForTesting(mBrowsingDataBridgeJni);
        ServiceLoaderUtil.setInstanceForTesting(ArchivedTabsLeaseDelegate.class, mDelegate);
        mBridge = BrowsingDataBridge.getForProfile(mProfile);
    }

    @After
    public void tearDown() {
        ProfileManager.onProfileDestroyed(mProfile);
        ProfileManager.onProfileDestroyed(mOtrProfile);
    }

    @SuppressWarnings("unchecked")
    private Callback<@Nullable Destroyable> startClear(
            @Nullable OnClearBrowsingDataListener listener, int[] types) {
        clearInvocations(mDelegate, mBrowsingDataBridgeJni, mLease, mListener);
        mBridge.clearBrowsingData(listener, types, TimePeriod.ALL_TIME);
        ArgumentCaptor<Callback<@Nullable Destroyable>> onReady =
                ArgumentCaptor.forClass(Callback.class);
        verify(mDelegate).runWithArchivedTabsReady(eq(mProfile), onReady.capture());
        return onReady.getValue();
    }

    private OnClearBrowsingDataListener clearTabsWithLease(
            @Nullable OnClearBrowsingDataListener listener, int[] types) {
        Callback<@Nullable Destroyable> onReady = startClear(listener, types);
        verify(mBrowsingDataBridgeJni, never())
                .clearBrowsingData(any(), any(), any(), eq(TimePeriod.ALL_TIME), any(), any());
        onReady.onResult(mLease);
        ArgumentCaptor<OnClearBrowsingDataListener> wrapped =
                ArgumentCaptor.forClass(OnClearBrowsingDataListener.class);
        verify(mBrowsingDataBridgeJni)
                .clearBrowsingData(
                        eq(mProfile),
                        wrapped.capture(),
                        eq(types),
                        eq(TimePeriod.ALL_TIME),
                        any(),
                        any());
        verify(mLease, never()).destroy();
        return wrapped.getValue();
    }

    @Test
    public void testClearBrowsingData_skipsDelegateForNonTabsOrOtr() {
        int[] nonTabs = {BrowsingDataType.HISTORY, BrowsingDataType.CACHE};
        mBridge.clearBrowsingData(mListener, nonTabs, TimePeriod.LAST_HOUR);
        verify(mBrowsingDataBridgeJni)
                .clearBrowsingData(
                        eq(mProfile),
                        eq(mListener),
                        eq(nonTabs),
                        eq(TimePeriod.LAST_HOUR),
                        any(),
                        any());

        int[] tabs = {BrowsingDataType.TABS};
        when(mOtrProfile.isOffTheRecord()).thenReturn(true);
        BrowsingDataBridge.getForProfile(mOtrProfile)
                .clearBrowsingData(mListener, tabs, TimePeriod.ALL_TIME);
        verify(mBrowsingDataBridgeJni)
                .clearBrowsingData(
                        eq(mOtrProfile),
                        eq(mListener),
                        eq(tabs),
                        eq(TimePeriod.ALL_TIME),
                        any(),
                        any());
        verify(mDelegate, never()).runWithArchivedTabsReady(any(), any());
    }

    @Test
    public void testClearBrowsingData_holdsLeaseUntilClearedAndGuardsShutdown() {
        // Defers JNI until ready, destroys lease before listener.
        clearTabsWithLease(mListener, new int[] {BrowsingDataType.HISTORY, BrowsingDataType.TABS})
                .onBrowsingDataCleared();
        InOrder order = inOrder(mLease, mListener);
        order.verify(mLease).destroy();
        order.verify(mListener).onBrowsingDataCleared();

        // Null listener still destroys lease; null lease passes listener straight through.
        int[] tabs = {BrowsingDataType.TABS};
        clearTabsWithLease(null, tabs).onBrowsingDataCleared();
        verify(mLease).destroy();

        // Forwards excluded/ignored domains and releases lease on completion.
        String[] excludedDomains = {"excluded.com"};
        String[] ignoredDomains = {"ignored.com"};
        clearInvocations(mDelegate, mBrowsingDataBridgeJni, mLease, mListener);
        mBridge.clearBrowsingDataExcludingDomains(
                mListener, tabs, TimePeriod.ALL_TIME, excludedDomains, ignoredDomains);
        @SuppressWarnings("unchecked")
        ArgumentCaptor<Callback<@Nullable Destroyable>> onReady =
                ArgumentCaptor.forClass(Callback.class);
        verify(mDelegate).runWithArchivedTabsReady(eq(mProfile), onReady.capture());
        onReady.getValue().onResult(mLease);
        ArgumentCaptor<OnClearBrowsingDataListener> wrapped =
                ArgumentCaptor.forClass(OnClearBrowsingDataListener.class);
        verify(mBrowsingDataBridgeJni)
                .clearBrowsingData(
                        eq(mProfile),
                        wrapped.capture(),
                        eq(tabs),
                        eq(TimePeriod.ALL_TIME),
                        eq(excludedDomains),
                        eq(ignoredDomains));
        wrapped.getValue().onBrowsingDataCleared();
        verify(mLease).destroy();
        verify(mListener).onBrowsingDataCleared();

        startClear(mListener, tabs).onResult(null);
        verify(mBrowsingDataBridgeJni)
                .clearBrowsingData(
                        eq(mProfile),
                        eq(mListener),
                        eq(tabs),
                        eq(TimePeriod.ALL_TIME),
                        any(),
                        any());

        // Profile shutdown before ready destroys lease and skips JNI + listener.
        Callback<@Nullable Destroyable> shutdownReady = startClear(mListener, tabs);
        when(mProfile.shutdownStarted()).thenReturn(true);
        shutdownReady.onResult(mLease);
        verify(mLease).destroy();
        verify(mBrowsingDataBridgeJni, never())
                .clearBrowsingData(any(), any(), any(), eq(TimePeriod.ALL_TIME), any(), any());
        verify(mListener, never()).onBrowsingDataCleared();

        clearInvocations(mDelegate);
        mBridge.clearBrowsingData(mListener, tabs, TimePeriod.ALL_TIME);
        verify(mDelegate, never()).runWithArchivedTabsReady(any(), any());
        verify(mBrowsingDataBridgeJni, never())
                .clearBrowsingData(any(), any(), any(), eq(TimePeriod.ALL_TIME), any(), any());
    }
}
