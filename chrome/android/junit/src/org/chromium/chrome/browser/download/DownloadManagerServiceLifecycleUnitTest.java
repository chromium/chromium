// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.os.Handler;
import android.os.Looper;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;

/** Unit tests for multi-profile lifecycle observation in {@link DownloadManagerService}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DownloadManagerServiceLifecycleUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private DownloadManagerService.Natives mNativeMock;
    @Mock private DownloadNotifier mNotifier;
    @Mock private Profile mProfileA;
    @Mock private Profile mProfileB;

    private DownloadManagerService mService;

    @Before
    public void setUp() {
        DownloadManagerServiceJni.setInstanceForTesting(mNativeMock);
        when(mNativeMock.init(any(), anyBoolean())).thenReturn(42L);
        mService = new DownloadManagerService(mNotifier, new Handler(Looper.getMainLooper()), 0);
    }

    @After
    public void tearDown() {
        ProfileManager.resetForTesting();
    }

    @Test
    public void testForwardsMultipleAddedProfilesToNative() {
        mService.initForBackgroundTask();

        ProfileManager.onProfileAdded(mProfileA);
        ProfileManager.onProfileAdded(mProfileB);

        verify(mNativeMock).onProfileAdded(42L, mProfileA);
        verify(mNativeMock).onProfileAdded(42L, mProfileB);
    }
}
