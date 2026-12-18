// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.FileUtils;
import org.chromium.base.PathUtils;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.app.tabwindow.TabWindowManagerSingleton;
import org.chromium.chrome.browser.profiles.ProfileTokenProvider;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.chrome.browser.tabmodel.TabPersistenceFileInfo.TabStateFileInfo;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelMetadata;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager.TabModelSelectorMetadata;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.chrome.browser.tabpersistence.TabStateFileManager;
import org.chromium.chrome.browser.tabwindow.TabWindowManager;

import java.io.File;
import java.io.IOException;
import java.util.List;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link TabbedModeTabPersistencePolicy}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabbedModeTabPersistencePolicyUnitTest {
    private static final String TOTAL_FILE_COUNT_HISTOGRAM =
            "Android.ThumbnailCache.Disk.TotalFileCount";
    private static final String ORPHAN_FILE_COUNT_HISTOGRAM =
            "Android.ThumbnailCache.Disk.OrphanFileCount";

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule public final TemporaryFolder mTempFolder = new TemporaryFolder();

    @Mock private Callback<TabPersistenceFileInfo> mTabDataToDelete;
    @Mock private TabWindowManager mTabWindowManager;
    @Mock private TabContentManager mTabContentManager;

    private File mThumbnailDir;

    @After
    public void tearDown() {
        RobolectricUtil.runAllBackgroundAndUi();
        TabStateDirectory.resetTabbedModeStateDirectoryForTesting();
        assertNull(TabbedModeTabPersistencePolicy.getCleanupTaskForTesting());
        if (mThumbnailDir != null) {
            clearDirectory(mThumbnailDir);
        }
    }

    private static TabbedModeTabPersistencePolicy createPolicy() {
        return new TabbedModeTabPersistencePolicy(
                ProfileTokenProvider.DEFAULT_PROFILE_TOKEN,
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
        when(mTabWindowManager.canTabThumbnailBeDeleted(1)).thenReturn(true);
        when(mTabWindowManager.canTabThumbnailBeDeleted(2)).thenReturn(false);

        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(TOTAL_FILE_COUNT_HISTOGRAM, 3)
                        .expectIntRecord(ORPHAN_FILE_COUNT_HISTOGRAM, 2)
                        .build();

        policy.cleanupUnusedFiles(mTabDataToDelete);
        RobolectricUtil.runAllBackgroundAndUi();

        histograms.assertExpected();
        verify(mTabContentManager).removeTabThumbnail(1, /* forceRemoval= */ true);
        verify(mTabContentManager, never()).removeTabThumbnail(eq(2), anyBoolean());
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
        verify(mTabWindowManager, never()).canTabThumbnailBeDeleted(anyInt());
        verify(mTabContentManager, never()).removeTabThumbnail(anyInt(), anyBoolean());
    }

    @Test
    public void testThumbnailDiskMetrics_SkipsCleanupAndMetricsWhenTabContentManagerDestroyed()
            throws IOException {
        TabbedModeTabPersistencePolicy policy = createPolicyForThumbnailMetrics();
        createFile(mThumbnailDir, "1");
        createFile(mThumbnailDir, "1.jpeg");

        when(mTabContentManager.isDestroyed()).thenReturn(true);
        // Short-circuited by isDestroyed(); stubbed leniently so the test still catches a missing
        // or reordered guard.
        lenient().when(mTabWindowManager.isCleanupReady()).thenReturn(true);
        lenient().when(mTabWindowManager.canTabThumbnailBeDeleted(1)).thenReturn(true);

        HistogramWatcher histograms =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(TOTAL_FILE_COUNT_HISTOGRAM)
                        .expectNoRecords(ORPHAN_FILE_COUNT_HISTOGRAM)
                        .build();

        policy.cleanupUnusedFiles(mTabDataToDelete);
        RobolectricUtil.runAllBackgroundAndUi();

        histograms.assertExpected();
        verify(mTabContentManager, never()).removeTabThumbnail(anyInt(), anyBoolean());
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

    @Test
    public void testCleanupUnusedFiles_ForwardsIncognitoToStateCheckAndDelegatesThumbnails()
            throws Exception {
        TabbedModeTabPersistencePolicy policy = createPolicyForThumbnailMetrics();
        TabStateDirectory.setBaseStateDirectoryForTests(mTempFolder.getRoot());
        TabStateDirectory.resetTabbedModeStateDirectoryForTesting();

        when(mTabWindowManager.isCleanupReady()).thenReturn(true);
        when(mTabWindowManager.canTabStateBeDeleted(10, /* isIncognito= */ false)).thenReturn(true);
        when(mTabWindowManager.canTabStateBeDeleted(20, /* isIncognito= */ true)).thenReturn(true);
        when(mTabWindowManager.canTabStateBeDeleted(30, /* isIncognito= */ false)).thenReturn(true);
        when(mTabWindowManager.canTabThumbnailBeDeleted(10)).thenReturn(true);
        when(mTabWindowManager.canTabThumbnailBeDeleted(40)).thenReturn(true);

        File stateDir = policy.getOrCreateStateDirectory();
        // Record tab 30 in another window's metadata file so mOtherTabIds protects it.
        TabModelMetadata normalMeta = new TabModelMetadata(/* selectedIndex= */ 0);
        normalMeta.ids.add(30);
        normalMeta.urls.add("https://example.com/");
        TabModelMetadata incognitoMeta =
                new TabModelMetadata(/* selectedIndex= */ TabList.INVALID_TAB_INDEX);
        TabMetadataFileManager.saveListToFile(
                new File(stateDir, TabbedModeTabPersistencePolicy.getMetadataFileNameForIndex(1)),
                new TabModelSelectorMetadata(normalMeta, incognitoMeta));

        assertTrue(
                TabStateFileManager.getTabStateFile(
                                stateDir, 10, /* encrypted= */ false, /* isFlatbuffer= */ false)
                        .createNewFile());
        assertTrue(
                TabStateFileManager.getTabStateFile(
                                stateDir, 20, /* encrypted= */ true, /* isFlatbuffer= */ false)
                        .createNewFile());
        assertTrue(
                TabStateFileManager.getTabStateFile(
                                stateDir, 30, /* encrypted= */ false, /* isFlatbuffer= */ false)
                        .createNewFile());

        createFile(mThumbnailDir, "10.jpeg");
        createFile(mThumbnailDir, "30.jpeg");
        createFile(mThumbnailDir, "40.jpeg");

        AtomicReference<TabPersistenceFileInfo> cleanupResult = new AtomicReference<>();
        policy.cleanupUnusedFiles(cleanupResult::set);
        RobolectricUtil.runAllBackgroundAndUi();
        policy.destroy();

        assertNotNull(cleanupResult.get());
        List<TabStateFileInfo> stateInfos = cleanupResult.get().getTabStateFileInfos();
        assertTrue(stateInfos.contains(new TabStateFileInfo(10, /* isEncrypted= */ false)));
        assertTrue(stateInfos.contains(new TabStateFileInfo(20, /* isEncrypted= */ true)));
        assertFalse(stateInfos.contains(new TabStateFileInfo(30, /* isEncrypted= */ false)));

        verify(mTabWindowManager).canTabStateBeDeleted(10, /* isIncognito= */ false);
        verify(mTabWindowManager).canTabStateBeDeleted(20, /* isIncognito= */ true);
        verify(mTabWindowManager, never()).canTabStateBeDeleted(eq(40), anyBoolean());
        verify(mTabWindowManager).canTabThumbnailBeDeleted(10);
        verify(mTabWindowManager).canTabThumbnailBeDeleted(40);
        verify(mTabWindowManager, never()).canTabThumbnailBeDeleted(30);
        verify(mTabContentManager).removeTabThumbnail(10, /* forceRemoval= */ true);
        verify(mTabContentManager).removeTabThumbnail(40, /* forceRemoval= */ true);
        verify(mTabContentManager, never()).removeTabThumbnail(eq(30), anyBoolean());
    }
}
