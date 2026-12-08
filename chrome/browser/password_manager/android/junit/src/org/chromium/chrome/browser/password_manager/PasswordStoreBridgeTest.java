// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.password_manager;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.same;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.password_manager.PasswordStoreBridge.PasswordStoreObserver;
import org.chromium.chrome.browser.profiles.Profile;

/** Unit tests for {@link PasswordStoreBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PasswordStoreBridgeTest {
    private static final long FAKE_NATIVE_POINTER = 42L;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private PasswordStoreBridge.Natives mBridgeJniMock;
    @Mock private Profile mProfile;
    @Mock private PasswordStoreCredential mCredential;
    @Mock private PasswordStoreObserver mObserver;

    private PasswordStoreBridge mBridge;

    @Before
    public void setUp() {
        PasswordStoreBridgeJni.setInstanceForTesting(mBridgeJniMock);
        when(mBridgeJniMock.init(any(), eq(mProfile))).thenReturn(FAKE_NATIVE_POINTER);
        mBridge = new PasswordStoreBridge(mProfile);
    }

    @Test
    public void testConstructorInitializesNative() {
        verify(mBridgeJniMock).init(mBridge, mProfile);
    }

    @Test
    public void testEditPasswordForwardsToNative() {
        when(mBridgeJniMock.editPassword(FAKE_NATIVE_POINTER, mCredential, "newPassword"))
                .thenReturn(true);

        assertTrue(mBridge.editPassword(mCredential, "newPassword"));
        verify(mBridgeJniMock).editPassword(FAKE_NATIVE_POINTER, mCredential, "newPassword");
    }

    @Test
    public void testGetPasswordStoreCredentialsCountForAllStoresForwardsToNative() {
        when(mBridgeJniMock.getPasswordStoreCredentialsCountForAllStores(FAKE_NATIVE_POINTER))
                .thenReturn(3);

        assertEquals(3, mBridge.getPasswordStoreCredentialsCountForAllStores());
        verify(mBridgeJniMock).getPasswordStoreCredentialsCountForAllStores(FAKE_NATIVE_POINTER);
    }

    @Test
    public void testGetPasswordStoreCredentialsCountForAccountStoreForwardsToNative() {
        when(mBridgeJniMock.getPasswordStoreCredentialsCountForAccountStore(FAKE_NATIVE_POINTER))
                .thenReturn(2);

        assertEquals(2, mBridge.getPasswordStoreCredentialsCountForAccountStore());
        verify(mBridgeJniMock).getPasswordStoreCredentialsCountForAccountStore(FAKE_NATIVE_POINTER);
    }

    @Test
    public void testGetPasswordStoreCredentialsCountForProfileStoreForwardsToNative() {
        when(mBridgeJniMock.getPasswordStoreCredentialsCountForProfileStore(FAKE_NATIVE_POINTER))
                .thenReturn(1);

        assertEquals(1, mBridge.getPasswordStoreCredentialsCountForProfileStore());
        verify(mBridgeJniMock).getPasswordStoreCredentialsCountForProfileStore(FAKE_NATIVE_POINTER);
    }

    @Test
    public void testGetAllCredentialsForwardsToNative() {
        when(mBridgeJniMock.getPasswordStoreCredentialsCountForAllStores(FAKE_NATIVE_POINTER))
                .thenReturn(3);

        PasswordStoreCredential[] credentials = mBridge.getAllCredentials();

        assertEquals(3, credentials.length);
        verify(mBridgeJniMock).getPasswordStoreCredentialsCountForAllStores(FAKE_NATIVE_POINTER);
        verify(mBridgeJniMock).getAllCredentials(eq(FAKE_NATIVE_POINTER), same(credentials));
    }

    @Test
    public void testClearAllPasswordsForwardsToNative() {
        mBridge.clearAllPasswords();

        verify(mBridgeJniMock).clearAllPasswords(FAKE_NATIVE_POINTER);
    }

    @Test
    public void testCallsAfterDestroyAreNoOps() {
        mBridge.destroy();
        verify(mBridgeJniMock).destroy(FAKE_NATIVE_POINTER);
        clearInvocations(mBridgeJniMock);

        // Subsequent destroy() and all JNI-backed calls must not invoke native methods.
        mBridge.destroy();
        assertFalse(mBridge.editPassword(mCredential, "newPassword"));
        assertEquals(0, mBridge.getPasswordStoreCredentialsCountForAllStores());
        assertEquals(0, mBridge.getPasswordStoreCredentialsCountForAccountStore());
        assertEquals(0, mBridge.getPasswordStoreCredentialsCountForProfileStore());
        assertEquals(0, mBridge.getAllCredentials().length);
        mBridge.clearAllPasswords();

        verifyNoInteractions(mBridgeJniMock);
    }

    @Test
    public void testDestroyClearsObservers() {
        mBridge.addObserver(mObserver, /* callImmediatelyIfReady= */ false);
        mBridge.passwordListAvailable(5);
        verify(mObserver).onSavedPasswordsChanged(5);

        mBridge.destroy();

        mBridge.passwordListAvailable(10);
        // Removing an already-cleared observer after destroy() must remain a safe no-op.
        mBridge.removeObserver(mObserver);
        verifyNoMoreInteractions(mObserver);
    }

    @Test
    public void testAddObserverAfterDestroyIsIgnored() {
        // Populate the cached count before destroy() so that callImmediatelyIfReady=true would
        // notify a new observer if addObserver() were not guarded.
        mBridge.passwordListAvailable(5);
        mBridge.destroy();

        mBridge.addObserver(mObserver, /* callImmediatelyIfReady= */ true);
        mBridge.passwordListAvailable(10);
        verifyNoInteractions(mObserver);
    }
}
