// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;
import android.os.Bundle;
import android.text.TextUtils;
import android.util.Pair;
import android.util.SparseBooleanArray;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.Log;
import org.chromium.base.StreamUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.BackgroundOnlyAsyncTask;
import org.chromium.base.task.SequencedTaskRunner;
import org.chromium.base.task.TaskRunner;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabPersistenceFileInfo;
import org.chromium.chrome.browser.tabmodel.TabPersistencePolicy;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;

import java.io.BufferedInputStream;
import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.UUID;
import java.util.concurrent.ExecutionException;

/** Handles the Custom Tab specific behaviors of tab persistence. */
@NullMarked
public class CustomTabTabPersistencePolicy implements TabPersistencePolicy {
    private static final String TAG = "tabmodel";

    private static final String KEY_CUSTOM_TAB_ACTIVITY_ID =
            "org.chromium.chrome.browser.customtabs.ACTIVITY_ID";

    /** Prefix of the metadata file tag for active, live Custom Tabs. */
    static final String ACTIVE_METADATA_TAG_PREFIX = "_active_";

    /** Prefix of the metadata file tag for retired Custom Tabs. */
    private static final String RETIRED_METADATA_TAG_PREFIX = "_retired_";

    /** Full filename prefix for active Custom Tab metadata files ({@code tab_state_active_}). */
    static final String ACTIVE_METADATA_FILE_PREFIX =
            TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + ACTIVE_METADATA_TAG_PREFIX;

    /** Full filename prefix for retired Custom Tab metadata files ({@code tab_state_retired_}). */
    public static final String RETIRED_METADATA_FILE_PREFIX =
            TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + RETIRED_METADATA_TAG_PREFIX;

    /** Filename of the canonical metadata file holding closed tabs for the app/account. */
    public static final String APP_METADATA_FILE_NAME =
            TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + "_app";

    /**
     * Prevents two clean up tasks from getting created simultaneously. Also protects against
     * incorrectly interleaving create/run/cancel on the task.
     */
    private static final Object CLEAN_UP_TASK_LOCK = new Object();

    /**
     * Tracks activity IDs of Custom Tab activities whose instance state has been saved via {@link
     * #saveToBundle(Bundle)}. This protects their metadata files from being deleted by cleanup
     * tasks if Android destroys the backgrounded activity under memory pressure before it is
     * recreated.
     */
    private static final Set<String> sSavedActivityIds = new HashSet<>();

    private static @Nullable AsyncTask<@Nullable Void> sCleanupTask;

    // LINT.IfChange(CustomTabsOpenType)
    @IntDef({
        CustomTabsOpenType.NEW,
        CustomTabsOpenType.RESTORE_OK,
        CustomTabsOpenType.RESTORE_FAIL,
    })
    @interface CustomTabsOpenType {
        int NEW = 0;
        // int OMNIBOX = 1; // Obsolete.
        int RESTORE_OK = 2;
        int RESTORE_FAIL = 3;
        int COUNT = 4;
    }

    // LINT.ThenChange(/tools/metrics/histograms/metadata/custom_tabs/enums.xml:CustomTabsOpenType)

    private final int mTaskId;
    private final String mActivityId;
    private final boolean mShouldRestore;
    private final boolean mIsLegacyRestore;
    private final boolean mIsTabbedCct;
    private final @Nullable String mClientPackageName;
    private final @Nullable String mAccountId;

    private @Nullable AsyncTask<@Nullable Void> mInitializationTask;
    private @Nullable SequencedTaskRunner mTaskRunner;
    private volatile @Nullable File mStateDirectory;
    private boolean mDestroyed;

    /**
     * Constructs a persistence policy that handles Custom Tab specific persistence behaviors.
     *
     * @param profileToken The token of the regular profile.
     * @param activity The hosting Custom Tab {@link Activity}.
     * @param savedInstanceState The saved instance state bundle, or null.
     * @param intentDataProvider The {@link BrowserServicesIntentDataProvider} for the Custom Tab.
     */
    public CustomTabTabPersistencePolicy(
            ProfileToken profileToken,
            Activity activity,
            @Nullable Bundle savedInstanceState,
            @Nullable BrowserServicesIntentDataProvider intentDataProvider) {
        mTaskId = activity.getTaskId();
        mIsTabbedCct = intentDataProvider != null && intentDataProvider.isTabbedCctEnabled();
        if (mIsTabbedCct) {
            assumeNonNull(intentDataProvider);
            mClientPackageName = resolveClientPackageName(intentDataProvider);
            mAccountId = intentDataProvider.getTabbedCctAccountId();
        } else {
            mClientPackageName = null;
            mAccountId = null;
        }

        String savedActivityId =
                savedInstanceState != null
                        ? savedInstanceState.getString(KEY_CUSTOM_TAB_ACTIVITY_ID)
                        : null;
        if (savedActivityId != null) {
            sSavedActivityIds.remove(savedActivityId);
            mActivityId = savedActivityId;
        } else if (mIsTabbedCct) {
            mActivityId = ACTIVE_METADATA_TAG_PREFIX + mTaskId + "_" + UUID.randomUUID().toString();
        } else {
            mActivityId = mTaskId + "_" + UUID.randomUUID().toString();
        }
        mShouldRestore = savedInstanceState != null;
        mIsLegacyRestore = mShouldRestore && savedActivityId == null;
    }

    /**
     * Constructor for slightly simplifying testing.
     *
     * @param profileToken The token of the regular profile.
     * @param taskId The task ID that the owning Custom Tab is in.
     * @param shouldRestore Whether an attempt to restore tab state information should be done on
     *     startup.
     */
    @VisibleForTesting
    CustomTabTabPersistencePolicy(ProfileToken profileToken, int taskId, boolean shouldRestore) {
        mTaskId = taskId;
        mActivityId = Integer.toString(taskId);
        mShouldRestore = shouldRestore;
        mIsLegacyRestore = false;
        mIsTabbedCct = false;
        mClientPackageName = null;
        mAccountId = null;
    }

    private static @Nullable String resolveClientPackageName(
            BrowserServicesIntentDataProvider intentDataProvider) {
        String packageName = intentDataProvider.getClientPackageName();
        return !TextUtils.isEmpty(packageName)
                ? packageName
                : intentDataProvider.getClientPackageNameIdentitySharing();
    }

    /** Returns the verified client package name, or null if not in tabbed CCT mode. */
    @Nullable String getClientPackageName() {
        return mClientPackageName;
    }

    /** Returns the account ID from the launch intent, or null if not set. */
    @Nullable String getAccountId() {
        return mAccountId;
    }

    /** Returns the unique identifier for this Custom Tab activity's tab persistence state. */
    String getActivityId() {
        return mActivityId;
    }

    /** Saves the activity ID to the outState bundle so it can be restored on recreation. */
    public void saveToBundle(Bundle outState) {
        outState.putString(KEY_CUSTOM_TAB_ACTIVITY_ID, mActivityId);
        sSavedActivityIds.add(mActivityId);
    }

    /**
     * Removes this activity's ID from {@link #sSavedActivityIds} when the activity is resumed or
     * finished.
     */
    public void removeSavedActivityId() {
        sSavedActivityIds.remove(mActivityId);
    }

    static void resetSavedActivityIdsForTesting() {
        sSavedActivityIds.clear();
    }

    @Override
    public File getOrCreateStateDirectory() {
        if (mStateDirectory == null) {
            mStateDirectory =
                    mIsTabbedCct
                            ? TabStateDirectory.getOrCreateCustomTabAppStateDirectory(
                                    assumeNonNull(mClientPackageName), mAccountId)
                            : TabStateDirectory.getOrCreateCustomTabModeStateDirectory();
        }
        return mStateDirectory;
    }

    @Override
    public String getMetadataFileName() {
        return TabMetadataFileManager.getMetadataFileName(mActivityId);
    }

    @Override
    public boolean shouldMergeOnStartup() {
        return false;
    }

    @Override
    public @Nullable String getMetadataFileNameToBeMerged() {
        return null;
    }

    @Override
    @SuppressWarnings("NullAway") // executeOnTaskRunner() drops null information.
    public boolean performInitialization(TaskRunner taskRunner) {
        mInitializationTask =
                new BackgroundOnlyAsyncTask<@Nullable Void>() {
                    @Override
                    protected @Nullable Void doInBackground() {
                        File stateDir = getOrCreateStateDirectory();
                        File metadataFile = new File(stateDir, getMetadataFileName());
                        if (mIsLegacyRestore && !metadataFile.exists()) {
                            File legacyMetadataFile =
                                    new File(
                                            stateDir,
                                            TabMetadataFileManager.getMetadataFileName(
                                                    Integer.toString(mTaskId)));
                            if (legacyMetadataFile.exists()) {
                                // Migrate legacy taskId-named metadata file saved by an older
                                // version of Chrome to the new activity UUID metadata file name.
                                if (!legacyMetadataFile.renameTo(metadataFile)) {
                                    Log.e(
                                            TAG,
                                            "Failed to rename legacy file: %s to %s",
                                            legacyMetadataFile,
                                            metadataFile);
                                }
                            }
                        }
                        if (!mShouldRestore) {
                            RecordHistogram.recordEnumeratedHistogram(
                                    "CustomTabs.OpenType",
                                    CustomTabsOpenType.NEW,
                                    CustomTabsOpenType.COUNT);
                        } else if (metadataFile.exists()) {
                            RecordHistogram.recordEnumeratedHistogram(
                                    "CustomTabs.OpenType",
                                    CustomTabsOpenType.RESTORE_OK,
                                    CustomTabsOpenType.COUNT);
                        } else {
                            RecordHistogram.recordEnumeratedHistogram(
                                    "CustomTabs.OpenType",
                                    CustomTabsOpenType.RESTORE_FAIL,
                                    CustomTabsOpenType.COUNT);
                        }
                        if (metadataFile.exists()) {
                            if (mShouldRestore) {
                                if (!metadataFile.setLastModified(System.currentTimeMillis())) {
                                    Log.e(
                                            TAG,
                                            "Unable to update last modified time: %s",
                                            metadataFile);
                                }
                            } else {
                                if (!metadataFile.delete()) {
                                    Log.e(TAG, "Failed to delete file: %s", metadataFile);
                                }
                            }
                        }
                        return null;
                    }
                }.executeOnTaskRunner(taskRunner);

        return true;
    }

    @Override
    public void waitForInitializationToFinish() {
        if (mInitializationTask == null) return;
        try {
            mInitializationTask.get();
        } catch (InterruptedException | ExecutionException e) {
            // Ignore and proceed.
        }
    }

    @Override
    public boolean isMergeInProgress() {
        return false;
    }

    @Override
    public void setMergeInProgress(boolean isStarted) {
        assert false : "Merge not supported in Custom Tabs";
    }

    @Override
    public void cancelCleanupInProgress() {
        synchronized (CLEAN_UP_TASK_LOCK) {
            if (sCleanupTask != null) sCleanupTask.cancel(true);
        }
    }

    @Override
    public void cleanupUnusedFiles(Callback<TabPersistenceFileInfo> tabDataToDelete) {
        synchronized (CLEAN_UP_TASK_LOCK) {
            if (sCleanupTask != null) sCleanupTask.cancel(true);
            sCleanupTask = new CleanUpTabStateDataTask(tabDataToDelete);
            sCleanupTask.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
        }
    }

    @Override
    public void setTabContentManager(@Nullable TabContentManager cache) {}

    @Override
    public void notifyStateLoaded(int tabCountAtStartup) {}

    @Override
    public void destroy() {
        mDestroyed = true;
    }

    @Override
    public void setTaskRunner(SequencedTaskRunner taskRunner) {
        mTaskRunner = taskRunner;
    }

    @Override
    public @Nullable SequencedTaskRunner getTaskRunner() {
        return mTaskRunner;
    }

    /** Triggers an async deletion of the tab state metadata file. */
    public void deleteMetadataStateFileAsync() {
        sSavedActivityIds.remove(mActivityId);
        assert mTaskRunner != null;
        mTaskRunner.execute(
                () -> {
                    waitForInitializationToFinish();
                    File stateDir = getOrCreateStateDirectory();
                    File metadataFile = new File(stateDir, getMetadataFileName());
                    if (metadataFile.exists() && !metadataFile.delete()) {
                        Log.e(TAG, "Failed to delete file: %s", metadataFile);
                    }
                });
    }

    /**
     * Triggers an async rename of the active metadata file ({@code
     * tab_state_active_<taskId>_<uuid>}) to a retired metadata file ({@code
     * tab_state_retired_<taskId>_<uuid>_<timestamp>}).
     */
    public void retireMetadataStateFileAsync() {
        sSavedActivityIds.remove(mActivityId);
        assert mTaskRunner != null;
        mTaskRunner.execute(
                () -> {
                    waitForInitializationToFinish();
                    File stateDir = getOrCreateStateDirectory();
                    File metadataFile = new File(stateDir, getMetadataFileName());
                    if (!metadataFile.exists()) return;
                    String retiredFileName = getRetiredMetadataFileName(System.currentTimeMillis());
                    File retiredFile = new File(stateDir, retiredFileName);
                    if (!metadataFile.renameTo(retiredFile)) {
                        Log.e(TAG, "Failed to retire file: %s to %s", metadataFile, retiredFile);
                    }
                });
    }

    private String getRetiredMetadataFileName(long timestampMillis) {
        String idSuffix =
                mActivityId.startsWith(ACTIVE_METADATA_TAG_PREFIX)
                        ? mActivityId.substring(ACTIVE_METADATA_TAG_PREFIX.length())
                        : mActivityId;
        return RETIRED_METADATA_FILE_PREFIX + idSuffix + "_" + timestampMillis;
    }

    /**
     * Get all current Tab IDs used by the specified activity.
     *
     * @param activity The activity whose tab IDs are to be collected from.
     * @param tabIds Where the tab IDs should be added to.
     */
    private static void getAllTabIdsForActivity(
            BaseCustomTabActivity activity, Set<Integer> tabIds) {
        if (activity == null) return;
        TabModelSelector selector = activity.getTabModelSelector();
        if (selector == null) return;
        List<TabModel> models = selector.getModels();
        for (int i = 0; i < models.size(); i++) {
            TabModel model = models.get(i);
            for (Tab tab : model) {
                tabIds.add(tab.getId());
            }
        }
    }

    /**
     * Gathers all of the tab IDs and task IDs for all currently live Custom Tabs.
     *
     * @param liveTabIds Where tab IDs will be added.
     * @param liveTaskIds Where task IDs will be added.
     */
    @VisibleForTesting
    protected static void getAllLiveTabAndTaskIds(
            Set<Integer> liveTabIds, Set<Integer> liveTaskIds) {
        ThreadUtils.assertOnUiThread();

        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (activity instanceof BaseCustomTabActivity customActivity) {
                getAllTabIdsForActivity(customActivity, liveTabIds);
                liveTaskIds.add(customActivity.getTaskId());
            }
        }
    }

    /**
     * Gathers all of the tab IDs and activity/task IDs for all currently live Custom Tabs.
     *
     * @param liveTabIds Where tab IDs will be added.
     * @param liveActivityIds Where activity IDs (and stringified task IDs) will be added.
     */
    protected static void getAllLiveTabAndActivityIds(
            Set<Integer> liveTabIds, Set<String> liveActivityIds) {
        ThreadUtils.assertOnUiThread();

        liveActivityIds.addAll(sSavedActivityIds);
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (activity instanceof BaseCustomTabActivity customActivity) {
                getAllTabIdsForActivity(customActivity, liveTabIds);
                liveActivityIds.add(
                        customActivity.getCustomTabTabPersistencePolicy().getActivityId());
                liveActivityIds.add(Integer.toString(customActivity.getTaskId()));
            }
        }
    }

    private class CleanUpTabStateDataTask extends AsyncTask<@Nullable Void> {
        private final Callback<TabPersistenceFileInfo> mTabDataToDeleteCallback;

        private @Nullable Set<Integer> mUnreferencedTabIds;
        private @Nullable Set<Integer> mAppReferencedTabIds;
        private @Nullable List<File> mDeletableMetadataFiles;
        private @Nullable Map<File, SparseBooleanArray> mTabIdsByMetadataFile;

        CleanUpTabStateDataTask(Callback<TabPersistenceFileInfo> storedTabDataToDeleteCallback) {
            mTabDataToDeleteCallback = storedTabDataToDeleteCallback;
        }

        /**
         * Releases the static reference to this task (and the external callback it retains). Only
         * clears {@link #sCleanupTask} if it still points to this task, to avoid wiping out a newer
         * task scheduled while this one was still finishing.
         */
        private void clearCleanupTask() {
            synchronized (CLEAN_UP_TASK_LOCK) {
                if (sCleanupTask == this) {
                    sCleanupTask = null;
                }
            }
        }

        @Override
        protected @Nullable Void doInBackground() {
            if (mDestroyed) return null;

            mTabIdsByMetadataFile = new HashMap<>();
            mUnreferencedTabIds = new HashSet<>();
            mAppReferencedTabIds = new HashSet<>();

            File[] stateFiles = getOrCreateStateDirectory().listFiles();
            if (stateFiles == null) return null;

            Set<Integer> allTabIds = new HashSet<>();
            Set<Integer> allReferencedTabIds = new HashSet<>();
            List<File> metadataFiles = new ArrayList<>();
            for (File file : stateFiles) {
                String fileName = file.getName();
                if (TabMetadataFileManager.isMetadataFile(fileName)) {
                    SparseBooleanArray tabIds = new SparseBooleanArray();
                    getTabsFromStateFile(tabIds, file);
                    boolean isAppMetadataFile = APP_METADATA_FILE_NAME.equals(fileName);
                    for (int i = 0; i < tabIds.size(); i++) {
                        int tabId = tabIds.keyAt(i);
                        allReferencedTabIds.add(tabId);
                        if (isAppMetadataFile) {
                            mAppReferencedTabIds.add(tabId);
                        }
                    }
                    // Never mark the canonical per-app metadata file for deletion; its lifecycle is
                    // managed by CustomTabAppTabModelOrchestrator.
                    if (!isAppMetadataFile) {
                        metadataFiles.add(file);
                        mTabIdsByMetadataFile.put(file, tabIds);
                    }
                    continue;
                }

                Pair<Integer, Boolean> tabInfo =
                        TabStateFileManager.parseInfoFromFilename(fileName);
                if (tabInfo == null) continue;
                allTabIds.add(tabInfo.first);
            }

            mUnreferencedTabIds.addAll(allTabIds);
            mUnreferencedTabIds.removeAll(allReferencedTabIds);

            mDeletableMetadataFiles =
                    CustomTabFileUtils.getFilesForDeletion(
                            System.currentTimeMillis(), metadataFiles);
            return null;
        }

        @Override
        protected void onPostExecute(@Nullable Void unused) {
            TabPersistenceFileInfo tabDataToDelete = new TabPersistenceFileInfo();
            if (mDestroyed) {
                mTabDataToDeleteCallback.onResult(tabDataToDelete);
                clearCleanupTask();
                return;
            }

            assumeNonNull(mUnreferencedTabIds);
            assumeNonNull(mAppReferencedTabIds);
            assumeNonNull(mDeletableMetadataFiles);
            assumeNonNull(mTabIdsByMetadataFile);
            if (mUnreferencedTabIds.isEmpty() && mDeletableMetadataFiles.isEmpty()) {
                mTabDataToDeleteCallback.onResult(tabDataToDelete);
                clearCleanupTask();
                return;
            }

            Set<Integer> liveTabIds = new HashSet<>();
            Set<String> liveActivityIds = new HashSet<>();
            getAllLiveTabAndActivityIds(liveTabIds, liveActivityIds);

            for (Integer unreferencedTabId : mUnreferencedTabIds) {
                // Ignore tabs that are referenced by live activities as they might not have been
                // able to write out their state yet.
                if (liveTabIds.contains(unreferencedTabId)) continue;

                // The tab state is not referenced by any current activities or any metadata files,
                // so mark it for deletion.
                tabDataToDelete.addTabStateFileInfo(unreferencedTabId, false);
            }

            for (int i = 0; i < mDeletableMetadataFiles.size(); i++) {
                File metadataFile = mDeletableMetadataFiles.get(i);
                String id = TabMetadataFileManager.getMetadataFileUniqueTag(metadataFile.getName());
                if (id.isEmpty()) {
                    assert false : "Unexpected tab metadata file found: " + metadataFile.getName();
                    continue;
                }

                // Ignore the metadata file if it belongs to a currently live
                // BaseCustomTabActivity or an activity saved for recreation.
                if (liveActivityIds.contains(id)) continue;

                tabDataToDelete.addMetadataFile(metadataFile.getName());

                SparseBooleanArray unusedTabIds = mTabIdsByMetadataFile.get(metadataFile);
                if (unusedTabIds == null) continue;
                for (int j = 0; j < unusedTabIds.size(); j++) {
                    int tabId = unusedTabIds.keyAt(j);
                    if (liveTabIds.contains(tabId) || mAppReferencedTabIds.contains(tabId)) {
                        continue;
                    }
                    tabDataToDelete.addTabStateFileInfo(tabId, false);
                }
            }

            mTabDataToDeleteCallback.onResult(tabDataToDelete);

            clearCleanupTask();
        }

        private void getTabsFromStateFile(SparseBooleanArray tabIds, File metadataFile) {
            DataInputStream stream = null;
            try {
                stream =
                        new DataInputStream(
                                new BufferedInputStream(new FileInputStream(metadataFile)));
                TabMetadataFileManager.readSavedMetadataFile(stream, /* callback= */ null, tabIds);
            } catch (Exception e) {
                Log.e(TAG, "Unable to read state for %s", metadataFile.getName(), e);
            } finally {
                StreamUtil.closeQuietly(stream);
            }
        }

        @Override
        protected void onCancelled(@Nullable Void result) {
            super.onCancelled(null);
            clearCleanupTask();
        }
    }

    @Override
    public void getAllTabIds(Callback<SparseBooleanArray> tabIdsCallback) {
        // This function is currently only used for PersistedTabData maintenance.
        // PersistedTabData doesn't currently support Custom Tabs.
        assert false : "Not currently supported for Custom Tabs";
    }
}
