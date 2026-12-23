// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.backup;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.backup.BackupManager;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.components.prefs.PrefChangeRegistrar;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.test.util.FakeIdentityManager;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.components.sync.internal.SyncPrefNames;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;

import java.util.HashMap;
import java.util.Map;

/** Unit tests for {@link ChromeBackupWatcher}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ChromeBackupWatcherTest.BackupManagerShadow.class})
public class ChromeBackupWatcherTest {
    /** Shadow to allow counting of dataChanged calls. */
    @Implements(BackupManager.class)
    public static class BackupManagerShadow {
        private static int sDataChangedCalls;

        public static int getDataChangedCalls() {
            return sDataChangedCalls;
        }

        public static void clearDataChangedCalls() {
            sDataChangedCalls = 0;
        }

        @Implementation
        public void dataChanged() {
            sDataChangedCalls++;
        }
    }

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private Profile mProfile;
    @Mock private UserPrefs.Natives mUserPrefsJniMock;
    @Mock private PrefService mPrefService;
    @Mock private PrefChangeRegistrar mPrefChangeRegistrar;

    private final FakeIdentityManager mIdentityManager = new FakeIdentityManager();
    private final Map<String, PrefChangeRegistrar.PrefObserver> mPrefObservers = new HashMap<>();

    @Before
    public void setUp() {
        BackupManagerShadow.clearDataChangedCalls();
        when(mProfile.getOriginalProfile()).thenReturn(mProfile);
        UserPrefsJni.setInstanceForTesting(mUserPrefsJniMock);
        when(mUserPrefsJniMock.get(mProfile)).thenReturn(mPrefService);
        when(mPrefService.createPrefChangeRegistrar()).thenReturn(mPrefChangeRegistrar);
        doAnswer(
                        invocation -> {
                            String pref = invocation.getArgument(0);
                            PrefChangeRegistrar.PrefObserver observer = invocation.getArgument(1);
                            mPrefObservers.put(pref, observer);
                            return null;
                        })
                .when(mPrefChangeRegistrar)
                .addObserver(any(), any());
        IdentityServicesProvider.setIdentityManagerForTesting(mIdentityManager);
    }

    @Test
    public void testTriggersBackupOnInitAndPrefOrAccountChanges() {
        ChromeBackupWatcher watcher = new ChromeBackupWatcher(mProfile);

        // Initial backup is triggered once and BACKUP_FIRST_BACKUP_DONE is persisted.
        assertEquals(1, BackupManagerShadow.getDataChangedCalls());
        assertTrue(
                ChromeSharedPreferences.getInstance()
                        .readBoolean(ChromePreferenceKeys.BACKUP_FIRST_BACKUP_DONE, false));
        assertEquals(1, mIdentityManager.getObserverCount());

        // Backed-up SharedPreference change triggers backup.
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.FIRST_RUN_FLOW_COMPLETE, true);
        assertEquals(2, BackupManagerShadow.getDataChangedCalls());

        // Non-backed-up SharedPreference change does not trigger backup.
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.BACKUP_FAILURE_COUNT, 1);
        assertEquals(2, BackupManagerShadow.getDataChangedCalls());

        // Allowlisted native pref change triggers backup.
        verify(mPrefChangeRegistrar)
                .addObserver(eq(SyncPrefNames.SELECTED_TYPES_PER_ACCOUNT), any());
        mPrefObservers.get(SyncPrefNames.SELECTED_TYPES_PER_ACCOUNT).onPreferenceChange();
        assertEquals(3, BackupManagerShadow.getDataChangedCalls());

        // Primary account change triggers backup.
        mIdentityManager.addOrUpdateExtendedAccountInfo(TestAccounts.ACCOUNT1);
        mIdentityManager.setPrimaryAccount(TestAccounts.ACCOUNT1);
        assertEquals(4, BackupManagerShadow.getDataChangedCalls());

        watcher.destroy();
    }

    @Test
    public void testDestroyRemovesObservers() {
        ChromeBackupWatcher watcher = new ChromeBackupWatcher(mProfile);
        BackupManagerShadow.clearDataChangedCalls();
        assertEquals(1, mIdentityManager.getObserverCount());

        watcher.destroy();

        verify(mPrefChangeRegistrar).destroy();
        assertEquals(0, mIdentityManager.getObserverCount());

        // Subsequent SharedPreference and primary account changes must not trigger backup.
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.FIRST_RUN_FLOW_COMPLETE, true);
        mIdentityManager.addOrUpdateExtendedAccountInfo(TestAccounts.ACCOUNT1);
        mIdentityManager.setPrimaryAccount(TestAccounts.ACCOUNT1);
        assertEquals(0, BackupManagerShadow.getDataChangedCalls());
    }

    @Test
    public void testSkipsInitialBackupWhenFirstBackupAlreadyDone() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.BACKUP_FIRST_BACKUP_DONE, true);

        ChromeBackupWatcher watcher = new ChromeBackupWatcher(mProfile);
        assertEquals(0, BackupManagerShadow.getDataChangedCalls());

        watcher.destroy();
    }
}
