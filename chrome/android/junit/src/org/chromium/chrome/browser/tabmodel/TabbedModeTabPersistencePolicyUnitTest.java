// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabmodel;

import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.task.AsyncTask;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.tabpersistence.TabMetadataFileManager;

/** Unit tests for {@link TabbedModeTabPersistencePolicy}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabbedModeTabPersistencePolicyUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Callback<TabPersistenceFileInfo> mTabDataToDelete;

    @After
    public void tearDown() {
        RobolectricUtil.runAllBackgroundAndUi();
        assertNull(TabbedModeTabPersistencePolicy.getCleanupTaskForTesting());
    }

    private static TabbedModeTabPersistencePolicy createPolicy() {
        return new TabbedModeTabPersistencePolicy(
                TabMetadataFileManager.SAVED_METADATA_FILE_PREFIX + "0",
                /* otherWindowTag= */ null,
                /* mergeTabsOnStartup= */ false,
                /* tabMergingEnabled= */ false,
                /* isRecreatingSupplier= */ () -> false);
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
}
