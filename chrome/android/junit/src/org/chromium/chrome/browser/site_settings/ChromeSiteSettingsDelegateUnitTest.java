// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.site_settings;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.content.Context;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;

/** Unit tests for {@link ChromeSiteSettingsDelegate}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeSiteSettingsDelegateUnitTest {
    private static final String TEST_ORIGIN = "https://example.com";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ChromeSiteSettingsDelegate.Natives mDelegateJni;
    @Mock private Profile mProfile;
    @Mock private SnackbarManager mSnackbarManager;

    private ChromeSiteSettingsDelegate mDelegate;

    @Before
    public void setUp() {
        ChromeSiteSettingsDelegateJni.setInstanceForTesting(mDelegateJni);
        Context context = ApplicationProvider.getApplicationContext();
        mDelegate = new ChromeSiteSettingsDelegate(context, mProfile);
        OneshotSupplierImpl<SnackbarManager> snackbarManagerSupplier = new OneshotSupplierImpl<>();
        snackbarManagerSupplier.set(mSnackbarManager);
        mDelegate.setSnackbarManagerSupplier(snackbarManagerSupplier);
        ShadowLooper.idleMainLooper();
    }

    @Test
    public void testRevokeFileSystemAccessGrantsForwardsToJniWithoutSnackbar() {
        mDelegate.revokeFileSystemAccessGrants(TEST_ORIGIN);

        verify(mDelegateJni).revokeFileSystemAccessGrants(mProfile, TEST_ORIGIN);
        verify(mDelegateJni, never()).revokeFileSystemAccessGrant(any(), any(), any());
        verify(mSnackbarManager, never()).showSnackbar(any());
    }

    @Test
    public void testRevokeFileSystemAccessGrantSingleShowsSnackbar() {
        mDelegate.revokeFileSystemAccessGrant(TEST_ORIGIN, "/path/file.txt");

        verify(mDelegateJni).revokeFileSystemAccessGrant(mProfile, TEST_ORIGIN, "/path/file.txt");
        verify(mSnackbarManager).showSnackbar(any());
    }
}
