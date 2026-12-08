// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.FileUtils;
import org.chromium.base.PathUtils;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;

import java.io.File;
import java.io.IOException;

/** Unit tests for {@link TabbedModeTabPersistencePolicy}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabbedModeTabPersistencePolicyUnitTest {
    private static final String TOTAL_FILE_COUNT_HISTOGRAM =
            "Android.ThumbnailCache.Disk.TotalFileCount";
    private static final String ORPHAN_FILE_COUNT_HISTOGRAM =
            "Android.ThumbnailCache.Disk.OrphanFileCount";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Callback<TabPersistenceFileInfo> mTabDataToDelete;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private TabContentManager mTabContentManager;

    private File mThumbnailDir;

    @After
    public void tearDown() {
        RobolectricUtil.runAllBackgroundAndUi();
        assertNull(TabbedModeTabPersistencePolicy.getCleanupTaskForTesting());
        if (mThumbnailDir != null) {
            clearDirectory(mThumbnailDir);
        }
    }

    private static TabbedModeTabPersistencePolicy createPolicy() {
        return new TabbedModeTabPersistencePolicy(
                TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + "0",
                /* otherWindowTag= */ null,
                /* mergeTabsOnStartup= */ false,
                /* tabMergingEnabled= */ false,
                /* isRecreatingSupplier= */ () -> false);
    }

    private TabbedModeTabPersistencePolicy createPolicyForThumbnailMetrics() {
        PathUtils.setPrivateDataDirectorySuffix("chrome");
        mThumbnailDir = new File(PathUtils.getThumbnailCacheDirectory());
        if (!mThumbnailDir.exists()) {
            assertTrue(mThumbnailDir.mkdirs());
        }
        clearDirectory(mThumbnailDir);
        TabWindowManagerSingleton.setTabWindowManagerForTesting(mTabWindowManager);
        TabbedModeTabPersistencePolicy policy = createPolicy();
        policy.setTabContentManager(mTabContentManager);
        return policy;
    }

    private static void clearDirectory(File dir) {
        File[] children = dir.listFiles();
        if (children == null) return;
        for (File child : children) {
            FileUtils.recursivelyDeleteFile(child, null);
        }
    }

    private static void createFile(File dir, String name) throws IOException {
        assertTrue(new File(dir, name).createNewFile());
    }

    @Test
    public void testCleanupTaskReleasedWhenPolicyDestroyed() {
        TabbedModeTabPersistencePolicy policy = createPolicy();
        policy.cleanupUnusedFiles(mTabDataToDelete);
        assertNotNull(TabbedModeTabPersistencePolicy.getCleanupTaskForTesting());

        policy.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(
                "The task must not outlive the destroyed policy",
                TabbedModeTabPersistencePolicy.getCleanupTaskForTesting());
        verify(mTabDataToDelete, never()).onResult(any());
    }

    @Test
    public void testCancelledCleanupTaskDoesNotClearNewerTask() {
        TabbedModeTabPersistencePolicy policy = createPolicy();
        policy.cleanupUnusedFiles(mTabDataToDelete);
        AsyncTask<Void> firstTask = TabbedModeTabPersistencePolicy.getCleanupTaskForTesting();

        // Cancels the first task and replaces it.
        policy.cleanupUnusedFiles(mTabDataToDelete);
        AsyncTask<Void> secondTask = TabbedModeTabPersistencePolicy.getCleanupTaskForTesting();
        assertNotNull(secondTask);
        assertNotSame(firstTask, secondTask);

        // Runs the first task's onCancelled().
        ShadowLooper.idleMainLooper();
        assertSame(
                "A cancelled task must not clear the task that replaced it",
                secondTask,
                TabbedModeTabPersistencePolicy.getCleanupTaskForTesting());

        policy.destroy();
    }

    @Test
    public void testThumbnailDiskMetrics_CountsLiveAndOrphanFilesOncePerTab() throws IOException {
        TabbedModeTabPersistencePolicy policy = createPolicyForThumbnailMetrics();
        createFile(mThumbnailDir, "1");
        createFile(mThumbnailDir, "1.jpeg");
        createFile(mThumbnailDir, "2.jpeg");
        createFile(mThumbnailDir, "unknown.tmp");

        when(mTabWindowManager.isCleanupReady()).thenReturn(true);
        when(mTabWindowManager.canTabStateBeDeleted(1)).thenReturn(true);
        when(mTabWindowManager.canTabStateBeDeleted(2)).thenReturn(false);

        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(TOTAL_FILE_COUNT_HISTOGRAM, 3)
                        .expectIntRecord(ORPHAN_FILE_COUNT_HISTOGRAM, 2)
                        .build();

        policy.cleanupUnusedFiles(mTabDataToDelete);
        RobolectricUtil.runAllBackgroundAndUi();

        histograms.assertExpected();
        verify(mTabContentManager).removeTabThumbnail(1);
        verify(mTabContentManager, never()).removeTabThumbnail(2);
    }

    @Test
    public void testThumbnailDiskMetrics_SkipsMetricsWhenCleanupNotReady() throws IOException {
        TabbedModeTabPersistencePolicy policy = createPolicyForThumbnailMetrics();
        createFile(mThumbnailDir, "1");
        createFile(mThumbnailDir, "1.jpeg");
        createFile(mThumbnailDir, "2.jpeg");

        when(mTabWindowManager.isCleanupReady()).thenReturn(false);

        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(TOTAL_FILE_COUNT_HISTOGRAM)
                        .expectNoRecords(ORPHAN_FILE_COUNT_HISTOGRAM)
                        .build();

        policy.cleanupUnusedFiles(mTabDataToDelete);
        RobolectricUtil.runAllBackgroundAndUi();

        histograms.assertExpected();
        verify(mTabWindowManager, never()).canTabStateBeDeleted(anyInt());
        verify(mTabContentManager, never()).removeTabThumbnail(anyInt());
    }

    @Test
    public void testThumbnailDiskMetrics_SkipsCleanupAndMetricsWhenTabContentManagerDestroyed()
            throws IOException {
        TabbedModeTabPersistencePolicy policy = createPolicyForThumbnailMetrics();
        createFile(mThumbnailDir, "1");
        createFile(mThumbnailDir, "1.jpeg");

        when(mTabContentManager.isDestroyed()).thenReturn(true);
        when(mTabWindowManager.isCleanupReady()).thenReturn(true);
        when(mTabWindowManager.canTabStateBeDeleted(1)).thenReturn(true);

        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(TOTAL_FILE_COUNT_HISTOGRAM)
                        .expectNoRecords(ORPHAN_FILE_COUNT_HISTOGRAM)
                        .build();

        policy.cleanupUnusedFiles(mTabDataToDelete);
        RobolectricUtil.runAllBackgroundAndUi();

        histograms.assertExpected();
        verify(mTabContentManager, never()).removeTabThumbnail(anyInt());
    }

    @Test
    public void testThumbnailDiskMetrics_RecordsZeroesForEmptyDirectoryWhenReady() {
        TabbedModeTabPersistencePolicy policy = createPolicyForThumbnailMetrics();
        when(mTabWindowManager.isCleanupReady()).thenReturn(true);

        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(TOTAL_FILE_COUNT_HISTOGRAM, 0)
                        .expectIntRecord(ORPHAN_FILE_COUNT_HISTOGRAM, 0)
                        .build();

        policy.cleanupUnusedFiles(mTabDataToDelete);
        RobolectricUtil.runAllBackgroundAndUi();

        histograms.assertExpected();
    }
}
