// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.download;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doNothing;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;

import android.content.Intent;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.components.offline_items_collection.LegacyHelpers;

/** Unit tests for {@link DownloadBroadcastManagerImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DownloadBroadcastManagerImplUnitTest {
    private static final String TEST_ID = "test-download-id";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private DownloadBrowserStartupHelper mStartupHelper;
    @Mock private DownloadStartupUtils.Natives mDownloadStartupUtilsJni;

    private DownloadBroadcastManagerImpl mBroadcastManager;

    @Before
    public void setUp() {
        ServiceLoaderUtil.setInstanceForTesting(DownloadBrowserStartupHelper.class, mStartupHelper);
        DownloadStartupUtils.setInstanceForTesting(mDownloadStartupUtilsJni);
        mBroadcastManager = spy(new DownloadBroadcastManagerImpl());
    }

    private static Intent createIntent(String action, String namespace, boolean isOffTheRecord) {
        Intent intent = new Intent(action);
        intent.putExtra(DownloadNotificationService.EXTRA_DOWNLOAD_CONTENTID_ID, TEST_ID);
        intent.putExtra(DownloadNotificationService.EXTRA_DOWNLOAD_CONTENTID_NAMESPACE, namespace);
        intent.putExtra(DownloadNotificationService.EXTRA_IS_OFF_THE_RECORD, isOffTheRecord);
        return intent;
    }

    @Test
    @Feature({"Download"})
    public void testLoadNativeAndPropagateInteraction_LegacyPauseStartsMinimalBrowser() {
        Intent intent =
                createIntent(
                        DownloadNotificationService.ACTION_DOWNLOAD_PAUSE,
                        LegacyHelpers.LEGACY_DOWNLOAD_NAMESPACE,
                        /* isOffTheRecord= */ true);
        doNothing().when(mBroadcastManager).propagateInteraction(intent);

        mBroadcastManager.loadNativeAndPropagateInteraction(intent);

        ArgumentCaptor<Runnable> runnableCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mStartupHelper)
                .startBrowserAndRun(/* startMinimalBrowser= */ eq(true), runnableCaptor.capture());

        runnableCaptor.getValue().run();
        verify(mDownloadStartupUtilsJni)
                .ensureDownloadSystemInitialized(
                        /* isFullBrowserStarted= */ false, /* isInCognito= */ true);
        verify(mBroadcastManager).propagateInteraction(intent);
    }

    @Test
    @Feature({"Download"})
    public void testLoadNativeAndPropagateInteraction_LegacyOpenStartsFullBrowser() {
        Intent intent =
                createIntent(
                        DownloadNotificationService.ACTION_DOWNLOAD_OPEN,
                        LegacyHelpers.LEGACY_DOWNLOAD_NAMESPACE,
                        /* isOffTheRecord= */ false);

        mBroadcastManager.loadNativeAndPropagateInteraction(intent);

        verify(mStartupHelper).startBrowserAndRun(/* startMinimalBrowser= */ eq(false), any());
    }

    @Test
    @Feature({"Download"})
    public void testLoadNativeAndPropagateInteraction_NonLegacyStartsFullBrowser() {
        Intent intent =
                createIntent(
                        DownloadNotificationService.ACTION_DOWNLOAD_PAUSE,
                        LegacyHelpers.LEGACY_OFFLINE_PAGE_NAMESPACE,
                        /* isOffTheRecord= */ false);

        mBroadcastManager.loadNativeAndPropagateInteraction(intent);

        verify(mStartupHelper).startBrowserAndRun(/* startMinimalBrowser= */ eq(false), any());
    }
}
