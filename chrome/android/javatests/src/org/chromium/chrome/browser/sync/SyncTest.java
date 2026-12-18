// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.sync;

import androidx.test.filters.LargeTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Matchers;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.util.browser.sync.SyncTestUtil;
import org.chromium.components.signin.base.CoreAccountInfo;
import org.chromium.components.sync.DataType;
import org.chromium.components.sync.LocalDataDescription;
import org.chromium.components.sync.PassphraseType;
import org.chromium.components.sync.TransportState;
import org.chromium.components.sync.UserSelectableType;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.Set;

/** Test suite for Sync. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "TODO(crbug.com/40743432): SyncTestRule doesn't support batching.")
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
public class SyncTest {
    @Rule(order = 0)
    public final SyncTestRule mSyncTestRule = new SyncTestRule();

    @Rule(order = 1)
    public final FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Before
    public void setUp() {
        mCtaTestRule.startOnBlankPage();
    }

    /** Waits until {@link SyncService#isSyncingUnencryptedUrls} returns desired value. */
    private void waitForIsSyncingUnencryptedUrls(boolean desiredValue) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            mSyncTestRule.getSyncService().isSyncingUnencryptedUrls(),
                            Matchers.is(desiredValue));
                },
                SyncTestUtil.TIMEOUT_MS,
                SyncTestUtil.INTERVAL_MS);
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511288619
    public void testStopAndClear() {
        mSyncTestRule.getFakeServerHelper().setTrustedVaultNigori(new byte[] {1, 2, 3, 4});
        mSyncTestRule.setUpAccountAndSignInForTesting();
        CriteriaHelper.pollUiThread(
                () ->
                        mSyncTestRule.getSyncService().getPassphraseType()
                                == PassphraseType.TRUSTED_VAULT_PASSPHRASE,
                "Timed out checking getPassphraseType() == PassphraseType.TRUSTED_VAULT_PASSPHRASE",
                SyncTestUtil.TIMEOUT_MS,
                SyncTestUtil.INTERVAL_MS);

        mSyncTestRule.clearServerData(mCtaTestRule.getProfile(/* incognito= */ false));

        // Sync should get re-initialized with the default passphrase type, KEYSTORE_PASSPHRASE.
        CriteriaHelper.pollUiThread(
                () ->
                        mSyncTestRule.getSyncService().isEngineInitialized()
                                && mSyncTestRule.getSyncService().getPassphraseType()
                                        == PassphraseType.KEYSTORE_PASSPHRASE,
                "Timed out checking getPassphraseType() == PassphraseType.KEYSTORE_PASSPHRASE",
                SyncTestUtil.TIMEOUT_MS,
                SyncTestUtil.INTERVAL_MS);
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testStopAndStartSync() {
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInForTesting();
        Assert.assertEquals(accountInfo, mSyncTestRule.getPrimaryAccount());

        // Signing out should disable sync.
        mSyncTestRule.signOut();
        Assert.assertNull(mSyncTestRule.getPrimaryAccount());
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            TransportState.DISABLED,
                            SyncTestUtil.getSyncServiceForLastUsedProfile().getTransportState());
                });

        accountInfo = mSyncTestRule.setUpAccountAndSignInForTesting();
        Assert.assertEquals(accountInfo, mSyncTestRule.getPrimaryAccount());
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testIsSyncingUnencryptedUrlsWhileUsingKeystorePassphrase() {
        mSyncTestRule.setUpAccountAndEnableHistorySync();

        // By default Sync is being setup with KEYSTORE_PASSPHRASE.
        CriteriaHelper.pollUiThread(
                () ->
                        mSyncTestRule.getSyncService().getPassphraseType()
                                == PassphraseType.KEYSTORE_PASSPHRASE,
                "Timed out checking getPassphraseType() == PassphraseType.KEYSTORE_PASSPHRASE",
                SyncTestUtil.TIMEOUT_MS,
                SyncTestUtil.INTERVAL_MS);
        waitForIsSyncingUnencryptedUrls(true);

        // isSyncingUnencryptedUrls() should return false when history is disabled.
        mSyncTestRule.setSelectedType(UserSelectableType.HISTORY, false);
        waitForIsSyncingUnencryptedUrls(false);

        // Now enable history datatypes and verify that isSyncingUnencryptedUrls() returns true
        // again.
        mSyncTestRule.setSelectedType(UserSelectableType.HISTORY, true);
        waitForIsSyncingUnencryptedUrls(true);
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testIsSyncingUnencryptedUrlsWhileUsingTrustedVaultPassprhase() {
        mSyncTestRule.getFakeServerHelper().setTrustedVaultNigori(new byte[] {1, 2, 3, 4});
        mSyncTestRule.setUpAccountAndEnableHistorySync();

        // isSyncingUnencryptedUrls() should treat TRUSTED_VAULT_PASSPHRASE in exactly the same way
        // as KEYSTORE_PASSPHRASE.
        CriteriaHelper.pollUiThread(
                () ->
                        mSyncTestRule.getSyncService().getPassphraseType()
                                == PassphraseType.TRUSTED_VAULT_PASSPHRASE,
                "Timed out checking getPassphraseType() == PassphraseType.TRUSTED_VAULT_PASSPHRASE",
                SyncTestUtil.TIMEOUT_MS,
                SyncTestUtil.INTERVAL_MS);
        waitForIsSyncingUnencryptedUrls(true);

        // isSyncingUnencryptedUrls() should return false when history is disabled.
        mSyncTestRule.setSelectedType(UserSelectableType.HISTORY, false);
        waitForIsSyncingUnencryptedUrls(false);

        // Now enable history datatype and verify that isSyncingUnencryptedUrls() returns true
        // again.
        mSyncTestRule.setSelectedType(UserSelectableType.HISTORY, true);
        waitForIsSyncingUnencryptedUrls(true);
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testIsSyncingUnencryptedUrlsWhileUsingCustomPassphrase() {
        mSyncTestRule.setUpAccountAndSignInForTesting();
        SyncTestUtil.encryptWithPassphrase(
                mCtaTestRule.getProfile(/* incognito= */ false), "passphrase");
        CriteriaHelper.pollUiThread(
                () ->
                        mSyncTestRule.getSyncService().getPassphraseType()
                                == PassphraseType.CUSTOM_PASSPHRASE,
                "Timed out checking getPassphraseType() == PassphraseType.CUSTOM_PASSPHRASE",
                SyncTestUtil.TIMEOUT_MS,
                SyncTestUtil.INTERVAL_MS);

        // isSyncingUnencryptedUrls() should return false with CUSTOM_PASSPHRASE no matter which
        // datatypes are enabled.
        waitForIsSyncingUnencryptedUrls(false);
    }

    @Test
    @LargeTest
    @Feature({"Sync"})
    public void testGetLocalDataDescription() throws Exception {
        CoreAccountInfo accountInfo = mSyncTestRule.setUpAccountAndSignInForTesting();
        Assert.assertEquals(accountInfo, mSyncTestRule.getPrimaryAccount());

        CallbackHelper callbackHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mSyncTestRule
                            .getSyncService()
                            .getLocalDataDescriptions(
                                    Set.of(
                                            DataType.BOOKMARKS,
                                            DataType.PASSWORDS,
                                            DataType.READING_LIST),
                                    localDataDescriptionsMap -> {
                                        int sum =
                                                localDataDescriptionsMap.values().stream()
                                                        .map(LocalDataDescription::itemCount)
                                                        .reduce(0, Integer::sum);
                                        Assert.assertEquals(0, sum);
                                        callbackHelper.notifyCalled();
                                        return;
                                    });
                });
        callbackHelper.waitForOnly();
    }
}
