// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyList;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.signin.services.AccountManagerFacadeBridge.NativeAccountManagerFacadeAndroidImpl;
import org.chromium.components.signin.test.util.FakeAccountManagerFacade;
import org.chromium.components.signin.test.util.TestAccounts;

import java.util.List;

/** Unit tests for {@link AccountManagerFacadeBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AccountManagerFacadeBridgeTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private AccountManagerFacadeBridge.Natives mNativeMock;

    private final JniRawPtr<NativeAccountManagerFacadeAndroidImpl> mNativePtr =
            JniRawPtr.createForTesting(1234L);
    private final FakeAccountManagerFacade mFakeAccountManagerFacade =
            new FakeAccountManagerFacade();

    @Before
    public void setUp() {
        AccountManagerFacadeBridgeJni.setInstanceForTesting(mNativeMock);
    }

    @After
    public void tearDown() {
        mNativePtr.release();
    }

    private AccountManagerFacadeBridge createBridge() {
        return new AccountManagerFacadeBridge(mNativePtr, mFakeAccountManagerFacade);
    }

    @Test
    public void testForwardsAccountsImmediatelyIfAlreadyAvailable() {
        mFakeAccountManagerFacade.addAccount(TestAccounts.ACCOUNT1);

        createBridge();

        verify(mNativeMock).onAccountsChanged(mNativePtr, List.of(TestAccounts.ACCOUNT1), true);
    }

    @Test
    public void testWaitsForAccountsIfNotAvailableYet() {
        mFakeAccountManagerFacade.addAccount(TestAccounts.ACCOUNT1);
        FakeAccountManagerFacade.UpdateBlocker blocker =
                mFakeAccountManagerFacade.blockGetAccounts(/* postUnblockCallback= */ null);

        createBridge();
        verifyNoInteractions(mNativeMock);

        blocker.close();

        verify(mNativeMock).onAccountsChanged(mNativePtr, List.of(TestAccounts.ACCOUNT1), true);
    }

    @Test
    public void testForwardsAccountChanges() {
        createBridge();
        clearInvocations(mNativeMock);

        mFakeAccountManagerFacade.addAccount(TestAccounts.ACCOUNT1);
        verify(mNativeMock).onAccountsChanged(mNativePtr, List.of(TestAccounts.ACCOUNT1), true);

        mFakeAccountManagerFacade.removeAccount(TestAccounts.ACCOUNT1.getId());
        verify(mNativeMock).onAccountsChanged(mNativePtr, List.of(), true);
    }

    @Test
    public void testForwardsFetchStatusWithAccounts() {
        createBridge();
        clearInvocations(mNativeMock);

        mFakeAccountManagerFacade.setAccountFetchFailed();
        mFakeAccountManagerFacade.addAccount(TestAccounts.ACCOUNT1);

        verify(mNativeMock).onAccountsChanged(mNativePtr, List.of(TestAccounts.ACCOUNT1), false);
    }

    @Test
    public void testDestroyStopsForwarding() {
        AccountManagerFacadeBridge bridge = createBridge();
        clearInvocations(mNativeMock);

        bridge.destroy();
        mFakeAccountManagerFacade.addAccount(TestAccounts.ACCOUNT1);
        // E.g. a notification that was already in progress.
        bridge.onAccountsChanged();

        verify(mNativeMock, never()).onAccountsChanged(any(), anyList(), anyBoolean());
    }
}
