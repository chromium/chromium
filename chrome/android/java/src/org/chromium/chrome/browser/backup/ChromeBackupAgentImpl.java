// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.backup;

import static org.chromium.build.NullUtil.assertNonNull;

import android.app.backup.BackupDataInput;
import android.app.backup.BackupDataOutput;
import android.app.backup.BackupManager;
import android.content.SharedPreferences;
import android.os.ParcelFileDescriptor;
import android.text.TextUtils;
import android.util.Pair;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.PathUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.EnsuresNonNullIf;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.base.SplitCompatApplication;
import org.chromium.chrome.browser.base.SplitCompatBackupAgent;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.init.AsyncInitTaskRunner;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.signin.services.SigninManager;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.signin.AccountManagerFacadeProvider;
import org.chromium.components.signin.AccountUtils;
import org.chromium.components.signin.SigninFeatureMap;
import org.chromium.components.signin.SigninFeatures;
import org.chromium.components.signin.base.AccountInfo;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.identitymanager.IdentityManager.RefreshTokensLoadingState;
import org.chromium.components.signin.metrics.SigninAccessPoint;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.common.ContentProcessInfo;
import org.chromium.google_apis.gaia.GaiaId;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.ObjectInputStream;
import java.io.ObjectOutputStream;
import java.io.OutputStream;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Predicate;

/** Backup agent for Chrome, using Android key/value backup. */
@NullMarked
public class ChromeBackupAgentImpl extends SplitCompatBackupAgent.Impl {
    private static final String ANDROID_DEFAULT_PREFIX = "AndroidDefault.";

    private static final String TAG = "ChromeBackupAgent";

    @VisibleForTesting
    static final String HISTOGRAM_ANDROID_RESTORE_RESULT = "Android.RestoreResult";

    /**
     * Restore status is used to pass the result of any restore to Chrome's first run, so that it
     * can be recorded as a histogram.
     *
     * <p>These values are persisted to logs. Entries should not be renumbered and numeric values
     * should never be reused.
     *
     * <p>Used to record Android.RestoreResult histogram.
     */

    // LINT.IfChange(RestoreStatus)
    @IntDef({
        RestoreStatus.NO_RESTORE,
        RestoreStatus.RESTORE_COMPLETED,
        RestoreStatus.RESTORE_AFTER_FIRST_RUN,
        RestoreStatus.BROWSER_STARTUP_FAILED,
        RestoreStatus.ACCOUNT_NOT_FOUND,
        RestoreStatus.DEPRECATED_SIGNIN_TIMED_OUT,
        RestoreStatus.DEPRECATED_RESTORE_STATUS_RECORDED,
        RestoreStatus.SIGNIN_TIMED_OUT,
        RestoreStatus.RESTORE_STARTED_NOT_FINISHED,
        RestoreStatus.NO_SIGNED_IN_ACCOUNT_IN_BACKUP,
        RestoreStatus.ALREADY_SIGNED_IN,
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface RestoreStatus {
        // Values must match those in histogram.xml AndroidRestoreResult.
        int NO_RESTORE = 0;
        int RESTORE_COMPLETED = 1;
        int RESTORE_AFTER_FIRST_RUN = 2;
        int BROWSER_STARTUP_FAILED = 3;

        // Recorded if the backup contains a signed-in account record, but the corresponding account
        //  is not found on the device being restored.
        int ACCOUNT_NOT_FOUND = 4;

        // This enum value has taken the previous value indicating that the histogram has been
        // recorded, when it was introduced. Deprecating since the metric is polluted consequently.
        int DEPRECATED_SIGNIN_TIMED_OUT = 5;
        // Previously, DEPRECATED_RESTORE_STATUS_RECORDED was set when the histogram has been
        // recorded, to prevent additional histogram record. This magic value is being replaced by
        // the boolean pref RESTORE_STATUS_RECORDED.
        // This value is kept for legacy pref support.
        int DEPRECATED_RESTORE_STATUS_RECORDED = 6;
        int SIGNIN_TIMED_OUT = 7;

        // Recorded if `onRestore` was called but the restore flow died or timed out before it could
        // record a more specific result.
        int RESTORE_STARTED_NOT_FINISHED = 8;

        // No record found in the backup for the previous signed-in account.
        int NO_SIGNED_IN_ACCOUNT_IN_BACKUP = 9;

        // User already signed-in with an account.
        int ALREADY_SIGNED_IN = 10;

        int NUM_ENTRIES = ALREADY_SIGNED_IN + 1;
    }

    // LINT.ThenChange(/tools/metrics/histograms/metadata/android/enums.xml:AndroidRestoreResult)

    @VisibleForTesting
    static final String RESTORE_STATUS = ChromePreferenceKeys.BACKUP_RESTORE_STATUS;

    private static final String RESTORE_STATUS_RECORDED =
            ChromePreferenceKeys.BACKUP_RESTORE_STATUS_RECORDED;

    // Keep track of backup failures, so that we give up in the end on persistent problems.
    @VisibleForTesting
    static final String BACKUP_FAILURE_COUNT = ChromePreferenceKeys.BACKUP_FAILURE_COUNT;

    @VisibleForTesting static final int MAX_BACKUP_FAILURES = 5;

    // Bool entries from SharedPreferences that should be backed up / restored.
    static final Set<String> BACKUP_ANDROID_BOOL_PREFS =
            Collections.unmodifiableSet(
                    new LinkedHashSet<>(
                            List.of(
                                    ChromePreferenceKeys.FIRST_RUN_FLOW_COMPLETE,
                                    ChromePreferenceKeys.FIRST_RUN_LIGHTWEIGHT_FLOW_COMPLETE,
                                    ChromePreferenceKeys
                                            .PRIVACY_METRICS_REPORTING_PERMITTED_BY_POLICY,
                                    ChromePreferenceKeys
                                            .PRIVACY_METRICS_REPORTING_PERMITTED_BY_USER,
                                    ChromePreferenceKeys
                                            .PRIVACY_SHOULD_USE_METRICS_CHOICE_RESTRUCTURE)));

    // The supported PrefBackupSerializers, each responsible for allowlisting certain prefs for
    // backup & restore.
    static final List<PrefBackupSerializer> NATIVE_PREFS_SERIALIZERS =
            List.of(new DictPrefBackupSerializer(), new IntPrefBackupSerializer());

    // Key used to store the email of the signed-in account. This email is obtained from
    // IdentityManager during the backup.
    static final String SIGNED_IN_ACCOUNT_ID_KEY = "Chrome.SignIn.SignedInAccountGaiaIdBackup";

    // Timeout for running the background tasks, needs to be quite long since they may be doing
    // network access, but must be less than the 1 minute restore timeout to be useful.
    private static final long BACKGROUND_TASK_TIMEOUT_SECS = 20;

    // Timeout for the sign-in flow and related preferences commit.
    private static final long SIGNIN_TIMEOUT_SECS = 10;

    // LINT.IfChange(HistogramSpareFile)
    @VisibleForTesting
    public static final String HISTOGRAM_SPARE_FILE_NAME = "BrowserMetrics-spare.pma";

    @VisibleForTesting public static final int HISTOGRAM_SPARE_FILE_SIZE = 4 * 1024 * 1024;

    // LINT.ThenChange(/components/metrics/persistent_histograms.cc)

    private @MonotonicNonNull Profile mProfile;
    private @MonotonicNonNull IdentityManager mIdentityManager;
    private @MonotonicNonNull SigninManager mSigninManager;

    /**
     * Class to save and restore the backup state, used to decide if backups are needed. Since the
     * backup data is small, and stored as private data by the backup service, this can simply store
     * and compare a copy of the data.
     */
    private static final class BackupState {
        private final ArrayList<String> mNames;
        private final ArrayList<byte[]> mValues;

        @SuppressWarnings("unchecked")
        public BackupState(@Nullable ParcelFileDescriptor parceledState) throws IOException {
            if (parceledState == null) {
                mNames = new ArrayList<>();
                mValues = new ArrayList<>();
                return;
            }
            try (FileInputStream instream =
                            new FileInputStream(parceledState.getFileDescriptor());
                    ObjectInputStream in = new ObjectInputStream(instream)) {
                mNames = (ArrayList<String>) in.readObject();
                mValues = (ArrayList<byte[]>) in.readObject();
            } catch (ClassNotFoundException e) {
                throw new RuntimeException(e);
            }
        }

        public BackupState(ArrayList<String> names, ArrayList<byte[]> values) {
            mNames = names;
            mValues = values;
        }

        @Override
        public boolean equals(Object other) {
            if (!(other instanceof BackupState otherBackupState)) return false;
            return mNames.equals(otherBackupState.mNames)
                    && Arrays.deepEquals(mValues.toArray(), otherBackupState.mValues.toArray());
        }

        public void save(ParcelFileDescriptor parceledState) throws IOException {
            try (FileOutputStream outstream =
                            new FileOutputStream(parceledState.getFileDescriptor());
                    ObjectOutputStream out = new ObjectOutputStream(outstream)) {
                out.writeObject(mNames);
                out.writeObject(mValues);
            }
        }
    }

    private static final class RefreshTokensLoadedObserver
            implements IdentityManager.Observer, AutoCloseable {
        private final IdentityManager mIdentityManager;
        private final CountDownLatch mLatch;

        RefreshTokensLoadedObserver(IdentityManager identityManager, CountDownLatch latch) {
            mIdentityManager = identityManager;
            mLatch = latch;
            mIdentityManager.addObserver(this);
        }

        /* Implements IdentityManager.Observer */
        @Override
        public void onRefreshTokensLoaded(@RefreshTokensLoadingState int state) {
            mLatch.countDown();
        }

        /* Implements AutoCloseable */
        @Override
        public void close() {
            PostTask.runSynchronously(
                    TaskTraits.UI_DEFAULT, () -> mIdentityManager.removeObserver(this));
        }
    }

    @EnsuresNonNullIf({"mProfile", "mIdentityManager", "mSigninManager"})
    private boolean initializeBrowser() {
        // Workaround for https://crbug.com/40518724. The backup agent is sometimes being started in
        // a child process, before the child process loads its native library. If backup then loads
        // the native library the child process is left in a very confused state and crashes.
        if (ContentProcessInfo.inChildProcess()) {
            Log.e(TAG, "Backup agent started from child process");
            return false;
        }
        ChromeBrowserInitializer.getInstance().handleSynchronousStartup();
        mProfile = ProfileManager.getLastUsedRegularProfile();
        mSigninManager = assertNonNull(IdentityServicesProvider.get().getSigninManager(mProfile));
        mIdentityManager = mSigninManager.getIdentityManager();
        return true;
    }

    private static byte[] booleanToBytes(boolean value) {
        return value ? new byte[] {1} : new byte[] {0};
    }

    private static boolean bytesToBoolean(byte[] bytes) {
        return bytes[0] != 0;
    }

    @Override
    public void onBackup(
            @Nullable ParcelFileDescriptor oldState,
            BackupDataOutput data,
            ParcelFileDescriptor newState)
            throws IOException {
        final ArrayList<String> backupNames = new ArrayList<>();
        final ArrayList<byte[]> backupValues = new ArrayList<>();

        final AtomicReference<@Nullable AccountInfo> signedInAccount = new AtomicReference<>();

        // The native preferences can only be read on the UI thread.
        Boolean nativePrefsRead =
                PostTask.runSynchronously(
                        TaskTraits.UI_DEFAULT,
                        () -> {
                            // Start the browser if necessary, so that Chrome can access the native
                            // preferences. Although Chrome requests the backup, it doesn't happen
                            // immediately, so by the time it does Chrome may not be running.
                            if (!initializeBrowser()) return false;

                            signedInAccount.set(mIdentityManager.getPrimaryAccountInfo());

                            PrefService prefService = UserPrefs.get(mProfile);
                            for (PrefBackupSerializer serializer : NATIVE_PREFS_SERIALIZERS) {
                                for (Pair<String, byte[]> serializedNameAndValue :
                                        serializer.serializeAllowlistedPrefs(prefService)) {
                                    backupNames.add(serializedNameAndValue.first);
                                    backupValues.add(serializedNameAndValue.second);
                                }
                            }

                            return true;
                        });
        SharedPreferencesManager sharedPrefs = ChromeSharedPreferences.getInstance();

        if (!nativePrefsRead) {
            // Something went wrong reading the native preferences, skip the backup, but try again
            // later.
            int backupFailureCount = sharedPrefs.readInt(BACKUP_FAILURE_COUNT, 0) + 1;
            if (backupFailureCount >= MAX_BACKUP_FAILURES) {
                // Too many re-tries, give up and force an unconditional backup next time one is
                // requested.
                return;
            }
            sharedPrefs.writeInt(BACKUP_FAILURE_COUNT, backupFailureCount);
            if (oldState != null) {
                try {
                    // Copy the old state to the new state, so that next time Chrome only does a
                    // backup if necessary.
                    BackupState state = new BackupState(oldState);
                    state.save(newState);
                } catch (Exception e) {
                    // There was no old state, or it was corrupt; leave the newState unwritten,
                    // hence forcing an unconditional backup on the next attempt.
                }
            }
            // Ask Android to schedule a retry.
            new BackupManager(getBackupAgent()).dataChanged();
            return;
        }

        // The backup is going to work, clear the failure count.
        sharedPrefs.removeKey(BACKUP_FAILURE_COUNT);

        // Add the Android boolean prefs.
        for (String prefName : BACKUP_ANDROID_BOOL_PREFS) {
            if (sharedPrefs.contains(prefName)) {
                backupNames.add(ANDROID_DEFAULT_PREFIX + prefName);
                backupValues.add(booleanToBytes(sharedPrefs.readBoolean(prefName, false)));
            }
        }

        backupNames.add(ANDROID_DEFAULT_PREFIX + SIGNED_IN_ACCOUNT_ID_KEY);
        backupValues.add(
                ApiCompatibilityUtils.getBytesUtf8(
                        signedInAccount.get() == null
                                ? ""
                                : signedInAccount.get().getGaiaId().toString()));

        BackupState newBackupState = new BackupState(backupNames, backupValues);

        // Check if a backup is actually needed.
        try {
            BackupState oldBackupState = new BackupState(oldState);
            if (newBackupState.equals(oldBackupState)) {
                Log.i(TAG, "Nothing has changed since the last backup. Backup skipped.");
                newBackupState.save(newState);
                return;
            }
        } catch (IOException e) {
            // This will happen if Chrome has never written backup data, or if the backup status is
            // corrupt. Create a new backup in either case.
            Log.i(TAG, "Can't read backup status file");
        }

        // Write the backup data
        for (int i = 0; i < backupNames.size(); i++) {
            data.writeEntityHeader(backupNames.get(i), backupValues.get(i).length);
            data.writeEntityData(backupValues.get(i), backupValues.get(i).length);
        }

        // Remember the backup state.
        newBackupState.save(newState);

        Log.i(TAG, "Backup complete");
    }

    @Override
    public void onRestore(BackupDataInput data, int appVersionCode, ParcelFileDescriptor newState)
            throws IOException {
        // TODO(aberent) Check that this is not running on the UI thread. Doing so, however, makes
        // testing difficult since the test code runs on the UI thread.

        // TODO(https://crbug.com/353661640): Use return value to ensure `RestoreStatus` is provided
        //         by return statements.
        //
        // Non-timeout return statements in this method call `setRestoreStatus` before returning -
        // this is a fallback value that will be used if the restore flow times out or crashes.
        setRestoreStatus(RestoreStatus.RESTORE_STARTED_NOT_FINISHED);

        // Check that the user hasn't already seen FRE (not sure if this can ever happen, but if it
        // does then restoring the backup will overwrite the user's choices).
        if (FirstRunStatus.getFirstRunFlowComplete()
                || FirstRunStatus.getLightweightFirstRunFlowComplete()) {
            setRestoreStatus(RestoreStatus.RESTORE_AFTER_FIRST_RUN);
            Log.w(TAG, "Restore attempted after first run");
            return;
        }

        final ArrayList<String> backupNames = new ArrayList<>();
        final ArrayList<byte[]> backupValues = new ArrayList<>();

        @Nullable GaiaId restoredSignedInUserID = null;
        while (data.readNextHeader()) {
            String key = data.getKey();
            int dataSize = data.getDataSize();
            byte[] buffer = new byte[dataSize];
            data.readEntityData(buffer, 0, dataSize);
            if (key.equals(ANDROID_DEFAULT_PREFIX + SIGNED_IN_ACCOUNT_ID_KEY)) {
                String signedInUserId = new String(buffer);
                restoredSignedInUserID =
                        TextUtils.isEmpty(signedInUserId) ? null : new GaiaId(signedInUserId);
            } else {
                backupNames.add(key);
                backupValues.add(buffer);
            }
        }

        // If the backup contains no signed-in user, then don't restore anything.
        if (restoredSignedInUserID == null) {
            setRestoreStatus(RestoreStatus.NO_SIGNED_IN_ACCOUNT_IN_BACKUP);
            Log.i(TAG, "The backup doesn't contain any signed-in user, not restoring");
            return;
        }

        PostTask.runSynchronously(
                TaskTraits.UI_DEFAULT,
                () -> {
                    // Chrome library loading and metrics-related code below depend on PathUtils.
                    PathUtils.setPrivateDataDirectorySuffix(
                            SplitCompatApplication.PRIVATE_DATA_DIRECTORY_SUFFIX);
                });

        if (isMetricsReportingEnabled(backupNames, backupValues)) {
            try {
                enableRestoreFlowMetrics();
            } catch (IOException e) {
                // Couldn't enable metrics - log the error and try to proceed with the restore flow.
                Log.w(TAG, "Couldn't enable restore flow metrics", e);
            }
        }

        // Start and wait for the Async init tasks. This loads the library, and attempts to load the
        // first run variations seed. Since these are both slow it makes sense to run them in
        // parallel as Android AsyncTasks, reusing some of Chrome's async startup logic.
        //
        // Note that this depends on onRestore being run from a background thread, since
        // if it were called from the UI thread the broadcast would not be received until after it
        // exited.
        final CountDownLatch latch = new CountDownLatch(1);
        PostTask.runSynchronously(
                TaskTraits.UI_DEFAULT,
                () -> {
                    // TODO(crbug.com/40283943): Wait for AccountManagerFacade to load accounts.
                    createAsyncInitTaskRunner(latch)
                            .startBackgroundTasks(
                                    /* allocateChildConnection= */ false,
                                    /* fetchVariationSeed= */ true);
                });

        try {
            // Ignore result. It will only be false if it times out. Problems with fetching the
            // variation seed can be ignored, and other problems will either recover or be repeated
            // when Chrome is started synchronously.
            latch.await(BACKGROUND_TASK_TIMEOUT_SECS, TimeUnit.SECONDS);
        } catch (InterruptedException e) {
            // Should never happen, but can be ignored (as explained above) anyway.
        }

        // Chrome has to be running before it can check if the account exists. Because the native
        // library is already loaded Chrome startup should be fast.
        // Start the browser if necessary.
        boolean browserStarted =
                PostTask.runSynchronously(TaskTraits.UI_DEFAULT, this::initializeBrowser);
        if (!browserStarted) {
            // Something went wrong starting Chrome, skip the restore.
            setRestoreStatus(RestoreStatus.BROWSER_STARTUP_FAILED);
            return;
        }
        assertNonNull(mProfile);
        assertNonNull(mIdentityManager);
        assertNonNull(mSigninManager);

        final CountDownLatch accountsLatch = new CountDownLatch(1);
        try (var ignored =
                PostTask.runSynchronously(
                        TaskTraits.UI_DEFAULT, () -> countDownWhenAccountsLoaded(accountsLatch))) {
            // Explicit timeout is not needed here. In the scenario where accounts are not
            // available - the restore flow will be stopped several lines below. So, having an
            // explicit timeout would still result in the state not getting restored. Thus, it
            // is cleaner to just wait without an explicit timeout and rely on the BackupManager
            // killing the process if accounts never become available.
            accountsLatch.await();
        } catch (InterruptedException e) {
            // Normally, this shouldn't happen (Chrome process will just get killed). Use
            // `RESTORE_STARTED_NOT_FINISHED` as fallback in the unlikely scenario it happens.
            setRestoreStatus(RestoreStatus.RESTORE_STARTED_NOT_FINISHED);
            return;
        }

        @Nullable AccountInfo signedInAccountInfo =
                getDeviceAccountWithGaiaId(restoredSignedInUserID);

        // If the previously signed-in account not found on the device, then don't restore
        // anything.
        if (signedInAccountInfo == null) {
            setRestoreStatus(RestoreStatus.ACCOUNT_NOT_FOUND);
            Log.i(TAG, "Previously signed-in account is not found on the device, not restoring");
            return;
        }

        // Restore the native preferences on the UI thread
        PostTask.runSynchronously(
                TaskTraits.UI_DEFAULT,
                () -> {
                    PrefService prefService = UserPrefs.get(mProfile);
                    for (int i = 0; i < backupNames.size(); i++) {
                        for (PrefBackupSerializer s : NATIVE_PREFS_SERIALIZERS) {
                            if (s.tryDeserialize(
                                    prefService, backupNames.get(i), backupValues.get(i))) {
                                // Found the correct type.
                                break;
                            }
                        }
                    }

                    // TODO(crbug.com/332710541): Another commit is done for signed-in users in
                    // SigninManager.SignInCallback.onPrefsCommitted(). Do a single one instead.
                    ChromeBackupAgentImplJni.get().commitPendingPrefWrites(prefService);
                });

        // Now that everything looks good so restore the Android preferences.
        SharedPreferences.Editor editor = ChromeSharedPreferences.getInstance().getEditor();

        // Only restore preferences that we know about.
        int prefixLength = ANDROID_DEFAULT_PREFIX.length();
        for (int i = 0; i < backupNames.size(); i++) {
            String name = backupNames.get(i);
            if (name.startsWith(ANDROID_DEFAULT_PREFIX)) {
                String prefName = name.substring(prefixLength);
                if (BACKUP_ANDROID_BOOL_PREFS.contains(prefName)) {
                    editor.putBoolean(prefName, bytesToBoolean(backupValues.get(i)));
                }
            }
        }

        boolean hasPrimaryAccount =
                PostTask.runSynchronously(
                        TaskTraits.UI_DEFAULT, () -> mIdentityManager.hasPrimaryAccount());
        if (!hasPrimaryAccount) {
            editor.apply();
            signInAndWaitForResult(signedInAccountInfo);
        } else {
            setRestoreStatus(RestoreStatus.ALREADY_SIGNED_IN);
        }
        Log.i(TAG, "Restore complete");
    }

    private boolean isMetricsReportingEnabled(
            ArrayList<String> backupNames, ArrayList<byte[]> backupValues) {
        Predicate<String> prefGetter =
                (String prefName) -> {
                    int index = backupNames.indexOf(ANDROID_DEFAULT_PREFIX + prefName);
                    return index != -1 && bytesToBoolean(backupValues.get(index));
                };
        return prefGetter.test(ChromePreferenceKeys.PRIVACY_METRICS_REPORTING_PERMITTED_BY_POLICY)
                && prefGetter.test(
                        ChromePreferenceKeys.PRIVACY_METRICS_REPORTING_PERMITTED_BY_USER);
    }

    // TODO(crbug.com/338972271): Find a less hacky fix for restore flow metrics.
    private void enableRestoreFlowMetrics() throws IOException {
        File dataDirectory = new File(PathUtils.getDataDirectory());
        if (!dataDirectory.exists()) {
            dataDirectory.mkdir();
        }

        // Native code checks the whether metrics are enabled early during start-up - before
        // the restore flow can set the correct value in the Local State. To work around this,
        // create an empty file - the existence of this file will be used as the default value
        // for UMA reporting. It is safe to do here, because we know that metrics state will be
        // restored to enabled (due to the check above).
        final String consentFileName = "Consent To Send Stats";
        File consentFile = new File(dataDirectory, consentFileName);
        if (!consentFile.exists()) {
            consentFile.createNewFile();
        }

        // Chrome's process will be terminated after the restore flow is finished. To ensure
        // metrics from the restore process survive until the post-restore run and actually get
        // uploaded - persistent histograms should be backed by a memory-mapped file. This
        // memory-mapped file mechanic requires a spare file on Android (otherwise, histograms
        // are stored in memory, without the backing file and will be lost after the restore
        // process is finished). Normally, a spare file is created by the previous run of
        // Chrome. However, since the restore flow is the very first run for this particular
        // install - there won't be a spare file to be used, breaking persistent histograms and
        // thus restore flow metrics. To work around this issue and still get metrics from the
        // restore flow - create a spare file manually.
        File spareFile = new File(dataDirectory, HISTOGRAM_SPARE_FILE_NAME);
        try (OutputStream outputStream = new FileOutputStream(spareFile)) {
            // Zero-initialize the whole file to make sure the space is actually allocated and it
            // can be used for persisting histograms.
            byte[] buffer = new byte[8192];
            for (int writtenBytes = 0; writtenBytes < HISTOGRAM_SPARE_FILE_SIZE; ) {
                int writeSize = Math.min(buffer.length, HISTOGRAM_SPARE_FILE_SIZE - writtenBytes);
                outputStream.write(buffer, 0, writeSize);
                writtenBytes += writeSize;
            }
        } catch (IOException e) {
            // The writing failed in the middle - delete the file.
            spareFile.delete();
            throw e;
        }
    }

    @VisibleForTesting
    AsyncInitTaskRunner createAsyncInitTaskRunner(final CountDownLatch latch) {
        return new AsyncInitTaskRunner() {
            @Override
            protected void onSuccess() {
                latch.countDown();
            }

            @Override
            protected void onFailure(Exception failureCause) {
                // Ignore failure. Problems with the variation seed can be ignored, and other
                // problems will either recover or be repeated when Chrome is started synchronously.
                latch.countDown();
            }
        };
    }

    private @Nullable RefreshTokensLoadedObserver countDownWhenAccountsLoaded(
            CountDownLatch accountsLatch) {
        if (SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            assertNonNull(mIdentityManager);
            if (mIdentityManager.getRefreshTokensLoadingState()
                    != RefreshTokensLoadingState.IN_PROGRESS) {
                accountsLatch.countDown();
                return null;
            }
            return new RefreshTokensLoadedObserver(mIdentityManager, accountsLatch);
        }
        AccountManagerFacadeProvider.getInstance()
                .getAccounts()
                .then(
                        (ignored) -> {
                            accountsLatch.countDown();
                        });
        return null;
    }

    private @Nullable AccountInfo getDeviceAccountWithGaiaId(@Nullable GaiaId accountGaiaId) {
        if (accountGaiaId == null) {
            return null;
        }

        return PostTask.<@Nullable AccountInfo>runSynchronously(
                TaskTraits.UI_DEFAULT,
                () -> {
                    return AccountUtils.findAccountByGaiaId(getAccounts(), accountGaiaId);
                });
    }

    private List<AccountInfo> getAccounts() {
        if (SigninFeatureMap.isEnabled(
                SigninFeatures.MAKE_IDENTITY_MANAGER_SOURCE_OF_ACCOUNTS_PART2)) {
            assertNonNull(mIdentityManager);
            if (mIdentityManager.getRefreshTokensLoadingState()
                    != RefreshTokensLoadingState.SUCCEEDED) {
                return List.of();
            }
            return mIdentityManager.getExtendedAccountInfoForAccountsWithRefreshToken();
        }
        return AccountManagerFacadeProvider.getInstance().getAccounts().getResult();
    }

    private void signInAndWaitForResult(AccountInfo accountInfo) {
        final CountDownLatch latch = new CountDownLatch(1);
        SigninManager.SignInCallback signInCallback =
                new SigninManager.SignInCallback() {
                    @Override
                    public void onSignInComplete() {
                        // Sign-in preferences need to be committed for the sign-in to be effective.
                        // Therefore the count down is done in `onPrefsCommitted` instead.
                    }

                    @Override
                    public void onPrefsCommitted() {
                        latch.countDown();
                    }

                    @Override
                    public void onSignInAborted() {
                        // Ignore failure as Chrome will simply remain signed-out otherwise, and the
                        // user is still able to sign-in manually after opening Chrome.
                        latch.countDown();
                    }
                };

        signIn(accountInfo, signInCallback);

        try {
            // Wait the sign-in to finish the restore. Otherwise, the account info request will be
            // cancelled one the restore ends. Timeout can be ignored as Chrome will simply remain
            // signed-out otherwise, and the user is still able to sign-in manually after opening
            // Chrome.
            boolean success = latch.await(SIGNIN_TIMEOUT_SECS, TimeUnit.SECONDS);
            int status = success ? RestoreStatus.RESTORE_COMPLETED : RestoreStatus.SIGNIN_TIMED_OUT;
            setRestoreStatus(status);
        } catch (InterruptedException e) {
            // Exception can be ignored as explained above.
            setRestoreStatus(RestoreStatus.SIGNIN_TIMED_OUT);
        }
    }

    private void signIn(AccountInfo accountInfo, SigninManager.SignInCallback callback) {
        assertNonNull(mIdentityManager);
        assertNonNull(mSigninManager);
        PostTask.runSynchronously(
                TaskTraits.UI_DEFAULT,
                () -> {
                    if (mIdentityManager.hasPrimaryAccount()) {
                        // This may happen if the user is supervised as they will be signed in via
                        // {@link SigninChecker}.
                        callback.onSignInAborted();
                        return;
                    }

                    Callback<Boolean> accountManagedCallback =
                            (isManaged) -> {
                                // If restoring a managed account, the user most likely already
                                // accepted account management previously and we don't have the
                                // ability to re-show the confirmation dialog here anyways.
                                if (isManaged) {
                                    mSigninManager.setUserAcceptedAccountManagement(true);
                                }
                                mSigninManager.runAfterOperationInProgress(
                                        () ->
                                                mSigninManager.signin(
                                                        accountInfo,
                                                        SigninAccessPoint
                                                                .POST_DEVICE_RESTORE_BACKGROUND_SIGNIN,
                                                        callback));
                            };

                    mSigninManager.isAccountManaged(accountInfo, accountManagedCallback);
                });
    }

    /**
     * Get the saved result of any restore that may have happened.
     *
     * @return the restore status, a RestoreStatus value.
     */
    @VisibleForTesting
    static @RestoreStatus int getRestoreStatus() {
        return ChromeSharedPreferences.getInstance()
                .readInt(RESTORE_STATUS, RestoreStatus.NO_RESTORE);
    }

    /**
     * Save the restore status for later transfer to a histogram, and reset histogram recorded
     * status if needed.
     *
     * @param status the status.
     */
    @VisibleForTesting
    static void setRestoreStatus(@RestoreStatus int status) {
        assert status != RestoreStatus.DEPRECATED_RESTORE_STATUS_RECORDED
                && status != RestoreStatus.DEPRECATED_SIGNIN_TIMED_OUT;

        ChromeSharedPreferences.getInstance().writeInt(RESTORE_STATUS, status);
        if (isRestoreStatusRecorded()) {
            setRestoreStatusRecorded(false);
        }
    }

    /**
     * Get from the saved values whether the restore status histogram has been recorded.
     *
     * @return Whether the restore status has been recorded.
     */
    @VisibleForTesting
    static boolean isRestoreStatusRecorded() {
        return ChromeSharedPreferences.getInstance().readBoolean(RESTORE_STATUS_RECORDED, false);
    }

    /**
     * Save the value indicating whether the restore status histogram has been recorded.
     *
     * @param isRecorded Whether the restore status is recorded.
     */
    @VisibleForTesting
    static void setRestoreStatusRecorded(boolean isRecorded) {
        ChromeSharedPreferences.getInstance().writeBoolean(RESTORE_STATUS_RECORDED, isRecorded);
    }

    /** Record the restore histogram. To be called from Chrome itself once it is running. */
    public static void recordRestoreHistogram() {
        boolean isStatusRecorded = isRestoreStatusRecorded();
        // Ensure restore status is only recorded once.
        if (isStatusRecorded) {
            return;
        }

        @RestoreStatus int restoreStatus = getRestoreStatus();
        if (restoreStatus != RestoreStatus.DEPRECATED_RESTORE_STATUS_RECORDED
                && restoreStatus != RestoreStatus.DEPRECATED_SIGNIN_TIMED_OUT) {
            RecordHistogram.recordEnumeratedHistogram(
                    HISTOGRAM_ANDROID_RESTORE_RESULT, restoreStatus, RestoreStatus.NUM_ENTRIES);
        }
        setRestoreStatusRecorded(true);
    }

    @NativeMethods
    interface Natives {
        // See PrefService::CommitPendingWrite().
        void commitPendingPrefWrites(@JniType("PrefService*") PrefService prefService);
    }
}
