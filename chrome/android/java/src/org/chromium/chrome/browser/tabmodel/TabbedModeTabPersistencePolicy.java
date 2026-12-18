// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.util.Pair;
import android.util.SparseBooleanArray;
import android.util.SparseIntArray;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.PathUtils;
import org.chromium.base.StreamUtil;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.proto.ProfileTokenProtos.ProfileToken;
import org.chromium.chrome.browser.tab.TabId;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;

import java.io.BufferedInputStream;
import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Supplier;

/** Handles the Tabbed mode specific behaviors of tab persistence. */
@NullMarked
public class TabbedModeTabPersistencePolicy implements TabPersistencePolicy {
    private static final String TAG = "tabmodel";

    // This shared prefs file was used for storing tab group session counts. It is no longer in use.
    private static final String LEGACY_TAB_GROUP_PREFS_FILE = "tab_group_pref";

    // This shared prefs file was used for storing tab properties to use before tabs had loaded for
    // tab switching surfaces.
    private static final String LEGACY_TAB_ATTRIBUTE_CACHE_FILE = "tab_attribute_cache";

    // This shared prefs file was used for migration to TabCollectionTabModelImpl. It is no longer
    // in use.
    private static final String LEGACY_TAB_COLLECTION_MIGRATION_FILE =
            "tab_collection_migration_util_shared_prefs";

    /**
     * Prevents two clean up tasks from getting created simultaneously. Also protects against
     * incorrectly interleaving create/run/cancel on the task.
     */
    private static final Object CLEAN_UP_TASK_LOCK = new Object();

    /** Tracks whether tabs from two TabPersistentStores tabs are being merged together. */
    // TODO(crbug.com/40131185): Transit AtomicBoolean to an AtomicInteger to keep track the task id
    //        of activity being merged.
    private static final AtomicBoolean MERGE_IN_PROGRESS = new AtomicBoolean();

    private static @Nullable AsyncTask<Void> sCleanupTask;

    private final String mMetadataFileName;
    private final @Nullable String mOtherWindowTag;
    private final boolean mMergeTabsOnStartup;
    private final int mMaxSelectors;

    private @Nullable TabContentManager mTabContentManager;
    private @Nullable Supplier<Boolean> mIsRecreatingSupplier;
    private boolean mDestroyed;

    /**
     * Constructs a persistence policy that handles the Tabbed mode specific logic.
     *
     * @param profileToken The token of the regular profile.
     * @param metadataFileName The state file name to pull and save state to.
     * @param otherWindowTag The window tag to use for merging. Must be non-null if either {@code
     *     mergeTabsOnStartup} or {@code tabMergingEnabled} are true and is ignored if both are
     *     false.
     * @param mergeTabsOnStartup Whether this policy should handle merging tabs from all available
     *     tabbed mode files at startup.
     * @param tabMergingEnabled Whether tab merging operation should be done for multi-window/
     *     instance feature in general.
     * @param isRecreatingSupplier A supplier of whether the activity is recreating.
     */
    public TabbedModeTabPersistencePolicy(
            ProfileToken profileToken,
            String metadataFileName,
            @Nullable String otherWindowTag,
            boolean mergeTabsOnStartup,
            boolean tabMergingEnabled,
            Supplier<Boolean> isRecreatingSupplier) {
        mMetadataFileName = metadataFileName;
        if (mergeTabsOnStartup || tabMergingEnabled) {
            assert otherWindowTag != null
                    : "otherMetadataFileName must be non-null if tab merging is enabled.";
            mOtherWindowTag = otherWindowTag;
        } else {
            mOtherWindowTag = null;
        }
        mMergeTabsOnStartup = mergeTabsOnStartup;
        mIsRecreatingSupplier = isRecreatingSupplier;
        mMaxSelectors = TabWindowManager.MAX_SELECTORS_1000;
    }

    /**
     * Constructs a persistence policy that handles the Tabbed mode specific logic.
     *
     * @param profileToken The token of the regular profile.
     * @param selectorIndex The index that represents which state file to pull and save state to.
     *     This is used when there can be more than one TabModelSelector.
     * @param mergeTabsOnStartup Whether this policy should handle merging tabs from all available
     *     tabbed mode files at startup.
     * @param tabMergingEnabled Whether tab merging operation should be done for multi-window/
     *     instance feature in general.
     * @param isRecreatingSupplier A supplier of whether the activity is recreating.
     */
    public TabbedModeTabPersistencePolicy(
            ProfileToken profileToken,
            int selectorIndex,
            boolean mergeTabsOnStartup,
            boolean tabMergingEnabled,
            Supplier<Boolean> isRecreatingSupplier) {
        this(
                profileToken,
                getMetadataFileNameForIndex(selectorIndex),
                Integer.toString(selectorIndex == 0 ? 1 : 0),
                mergeTabsOnStartup,
                tabMergingEnabled,
                isRecreatingSupplier);
    }

    @Override
    public File getOrCreateStateDirectory() {
        return TabStateDirectory.getOrCreateTabbedModeStateDirectory();
    }

    @Override
    public String getMetadataFileName() {
        return mMetadataFileName;
    }

    @Override
    public boolean shouldMergeOnStartup() {
        return mMergeTabsOnStartup;
    }

    @Override
    public @Nullable String getMetadataFileNameToBeMerged() {
        if (mOtherWindowTag == null) return null;
        return TabMetadataFileManager.getMetadataFileName(mOtherWindowTag);
    }

    @Override
    public @Nullable String getWindowTagToBeMerged() {
        return mOtherWindowTag;
    }

    /**
     * @param selectorIndex The index that represents which state file to pull and save state to.
     * @return The name of the state file.
     */
    public static String getMetadataFileNameForIndex(int selectorIndex) {
        return TabMetadataFileManager.getMetadataFileName(Integer.toString(selectorIndex));
    }

    @Override
    public boolean isMergeInProgress() {
        return MERGE_IN_PROGRESS.get();
    }

    @Override
    public void setMergeInProgress(boolean isStarted) {
        MERGE_IN_PROGRESS.set(isStarted);
    }

    @Override
    public void cancelCleanupInProgress() {
        synchronized (CLEAN_UP_TASK_LOCK) {
            if (sCleanupTask != null) sCleanupTask.cancel(true);
        }
    }

    /**
     * {@inheritDoc}
     *
     * <p>Creates an asynchronous task to delete persistent data. The task is run using a thread
     * pool and may be executed in parallel with other tasks. The cleanup task use a combination of
     * the current model and the tab state files for other models to determine which tab files
     * should be deleted. The cleanup task should be canceled if a second tab model is created.
     */
    @Override
    public void cleanupUnusedFiles(Callback<TabPersistenceFileInfo> tabDataToDelete) {
        synchronized (CLEAN_UP_TASK_LOCK) {
            // ClearAllWindowsExceptForTask has priority over CleanUpTabStateDataTask.
            if (sCleanupTask instanceof CleanUpTabStateDataTask) {
                sCleanupTask.cancel(true);
            } else if (sCleanupTask != null) {
                return;
            }
            sCleanupTask =
                    new CleanUpTabStateDataTask(
                            tabDataToDelete, () -> getOtherTabsId(getMetadataFileName()));
            sCleanupTask.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
        }
    }

    @Override
    public void clearAllWindowsExceptFor(List<String> windowTags) {
        if (!ChromeFeatureList.sScheduleWindowCleaning.isEnabled()) return;
        synchronized (CLEAN_UP_TASK_LOCK) {
            if (sCleanupTask != null) sCleanupTask.cancel(true);
            List<String> metadataFileNamesToKeep = new ArrayList<>();
            for (String windowTag : windowTags) {
                metadataFileNamesToKeep.add(TabMetadataFileManager.getMetadataFileName(windowTag));
            }
            sCleanupTask = new ClearAllWindowsExceptForTask(metadataFileNamesToKeep);
            sCleanupTask.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
        }
    }

    @Override
    public void cleanupInstanceState(int index, Callback<TabPersistenceFileInfo> tabDataToDelete) {
        TabModelSelector selector =
                TabWindowManagerSingleton.getInstance().getTabModelSelectorById(index);
        if (selector != null) {
            for (int i = 0; i < selector.getModels().size(); i++) {
                TabModel tabModel = selector.getModels().get(i);
                if (tabModel.getCount() != 0) {
                    throw new IllegalStateException(
                            "A running instance that is being cleaned up should have closed all its"
                                    + " tabs.");
                }
            }
        }
        synchronized (CLEAN_UP_TASK_LOCK) {
            // ClearAllWindowsExceptForTask has priority over CleanUpTabStateDataTask.
            if (sCleanupTask instanceof CleanUpTabStateDataTask) {
                sCleanupTask.cancel(true);
            } else if (sCleanupTask != null) {
                return;
            }
            sCleanupTask =
                    new CleanUpTabStateDataTask(
                            tabDataToDelete,
                            () -> getOtherTabsId(getMetadataFileNameForIndex(index)));
            sCleanupTask.executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
        }
    }

    /**
     * Gets the IDs of all tabs in the instances other than the specified one. IDs for custom tabs
     * are excluded. IDs for archived tabs are included.
     *
     * @param excludedMetadataFileName The metadata file name that is not included.
     */
    private SparseBooleanArray getOtherTabsId(String excludedMetadataFileName) {
        SparseBooleanArray tabIds = new SparseBooleanArray();
        for (String metadataFileName : getAllMetadataFileNames()) {
            // Although we check all selectors before deleting, we can only be sure that our own
            // selector will not go away between now and then. So, we read from disk all other
            // state files, even if they are already loaded by another selector.
            if (!excludedMetadataFileName.equals(metadataFileName)) {
                getTabsFromMetadataFile(tabIds, metadataFileName);
            }
        }
        return tabIds;
    }

    /**
     * Gets the IDs of all tabs in TabModelSelectors of a given instance.
     *
     * @param tabIds SparseBooleanArray to populate with TabIds.
     * @param metadataFileName The metadata file name for the corresponding instance.
     */
    private void getTabsFromMetadataFile(SparseBooleanArray tabIds, String metadataFileName) {
        File metadataFile = new File(getOrCreateStateDirectory(), metadataFileName);
        if (metadataFile.exists()) {
            DataInputStream stream = null;
            try {
                stream =
                        new DataInputStream(
                                new BufferedInputStream(new FileInputStream(metadataFile)));
                TabMetadataFileManager.readSavedMetadataFile(stream, /* callback= */ null, tabIds);
            } catch (Exception e) {
                Log.e(TAG, "Unable to read state for %s: %s", metadataFile.getName(), e.toString());
            } finally {
                StreamUtil.closeQuietly(stream);
            }
        }
    }

    @Override
    public void setTabContentManager(@Nullable TabContentManager cache) {
        mTabContentManager = cache;
    }

    @Override
    public void notifyStateLoaded(int tabCountAtStartup) {
        RecordHistogram.recordCount1MHistogram("Tabs.CountAtStartup", tabCountAtStartup);
    }

    @Override
    public void destroy() {
        mTabContentManager = null;
        mDestroyed = true;
        mIsRecreatingSupplier = null;
    }

    /**
     * Asynchronous task to clear the persistent state for all windows, except for those whose
     * window tags are provided. Deletes only metadata files, leaving tab state files to be cleaned
     * up by the {@link CleanUpTabStateDataTask}.
     */
    private class ClearAllWindowsExceptForTask extends AsyncTask<Void> {
        private final List<String> mExcludedFileNames;

        ClearAllWindowsExceptForTask(List<String> excludedFileNames) {
            mExcludedFileNames = excludedFileNames;
        }

        @Override
        protected Void doInBackground() {
            if (mDestroyed) return null;
            File stateDirectory = getOrCreateStateDirectory();
            File[] stateFiles = stateDirectory.listFiles();
            if (stateFiles == null) return null;

            for (File stateFile : stateFiles) {
                if (!TabMetadataFileManager.isMetadataFile(stateFile.getName())) {
                    continue;
                }
                if (mExcludedFileNames.contains(stateFile.getName())) continue;
                TabMetadataFileManager.deleteMetadataFile(stateFile);
            }
            return null;
        }

        @Override
        protected void onPostExecute(Void unused) {
            clearCleanupTask(this);
        }

        @Override
        protected void onCancelled(@Nullable Void result) {
            super.onCancelled(null);
            clearCleanupTask(this);
        }
    }

    private class CleanUpTabStateDataTask extends AsyncTask<Void> {
        private final Callback<TabPersistenceFileInfo> mTabDataToDelete;
        private final Supplier<SparseBooleanArray> mOtherTabSupplier;

        private String @Nullable [] mTabFileNames;
        private @Nullable SparseIntArray mThumbnailFileCounts;
        // Tab in use by other selectors, not be deleted.
        private @Nullable SparseBooleanArray mOtherTabIds;

        CleanUpTabStateDataTask(
                Callback<TabPersistenceFileInfo> storedTabDataId,
                Supplier<SparseBooleanArray> otherTabsSupplier) {
            mTabDataToDelete = storedTabDataId;
            mOtherTabSupplier = otherTabsSupplier;
        }

        @Override
        protected Void doInBackground() {
            if (mDestroyed) return null;

            mTabFileNames = getOrCreateStateDirectory().list();
            String thumbnailDirectory = PathUtils.getThumbnailCacheDirectory();
            String[] thumbnailFileNames = new File(thumbnailDirectory).list();
            if (thumbnailFileNames != null) {
                SparseIntArray fileCounts = new SparseIntArray();
                for (String fileName : thumbnailFileNames) {
                    // Handle *.jpeg.
                    int lastDotIdx = fileName.lastIndexOf(".");
                    if (lastDotIdx != -1) {
                        fileName = fileName.substring(0, lastDotIdx);
                    }
                    try {
                        int tabId = Integer.parseInt(fileName);
                        fileCounts.put(tabId, fileCounts.get(tabId) + 1);
                    } catch (NumberFormatException expected) {
                        // This is an unknown file name, we'll leave it there.
                    }
                }
                mThumbnailFileCounts = fileCounts;
            }
            mOtherTabIds = mOtherTabSupplier.get();

            ContextUtils.getApplicationContext()
                    .deleteSharedPreferences(LEGACY_TAB_GROUP_PREFS_FILE);
            ContextUtils.getApplicationContext()
                    .deleteSharedPreferences(LEGACY_TAB_ATTRIBUTE_CACHE_FILE);
            ContextUtils.getApplicationContext()
                    .deleteSharedPreferences(LEGACY_TAB_COLLECTION_MIGRATION_FILE);

            return null;
        }

        @Override
        protected void onPostExecute(Void unused) {
            if (mDestroyed) {
                // Still release the task, which would otherwise retain the destroyed policy.
                clearCleanupTask(this);
                return;
            }

            // Populated in doInBackground().
            assumeNonNull(mTabFileNames);
            assumeNonNull(mOtherTabIds);

            TabWindowManager tabWindowManager = TabWindowManagerSingleton.getInstance();

            TabPersistenceFileInfo storedTabDataToDelete = new TabPersistenceFileInfo();
            if (mTabFileNames != null) {
                for (String fileName : mTabFileNames) {
                    Pair<Integer, Boolean> data =
                            TabStateFileManager.parseInfoFromFilename(fileName);
                    if (data != null) {
                        int tabId = data.first;
                        boolean isIncognito = data.second;
                        if (shouldDeleteTabFile(tabId, isIncognito, tabWindowManager)) {
                            storedTabDataToDelete.addTabStateFileInfo(tabId, isIncognito);
                        }
                    }
                }
            }
            // Invoke the callback even if filesToDelete is empty since it could perform other
            // cleanups.
            mTabDataToDelete.onResult(storedTabDataToDelete);

            if (mTabContentManager != null
                    && !mTabContentManager.isDestroyed()
                    && mThumbnailFileCounts != null
                    && tabWindowManager.isCleanupReady()) {
                int totalFileCount = 0;
                int orphanFileCount = 0;
                for (int i = 0; i < mThumbnailFileCounts.size(); i++) {
                    @TabId int tabId = mThumbnailFileCounts.keyAt(i);
                    int fileCount = mThumbnailFileCounts.valueAt(i);
                    totalFileCount += fileCount;
                    // Check TabWindowManager#canTabThumbnailBeDeleted here so orphanFileCount only
                    // counts deletable thumbnails, and pass forceRemoval=true to avoid re-checking
                    // and double-recording cleanup histograms inside TabContentManager.
                    if (!mOtherTabIds.get(tabId)
                            && tabWindowManager.canTabThumbnailBeDeleted(tabId)) {
                        mTabContentManager.removeTabThumbnail(tabId, /* forceRemoval= */ true);
                        orphanFileCount += fileCount;
                    }
                }
                RecordHistogram.recordCount100000Histogram(
                        "Android.ThumbnailCache.Disk.TotalFileCount", totalFileCount);
                RecordHistogram.recordCount100000Histogram(
                        "Android.ThumbnailCache.Disk.OrphanFileCount", orphanFileCount);
            }

            clearCleanupTask(this);
        }

        private boolean shouldDeleteTabFile(
                int tabId, boolean isIncognito, TabWindowManager tabWindowManager) {
            assumeNonNull(mOtherTabIds);
            return tabWindowManager.canTabStateBeDeleted(tabId, isIncognito)
                    && !mOtherTabIds.get(tabId);
        }

        @Override
        protected void onCancelled(@Nullable Void result) {
            super.onCancelled(null);
            clearCleanupTask(this);
        }
    }

    @Override
    public void getAllTabIds(Callback<SparseBooleanArray> tabIdsCallback) {
        PostTask.postTask(
                TaskTraits.USER_BLOCKING_MAY_BLOCK,
                () -> {
                    SparseBooleanArray tabIds = new SparseBooleanArray();
                    for (String metadataFileName : getAllMetadataFileNames()) {
                        getTabsFromMetadataFile(tabIds, metadataFileName);
                    }
                    PostTask.postTask(TaskTraits.UI_DEFAULT, tabIdsCallback.bind(tabIds));
                });
    }

    @Override
    public boolean isRecreating() {
        return assumeNonNull(mIsRecreatingSupplier).get();
    }

    /** Get all the state file names excluding archived. */
    private List<String> getAllMetadataFileNames() {
        List<String> metadataFileNames = new ArrayList<>();
        for (int i = 0; i < mMaxSelectors; i++) {
            metadataFileNames.add(getMetadataFileNameForIndex(i));
        }
        return metadataFileNames;
    }

    /**
     * Clears {@link #sCleanupTask} if it is still {@code task}. A cancelled task finishes after
     * {@link #sCleanupTask} has been replaced, and must not clear the task that replaced it.
     */
    private static void clearCleanupTask(AsyncTask<Void> task) {
        synchronized (CLEAN_UP_TASK_LOCK) {
            if (sCleanupTask == task) sCleanupTask = null;
        }
    }

    static @Nullable AsyncTask<Void> getCleanupTaskForTesting() {
        synchronized (CLEAN_UP_TASK_LOCK) {
            return sCleanupTask;
        }
    }
}
