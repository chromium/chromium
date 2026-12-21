// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel.undo;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.CallbackUtils;
import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tabmodel.StubTabModel;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.undo.UndoBarCallbackHost.UndoBarCallback;

import java.util.Collections;

/** Unit tests for {@link UndoBarCallbackHost}. */
@RunWith(BaseRobolectricTestRunner.class)
public class UndoBarCallbackHostUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private TabModel mTabModel;
    @Mock private UndoBarCallback mCallback1;
    @Mock private UndoBarCallback mCallback2;
    @Mock private Runnable mCleanupRunnable;

    private UserDataHost mUserDataHost;

    @Before
    public void setUp() {
        mUserDataHost = new UserDataHost();
    }

    @Test
    public void testAddRemoveHasAndDispatch_ownershipAndLifecycle() {
        when(mTabModel.getUserDataHost()).thenReturn(mUserDataHost);
        assertFalse(UndoBarCallbackHost.hasCallbacks(mTabModel));
        assertNull(mUserDataHost.getUserData(UndoBarCallbackHost.class));

        UndoBarCallbackHost.addCallback(mTabModel, mCallback1);
        assertTrue(UndoBarCallbackHost.hasCallbacks(mTabModel));

        UndoBarCallbackHost.addCallback(mTabModel, mCallback2);
        assertTrue(UndoBarCallbackHost.hasCallbacks(mTabModel));
        when(mCallback2.onUndoableClosure(any())).thenReturn(true);

        UndoClosureSnapshot firstSnapshot = createSnapshot(/* entryId= */ 1);
        UndoBarCallbackHost.setPendingClosure(mTabModel, firstSnapshot);
        verify(mCallback1, never()).onUndoableClosure(any());
        verify(mCallback2, never()).onUndoableClosure(any());

        // mCallback1 declines (default false) and mCallback2 accepts (true).
        assertTrue(
                UndoBarCallbackHost.dispatchPendingClosure(
                        mTabModel, CallbackUtils.emptyRunnable()));
        verify(mCallback1).onUndoableClosure(firstSnapshot);
        verify(mCallback2).onUndoableClosure(firstSnapshot);

        // A second dispatch is a no-op because the pending snapshot was cleared.
        assertFalse(
                UndoBarCallbackHost.dispatchPendingClosure(
                        mTabModel, CallbackUtils.emptyRunnable()));
        verifyNoMoreInteractions(mCallback1, mCallback2);

        UndoBarCallbackHost.removeCallback(mTabModel, mCallback1);
        assertTrue(UndoBarCallbackHost.hasCallbacks(mTabModel));

        UndoClosureSnapshot secondSnapshot = createSnapshot(/* entryId= */ 2);
        UndoBarCallbackHost.setPendingClosure(mTabModel, secondSnapshot);
        assertTrue(
                UndoBarCallbackHost.dispatchPendingClosure(
                        mTabModel, CallbackUtils.emptyRunnable()));
        verify(mCallback1, never()).onUndoableClosure(secondSnapshot);
        verify(mCallback2).onUndoableClosure(secondSnapshot);

        UndoBarCallbackHost.removeCallback(mTabModel, mCallback2);
        assertFalse(UndoBarCallbackHost.hasCallbacks(mTabModel));

        firstSnapshot.cancelCleanup();
        secondSnapshot.cancelCleanup();
    }

    @Test
    public void testDispatchPendingClosure_notifiesAllCallbacksAndKeepsCleanupWhenAnyAccepts() {
        when(mTabModel.getUserDataHost()).thenReturn(mUserDataHost);
        UndoBarCallbackHost.addCallback(mTabModel, mCallback1);
        UndoBarCallbackHost.addCallback(mTabModel, mCallback2);
        when(mCallback1.onUndoableClosure(any())).thenReturn(true);

        UndoClosureSnapshot snapshot = createSnapshot(/* entryId= */ 1);
        UndoBarCallbackHost.setPendingClosure(mTabModel, snapshot);

        assertTrue(UndoBarCallbackHost.dispatchPendingClosure(mTabModel, mCleanupRunnable));
        verify(mCallback1).onUndoableClosure(snapshot);
        verify(mCallback2).onUndoableClosure(snapshot);
        verify(mCleanupRunnable, never()).run();

        snapshot.cleanup();
        verify(mCleanupRunnable).run();
    }

    @Test
    public void testDispatchPendingClosure_allDeclineClearsCleanupWithoutRunning() {
        when(mTabModel.getUserDataHost()).thenReturn(mUserDataHost);
        UndoBarCallbackHost.addCallback(mTabModel, mCallback1);
        UndoBarCallbackHost.addCallback(mTabModel, mCallback2);

        UndoClosureSnapshot snapshot = createSnapshot(/* entryId= */ 1);
        UndoBarCallbackHost.setPendingClosure(mTabModel, snapshot);

        assertFalse(UndoBarCallbackHost.dispatchPendingClosure(mTabModel, mCleanupRunnable));
        verify(mCallback1).onUndoableClosure(snapshot);
        verify(mCallback2).onUndoableClosure(snapshot);
        verify(mCleanupRunnable, never()).run();
        snapshot.cleanup();
        verify(mCleanupRunnable, never()).run();
    }

    @Test
    public void testNullUserDataHost_noOp() {
        StubTabModel stubTabModel = new StubTabModel(/* isIncognito= */ false, /* profile= */ null);
        assertNull(stubTabModel.getUserDataHost());

        UndoClosureSnapshot snapshot = createSnapshot(/* entryId= */ 1);
        UndoBarCallbackHost.addCallback(stubTabModel, mCallback1);
        assertFalse(UndoBarCallbackHost.hasCallbacks(stubTabModel));

        UndoBarCallbackHost.setPendingClosure(stubTabModel, snapshot);
        assertFalse(UndoBarCallbackHost.dispatchPendingClosure(stubTabModel, mCleanupRunnable));
        UndoBarCallbackHost.removeCallback(stubTabModel, mCallback1);
        verify(mCallback1, never()).onUndoableClosure(any());
        verify(mCleanupRunnable, never()).run();
    }

    @Test
    public void testPendingClosure_noAttachedHostAndNoPendingSnapshot() {
        when(mTabModel.getUserDataHost()).thenReturn(mUserDataHost);
        UndoClosureSnapshot snapshot = createSnapshot(/* entryId= */ 1);
        UndoBarCallbackHost.setPendingClosure(mTabModel, snapshot);
        assertFalse(UndoBarCallbackHost.dispatchPendingClosure(mTabModel, mCleanupRunnable));
        assertNull(mUserDataHost.getUserData(UndoBarCallbackHost.class));

        UndoBarCallbackHost.addCallback(mTabModel, mCallback1);
        assertFalse(UndoBarCallbackHost.dispatchPendingClosure(mTabModel, mCleanupRunnable));
        verify(mCallback1, never()).onUndoableClosure(any());
        verify(mCleanupRunnable, never()).run();
    }

    @Test
    public void testUserDataHostDestroy_clearsCallbacksAndPendingSnapshot() {
        when(mTabModel.getUserDataHost()).thenReturn(mUserDataHost);
        UndoBarCallbackHost.addCallback(mTabModel, mCallback1);
        UndoBarCallbackHost host = mUserDataHost.getUserData(UndoBarCallbackHost.class);
        assertNotNull(host);
        assertTrue(UndoBarCallbackHost.hasCallbacks(mTabModel));

        UndoClosureSnapshot pendingSnapshot = createSnapshot(/* entryId= */ 1);
        UndoBarCallbackHost.setPendingClosure(mTabModel, pendingSnapshot);

        when(mTabModel.getUserDataHost()).thenReturn(null);
        mUserDataHost.destroy();

        assertFalse(UndoBarCallbackHost.hasCallbacks(mTabModel));
        UndoBarCallbackHost.setPendingClosure(mTabModel, pendingSnapshot);
        assertFalse(
                UndoBarCallbackHost.dispatchPendingClosure(
                        mTabModel, CallbackUtils.emptyRunnable()));
        UndoBarCallbackHost.removeCallback(mTabModel, mCallback1);
        verify(mCallback1, never()).onUndoableClosure(any());

        // Re-attach the destroyed host to verify destroy() cleared callbacks and pending snapshot
        // on the instance itself.
        UserDataHost verificationHost = new UserDataHost();
        verificationHost.setUserData(UndoBarCallbackHost.class, host);
        when(mTabModel.getUserDataHost()).thenReturn(verificationHost);
        assertFalse(UndoBarCallbackHost.hasCallbacks(mTabModel));

        UndoBarCallbackHost.addCallback(mTabModel, mCallback2);
        assertFalse(
                UndoBarCallbackHost.dispatchPendingClosure(
                        mTabModel, CallbackUtils.emptyRunnable()));
        verify(mCallback1, never()).onUndoableClosure(any());
        verify(mCallback2, never()).onUndoableClosure(any());
    }

    private static UndoClosureSnapshot createSnapshot(@TabRestoreEntryId int entryId) {
        return UndoClosureSnapshot.forTabModel(
                Collections.emptyList(),
                Collections.emptyMap(),
                /* isTabGroupSyncEnabled= */ false,
                /* isAllTabs= */ false,
                entryId,
                TabClosingSource.UNKNOWN,
                /* undoCallback= */ null);
    }
}
