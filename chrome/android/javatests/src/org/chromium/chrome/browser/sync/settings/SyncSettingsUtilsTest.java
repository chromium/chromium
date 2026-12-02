// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.sync.settings;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;

import androidx.test.filters.SmallTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.Promise;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.sync.SyncServiceFactory;
import org.chromium.chrome.browser.sync.SyncSettingsUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.components.browser_ui.util.CustomTabLauncher;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.sync.BookmarksLimitExceededHelpClickedSource;
import org.chromium.components.sync.SyncService;
import org.chromium.components.sync.UserActionableError;
import org.chromium.components.trusted_vault.SecurityDomainId;
import org.chromium.components.trusted_vault.TrustedVaultClient;
import org.chromium.components.trusted_vault.TrustedVaultUserActionTriggerForUMA;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.google_apis.gaia.DeviceManagementErrorDetails;
import org.chromium.google_apis.gaia.GoogleServiceAuthError;
import org.chromium.google_apis.gaia.GoogleServiceAuthErrorState;

/** Unit tests for {@link SyncSettingsUtils}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class SyncSettingsUtilsTest {

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Context mContext;
    @Mock private Profile mProfile;
    @Mock private SyncService mSyncService;
    @Mock private CustomTabLauncher mCustomTabLauncher;
    @Mock private TrustedVaultClient.Backend mTrustedVaultBackend;

    private final PendingIntent mPendingIntent = createTestPendingIntent();

    @Before
    public void setUp() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        TrustedVaultClient.get(SecurityDomainId.CHROME_SYNC)
                .setBackendForTesting(mTrustedVaultBackend);
    }

    @Test
    @SmallTest
    public void testGetSyncError_NullSyncService() {
        SyncServiceFactory.setInstanceForTesting(null);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            UserActionableError.NONE, SyncSettingsUtils.getSyncError(mProfile));
                });
    }

    @Test
    @SmallTest
    public void testGetSyncError_NonNullSyncService() {
        SyncServiceFactory.setInstanceForTesting(mSyncService);
        when(mSyncService.getUserActionableError())
                .thenReturn(UserActionableError.SIGN_IN_NEEDS_UPDATE);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            UserActionableError.SIGN_IN_NEEDS_UPDATE,
                            SyncSettingsUtils.getSyncError(mProfile));
                });
    }

    @Test
    @SmallTest
    public void testOpenBookmarkLimitHelpPage() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SyncSettingsUtils.openBookmarkLimitHelpPage(
                            mContext,
                            mSyncService,
                            BookmarksLimitExceededHelpClickedSource.SETTINGS,
                            mCustomTabLauncher);
                });

        verify(mSyncService)
                .acknowledgeBookmarksLimitExceededError(
                        BookmarksLimitExceededHelpClickedSource.SETTINGS);
        verify(mCustomTabLauncher)
                .openUrlInCct(mContext, SyncSettingsUtils.BOOKMARKS_LIMIT_EXCEEDED_HELP_CENTER_URL);
    }

    @Test
    @SmallTest
    public void testOpenDeviceManagementResolution() throws Exception {
        when(mSyncService.getAuthError())
                .thenReturn(
                        GoogleServiceAuthError.fromDeviceManagementError(
                                new DeviceManagementErrorDetails(mPendingIntent)));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SyncSettingsUtils.openDeviceManagementResolution(mContext, mSyncService);
                });

        verify(mContext)
                .startIntentSender(
                        eq(mPendingIntent.getIntentSender()),
                        isNull(),
                        eq(Intent.FLAG_ACTIVITY_NEW_TASK),
                        eq(Intent.FLAG_ACTIVITY_NEW_TASK),
                        eq(0),
                        any());
    }

    @Test
    @SmallTest
    public void testOpenDeviceManagementResolutionWithNonDeviceManagementError() {
        when(mSyncService.getAuthError())
                .thenReturn(
                        new GoogleServiceAuthError(
                                GoogleServiceAuthErrorState.INVALID_GAIA_CREDENTIALS));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SyncSettingsUtils.openDeviceManagementResolution(mContext, mSyncService);
                });

        verifyNoInteractions(mContext);
    }

    @Test
    @SmallTest
    public void testOpenTrustedVaultKeyRetrievalDialog_Success() throws Exception {
        CallbackHelper callbackHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    when(mTrustedVaultBackend.createKeyRetrievalIntent(TestAccounts.ACCOUNT1))
                            .thenReturn(Promise.fulfilled(mPendingIntent));
                    SyncSettingsUtils.openTrustedVaultKeyRetrievalDialog(
                            mContext,
                            TestAccounts.ACCOUNT1,
                            TrustedVaultUserActionTriggerForUMA.SETTINGS);
                    // Post notifyCalled so that it finishes after the posted task from
                    // Promise.then() inside SyncSettingsUtils.
                    ThreadUtils.getUiThreadHandler().post(callbackHelper::notifyCalled);
                });
        callbackHelper.waitForOnly();

        verify(mTrustedVaultBackend).createKeyRetrievalIntent(TestAccounts.ACCOUNT1);
        verify(mContext).startActivity(any(), isNull());
    }

    @Test
    @SmallTest
    public void testOpenTrustedVaultKeyRetrievalDialog_Rejected() throws Exception {
        CallbackHelper callbackHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    when(mTrustedVaultBackend.createKeyRetrievalIntent(TestAccounts.ACCOUNT1))
                            .thenReturn(Promise.rejected());
                    SyncSettingsUtils.openTrustedVaultKeyRetrievalDialog(
                            mContext,
                            TestAccounts.ACCOUNT1,
                            TrustedVaultUserActionTriggerForUMA.SETTINGS);
                    // Post notifyCalled so that it finishes after the posted task from
                    // Promise.then() inside SyncSettingsUtils.
                    ThreadUtils.getUiThreadHandler().post(callbackHelper::notifyCalled);
                });
        callbackHelper.waitForOnly();

        verify(mTrustedVaultBackend).createKeyRetrievalIntent(TestAccounts.ACCOUNT1);
        verifyNoInteractions(mContext);
    }

    @Test
    @SmallTest
    public void testOpenTrustedVaultRecoverabilityDegradedDialog_Success() throws Exception {
        CallbackHelper callbackHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    when(mTrustedVaultBackend.createRecoverabilityDegradedIntent(
                                    TestAccounts.ACCOUNT1))
                            .thenReturn(Promise.fulfilled(mPendingIntent));
                    SyncSettingsUtils.openTrustedVaultRecoverabilityDegradedDialog(
                            mContext,
                            TestAccounts.ACCOUNT1,
                            TrustedVaultUserActionTriggerForUMA.NEW_TAB_PAGE_INFOBAR);
                    // Post notifyCalled so that it finishes after the posted task from
                    // Promise.then() inside SyncSettingsUtils.
                    ThreadUtils.getUiThreadHandler().post(callbackHelper::notifyCalled);
                });
        callbackHelper.waitForOnly();

        verify(mTrustedVaultBackend).createRecoverabilityDegradedIntent(TestAccounts.ACCOUNT1);
        verify(mContext).startActivity(any(), isNull());
    }

    @Test
    @SmallTest
    public void testOpenTrustedVaultRecoverabilityDegradedDialog_Rejected() throws Exception {
        CallbackHelper callbackHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    when(mTrustedVaultBackend.createRecoverabilityDegradedIntent(
                                    TestAccounts.ACCOUNT1))
                            .thenReturn(Promise.rejected());
                    SyncSettingsUtils.openTrustedVaultRecoverabilityDegradedDialog(
                            mContext,
                            TestAccounts.ACCOUNT1,
                            TrustedVaultUserActionTriggerForUMA.NEW_TAB_PAGE_INFOBAR);
                    // Post notifyCalled so that it finishes after the posted task from
                    // Promise.then() inside SyncSettingsUtils.
                    ThreadUtils.getUiThreadHandler().post(callbackHelper::notifyCalled);
                });
        callbackHelper.waitForOnly();

        verify(mTrustedVaultBackend).createRecoverabilityDegradedIntent(TestAccounts.ACCOUNT1);
        verifyNoInteractions(mContext);
    }

    private static PendingIntent createTestPendingIntent() {
        return PendingIntent.getActivity(
                ContextUtils.getApplicationContext(),
                /* requestCode= */ 0,
                new Intent(),
                PendingIntent.FLAG_IMMUTABLE);
    }
}
