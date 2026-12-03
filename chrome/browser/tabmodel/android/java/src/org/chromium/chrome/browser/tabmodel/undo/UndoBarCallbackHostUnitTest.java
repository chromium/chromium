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

import org.chromium.base.Callback;
import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.TabRestoreEntryId;
import org.chromium.chrome.browser.tabmodel.StubTabModel;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.browser.tabmodel.TabModel;

import java.util.Collections;

/** Unit tests for {@link UndoBarCallbackHost}. */
@RunWith(BaseRobolectricTestRunner.class)
public class UndoBarCallbackHostUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TabModel mTabModel;
    @Mock private Callback<UndoClosureSnapshot> mCallback1;
    @Mock private Callback<UndoClosureSnapshot> mCallback2;

    private UserDataHost mUserDataHost;

    @Before
    public void setUp() {
        mUserDataHost = new UserDataHost();
        when(mTabModel.getUserDataHost()).thenReturn(mUserDataHost);
    }

    @Test
    public void testAddRemoveHasAndDispatch_fanOutAndLifecycle() {
        assertFalse(UndoBarCallbackHost.hasCallbacks(mTabModel));
        assertNull(mUserDataHost.getUserData(UndoBarCallbackHost.class));

        UndoBarCallbackHost.addCallback(mTabModel, mCallback1);
        assertTrue(UndoBarCallbackHost.hasCallbacks(mTabModel));

        UndoBarCallbackHost.addCallback(mTabModel, mCallback2);
        assertTrue(UndoBarCallbackHost.hasCallbacks(mTabModel));

        UndoClosureSnapshot firstSnapshot = createSnapshot(/* entryId= */ 1);
        UndoBarCallbackHost.setPendingClosure(mTabModel, firstSnapshot);
        verify(mCallback1, never()).onResult(any());
        verify(mCallback2, never()).onResult(any());

        UndoBarCallbackHost.dispatchPendingClosure(mTabModel);
        verify(mCallback1).onResult(firstSnapshot);
        verify(mCallback2).onResult(firstSnapshot);

        // A second dispatch is a no-op because the pending snapshot was cleared.
        UndoBarCallbackHost.dispatchPendingClosure(mTabModel);
        verifyNoMoreInteractions(mCallback1, mCallback2);

        UndoBarCallbackHost.removeCallback(mTabModel, mCallback1);
        assertTrue(UndoBarCallbackHost.hasCallbacks(mTabModel));

        UndoClosureSnapshot secondSnapshot = createSnapshot(/* entryId= */ 2);
        UndoBarCallbackHost.setPendingClosure(mTabModel, secondSnapshot);
        UndoBarCallbackHost.dispatchPendingClosure(mTabModel);
        verify(mCallback1, never()).onResult(secondSnapshot);
        verify(mCallback2).onResult(secondSnapshot);

        UndoBarCallbackHost.removeCallback(mTabModel, mCallback2);
        assertFalse(UndoBarCallbackHost.hasCallbacks(mTabModel));
    }

    @Test
    public void testNullUserDataHost_noOp() {
        StubTabModel stubTabModel = new StubTabModel(/* isIncognito= */ false, /* profile= */ null);
        assertNull(stubTabModel.getUserDataHost());

        UndoClosureSnapshot snapshot = createSnapshot(/* entryId= */ 1);
        UndoBarCallbackHost.addCallback(stubTabModel, mCallback1);
        assertFalse(UndoBarCallbackHost.hasCallbacks(stubTabModel));

        UndoBarCallbackHost.setPendingClosure(stubTabModel, snapshot);
        UndoBarCallbackHost.dispatchPendingClosure(stubTabModel);
        UndoBarCallbackHost.removeCallback(stubTabModel, mCallback1);
        verify(mCallback1, never()).onResult(any());
    }

    @Test
    public void testPendingClosure_noAttachedHostAndNoPendingSnapshot() {
        UndoClosureSnapshot snapshot = createSnapshot(/* entryId= */ 1);
        UndoBarCallbackHost.setPendingClosure(mTabModel, snapshot);
        UndoBarCallbackHost.dispatchPendingClosure(mTabModel);
        assertNull(mUserDataHost.getUserData(UndoBarCallbackHost.class));

        UndoBarCallbackHost.addCallback(mTabModel, mCallback1);
        UndoBarCallbackHost.dispatchPendingClosure(mTabModel);
        verify(mCallback1, never()).onResult(any());
    }

    @Test
    public void testUserDataHostDestroy_clearsCallbacksAndPendingSnapshot() {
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
        UndoBarCallbackHost.dispatchPendingClosure(mTabModel);
        UndoBarCallbackHost.removeCallback(mTabModel, mCallback1);
        verify(mCallback1, never()).onResult(any());

        // Re-attach the destroyed host to verify destroy() cleared callbacks and pending snapshot
        // on the instance itself.
        UserDataHost verificationHost = new UserDataHost();
        verificationHost.setUserData(UndoBarCallbackHost.class, host);
        when(mTabModel.getUserDataHost()).thenReturn(verificationHost);
        assertFalse(UndoBarCallbackHost.hasCallbacks(mTabModel));

        UndoBarCallbackHost.addCallback(mTabModel, mCallback2);
        UndoBarCallbackHost.dispatchPendingClosure(mTabModel);
        verify(mCallback1, never()).onResult(any());
        verify(mCallback2, never()).onResult(any());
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
