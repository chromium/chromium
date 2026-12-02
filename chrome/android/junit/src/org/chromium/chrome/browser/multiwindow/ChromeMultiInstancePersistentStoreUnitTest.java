// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.multiwindow.MultiInstanceManager.INVALID_WINDOW_ID;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.shadows.ShadowSystemClock;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.multiwindow.MultiInstanceDataProto.InstanceData;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;

import java.time.Duration;
import java.util.List;
import java.util.Set;

/**
 * Unit tests for {@link ChromeMultiInstancePersistentStore}. Focuses on the Protobuf implementation
 * for instance-specific fields.
 */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.SESSION_RESTORE_AFTER_CRASH)
public class ChromeMultiInstancePersistentStoreUnitTest {

    private static final int INSTANCE_ID_0 = 0;
    private static final int INSTANCE_ID_1 = 1;
    private static final int INSTANCE_ID_2 = 2;
    private static final int TASK_ID_0 = 6787;
    private static final int TASK_ID_1 = 6788;
    private static final int TASK_ID_2 = 6789;

    private static final String URL = "http://google.com";
    private static final String NTP_URL = "chrome-native://newtab/";
    private static final String WINDOW_TITLE = "window1";
    private static final String TAB_TITLE = "google";

    @Before
    public void setUp() {
        ChromeMultiInstancePersistentStore.ensureInitialized();
    }

    @After
    public void tearDown() {
        ChromeMultiInstancePersistentStore.resetForTesting();
    }

    @Test
    public void testReadAllInstanceIds() {
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_1);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_2);
        ChromeMultiInstancePersistentStore.writeTaskId(INSTANCE_ID_0, TASK_ID_0);
        ChromeMultiInstancePersistentStore.writeTaskId(INSTANCE_ID_1, TASK_ID_1);
        ChromeMultiInstancePersistentStore.writeTaskId(INSTANCE_ID_2, TASK_ID_2);

        Set<Integer> ids = ChromeMultiInstancePersistentStore.readAllInstanceIds();
        assertEquals(3, ids.size());
        assertTrue(ids.contains(INSTANCE_ID_0));
        assertTrue(ids.contains(INSTANCE_ID_1));
        assertTrue(ids.contains(INSTANCE_ID_2));
    }

    @Test
    public void testDeleteInstanceState() {
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);
        ChromeMultiInstancePersistentStore.writeActiveTabUrl(INSTANCE_ID_0, URL);
        ChromeMultiInstancePersistentStore.writeActiveTabTitle(INSTANCE_ID_0, TAB_TITLE);
        ChromeMultiInstancePersistentStore.writeCustomTitle(INSTANCE_ID_0, WINDOW_TITLE);
        ChromeMultiInstancePersistentStore.writeTaskId(INSTANCE_ID_0, TASK_ID_0);
        ChromeMultiInstancePersistentStore.writeTabCount(INSTANCE_ID_0, 1, 1);
        ChromeMultiInstancePersistentStore.writeTabCountForRelaunch(INSTANCE_ID_0, 1);
        ChromeMultiInstancePersistentStore.writeProfileType(
                INSTANCE_ID_0, SupportedProfileType.REGULAR);
        ChromeMultiInstancePersistentStore.writeIncognitoSelected(INSTANCE_ID_0, true);
        ChromeMultiInstancePersistentStore.writeMarkedForDeletion(INSTANCE_ID_0, false);
        ChromeMultiInstancePersistentStore.writeLatestPersistentStateId(
                INSTANCE_ID_0, INSTANCE_ID_1);
        ChromeMultiInstancePersistentStore.writeClosureTime(INSTANCE_ID_0);

        assertTrue(ChromeMultiInstancePersistentStore.hasInstance(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.deleteInstanceState(INSTANCE_ID_0);

        assertFalse(ChromeMultiInstancePersistentStore.hasInstance(INSTANCE_ID_0));
    }

    @Test
    public void testWriteNoOpIfInstanceDoesNotExist() {
        assertFalse(ChromeMultiInstancePersistentStore.hasInstance(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeTaskId(INSTANCE_ID_0, TASK_ID_0);
        assertEquals(
                MultiInstanceManager.INVALID_TASK_ID,
                ChromeMultiInstancePersistentStore.readTaskId(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeProfileType(
                INSTANCE_ID_0, SupportedProfileType.REGULAR);
        assertEquals(
                SupportedProfileType.UNSET,
                ChromeMultiInstancePersistentStore.readProfileType(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeMarkedForDeletion(INSTANCE_ID_0, true);
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeActiveTabUrl(INSTANCE_ID_0, URL);
        assertNull(ChromeMultiInstancePersistentStore.readActiveTabUrl(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeActiveTabTitle(INSTANCE_ID_0, TAB_TITLE);
        assertNull(ChromeMultiInstancePersistentStore.readActiveTabTitle(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeCustomTitle(INSTANCE_ID_0, WINDOW_TITLE);
        assertNull(ChromeMultiInstancePersistentStore.readCustomTitle(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeTabCount(INSTANCE_ID_0, 10, 5);
        assertEquals(0, ChromeMultiInstancePersistentStore.readNormalTabCount(INSTANCE_ID_0));
        assertEquals(0, ChromeMultiInstancePersistentStore.readIncognitoTabCount(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeTabCountForRelaunch(INSTANCE_ID_0, 7);
        assertEquals(0, ChromeMultiInstancePersistentStore.readTabCountForRelaunch(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeLatestPersistentStateId(INSTANCE_ID_0, 1);
        assertEquals(
                INVALID_WINDOW_ID,
                ChromeMultiInstancePersistentStore.readLatestPersistentStateId(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeIncognitoSelected(INSTANCE_ID_0, true);
        assertFalse(ChromeMultiInstancePersistentStore.readIncognitoSelected(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeIsVisible(INSTANCE_ID_0, true);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(INSTANCE_ID_0, true);
        assertTrue(ChromeMultiInstancePersistentStore.readCrashRecoveryData().isEmpty());

        ChromeMultiInstancePersistentStore.writeClosureTime(INSTANCE_ID_0);
        assertEquals(0, ChromeMultiInstancePersistentStore.readClosureTime(INSTANCE_ID_0));

        assertFalse(ChromeMultiInstancePersistentStore.hasInstance(INSTANCE_ID_0));
    }

    @Test
    public void testLastAccessedTime() {
        // Test default value.
        assertEquals(0, ChromeMultiInstancePersistentStore.readLastAccessedTime(INSTANCE_ID_0));

        // Verify that the value is successfully written to the store.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);
        assertTrue(ChromeMultiInstancePersistentStore.readLastAccessedTime(INSTANCE_ID_0) > 0);
    }

    @Test
    public void testClosureTime() {
        // Test default value.
        assertEquals(0, ChromeMultiInstancePersistentStore.readClosureTime(INSTANCE_ID_0));

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        // Verify that the value is successfully written to the store.
        ChromeMultiInstancePersistentStore.writeClosureTime(INSTANCE_ID_0);
        assertTrue(ChromeMultiInstancePersistentStore.readClosureTime(INSTANCE_ID_0) > 0);
    }

    @Test
    public void testWriteAndClearClosureTime() {
        // Verify that writeClosureTime() is a no-op when the instance does not exist.
        ChromeMultiInstancePersistentStore.writeClosureTime(
                INSTANCE_ID_0, /* closureTime= */ 12345L);
        assertEquals(0, ChromeMultiInstancePersistentStore.readClosureTime(INSTANCE_ID_0));
        assertFalse(
                ChromeMultiInstancePersistentStore.readAllInstanceIds().contains(INSTANCE_ID_0));

        // Persist lastAccessedTime so hasInstance() is true, then write an explicit closureTime.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_1);
        long lastAccessedTime =
                ChromeMultiInstancePersistentStore.readLastAccessedTime(INSTANCE_ID_1);
        ChromeMultiInstancePersistentStore.writeClosureTime(
                INSTANCE_ID_1, /* closureTime= */ 54321L);
        assertEquals(54321L, ChromeMultiInstancePersistentStore.readClosureTime(INSTANCE_ID_1));

        // Clear closureTime and verify that closureTime resets to 0 while lastAccessedTime is
        // preserved, and repeated or missing clearClosureTime() calls are safe no-ops.
        ChromeMultiInstancePersistentStore.clearClosureTime(INSTANCE_ID_1);
        assertEquals(0, ChromeMultiInstancePersistentStore.readClosureTime(INSTANCE_ID_1));
        assertEquals(
                lastAccessedTime,
                ChromeMultiInstancePersistentStore.readLastAccessedTime(INSTANCE_ID_1));
        assertFalse(
                ChromeMultiInstancePersistentStore.sData
                        .getInstancesMap()
                        .get(INSTANCE_ID_1)
                        .hasClosureTime());
        ChromeMultiInstancePersistentStore.clearClosureTime(INSTANCE_ID_1);
        ChromeMultiInstancePersistentStore.clearClosureTime(INSTANCE_ID_0);
        assertEquals(0, ChromeMultiInstancePersistentStore.readClosureTime(INSTANCE_ID_1));
    }

    @Test
    public void testReadTaskMap() {
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_1);
        ChromeMultiInstancePersistentStore.writeTaskId(INSTANCE_ID_0, TASK_ID_0);
        ChromeMultiInstancePersistentStore.writeTaskId(INSTANCE_ID_1, TASK_ID_1);

        var taskMap = ChromeMultiInstancePersistentStore.readTaskMap();
        assertEquals(2, taskMap.size());
        assertEquals(TASK_ID_0, (int) taskMap.get(0));
        assertEquals(TASK_ID_1, (int) taskMap.get(1));
    }

    @Test
    public void testTaskId() {
        // Test default value.
        assertEquals(
                MultiInstanceManager.INVALID_TASK_ID,
                ChromeMultiInstancePersistentStore.readTaskId(INSTANCE_ID_0));

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        // Verify that the value is successfully written to the store.
        ChromeMultiInstancePersistentStore.writeTaskId(INSTANCE_ID_0, TASK_ID_0);
        assertEquals(TASK_ID_0, ChromeMultiInstancePersistentStore.readTaskId(INSTANCE_ID_0));

        // Verify that the value is successfully cleared.
        ChromeMultiInstancePersistentStore.removeTaskId(INSTANCE_ID_0);
        assertEquals(
                MultiInstanceManager.INVALID_TASK_ID,
                ChromeMultiInstancePersistentStore.readTaskId(INSTANCE_ID_0));
    }

    @Test
    public void testTabCounts() {
        // Test default value.
        assertEquals(0, ChromeMultiInstancePersistentStore.readNormalTabCount(INSTANCE_ID_0));
        assertEquals(0, ChromeMultiInstancePersistentStore.readIncognitoTabCount(INSTANCE_ID_0));

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        // Verify that the value is successfully written to the store.
        int normalTabCount = 10;
        int incognitoTabCount = 5;
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_0, normalTabCount, incognitoTabCount);
        assertEquals(
                normalTabCount,
                ChromeMultiInstancePersistentStore.readNormalTabCount(INSTANCE_ID_0));
        assertEquals(
                incognitoTabCount,
                ChromeMultiInstancePersistentStore.readIncognitoTabCount(INSTANCE_ID_0));
    }

    @Test
    public void testTabCountForRelaunch() {
        // Test default value.
        assertEquals(0, ChromeMultiInstancePersistentStore.readTabCountForRelaunch(INSTANCE_ID_0));

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        // Verify that the value is successfully written to the store.
        int tabCount = 7;
        ChromeMultiInstancePersistentStore.writeTabCountForRelaunch(INSTANCE_ID_0, tabCount);
        assertEquals(
                tabCount,
                ChromeMultiInstancePersistentStore.readTabCountForRelaunch(INSTANCE_ID_0));
    }

    @Test
    public void testActiveTabUrl() {
        // Test default value
        assertNull(ChromeMultiInstancePersistentStore.readActiveTabUrl(INSTANCE_ID_0));

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        // Verify that the value is successfully written to the store.
        ChromeMultiInstancePersistentStore.writeActiveTabUrl(INSTANCE_ID_0, URL);
        assertEquals(URL, ChromeMultiInstancePersistentStore.readActiveTabUrl(INSTANCE_ID_0));
    }

    @Test
    public void testActiveTabTitle() {
        // Test default value
        assertNull(ChromeMultiInstancePersistentStore.readActiveTabTitle(INSTANCE_ID_0));

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        // Verify that the value is successfully written to the store.
        ChromeMultiInstancePersistentStore.writeActiveTabTitle(INSTANCE_ID_0, TAB_TITLE);
        assertEquals(
                TAB_TITLE, ChromeMultiInstancePersistentStore.readActiveTabTitle(INSTANCE_ID_0));
    }

    @Test
    public void testActiveTabTitleAndUrlWrittenLazily() {
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);
        RobolectricUtil.runAllBackgroundAndUi();
        int writeCount = MultiInstancePersistentStore.getWriteCountForTesting();

        ChromeMultiInstancePersistentStore.writeActiveTabUrl(INSTANCE_ID_0, URL);
        ChromeMultiInstancePersistentStore.writeActiveTabTitle(INSTANCE_ID_0, URL);
        ChromeMultiInstancePersistentStore.writeActiveTabTitle(INSTANCE_ID_0, TAB_TITLE);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(writeCount, MultiInstancePersistentStore.getWriteCountForTesting());

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(writeCount + 1, MultiInstancePersistentStore.getWriteCountForTesting());
        InstanceData instance =
                MultiInstancePersistentStore.loadProtoFromFile().getInstancesOrThrow(INSTANCE_ID_0);
        assertEquals(URL, instance.getActiveTabUrl());
        assertEquals(TAB_TITLE, instance.getActiveTabTitle());
    }

    @Test
    public void testActiveTabUrlNtpChangeWrittenImmediately() {
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_0, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);
        ChromeMultiInstancePersistentStore.writeActiveTabUrl(INSTANCE_ID_0, URL);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        int writeCount = MultiInstancePersistentStore.getWriteCountForTesting();

        // Crash recovery depends on whether a single-tab window's active tab is the NTP.
        ChromeMultiInstancePersistentStore.writeActiveTabUrl(INSTANCE_ID_0, NTP_URL);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(writeCount + 1, MultiInstancePersistentStore.getWriteCountForTesting());
        assertEquals(
                NTP_URL,
                MultiInstancePersistentStore.loadProtoFromFile()
                        .getInstancesOrThrow(INSTANCE_ID_0)
                        .getActiveTabUrl());

        ChromeMultiInstancePersistentStore.writeActiveTabUrl(INSTANCE_ID_0, URL);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(writeCount + 2, MultiInstancePersistentStore.getWriteCountForTesting());
        assertEquals(
                URL,
                MultiInstancePersistentStore.loadProtoFromFile()
                        .getInstancesOrThrow(INSTANCE_ID_0)
                        .getActiveTabUrl());
    }

    @Test
    public void testUnchangedInstanceDataNotWritten() {
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);
        ChromeMultiInstancePersistentStore.writeTaskId(INSTANCE_ID_0, TASK_ID_0);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        int writeCount = MultiInstancePersistentStore.getWriteCountForTesting();

        ChromeMultiInstancePersistentStore.writeTaskId(INSTANCE_ID_0, TASK_ID_0);
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(writeCount, MultiInstancePersistentStore.getWriteCountForTesting());
    }

    @Test
    public void testCustomTitle() {
        // Test default value.
        assertNull(ChromeMultiInstancePersistentStore.readCustomTitle(INSTANCE_ID_0));

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        // Verify that the value is successfully written to the store.
        ChromeMultiInstancePersistentStore.writeCustomTitle(INSTANCE_ID_0, WINDOW_TITLE);
        assertEquals(
                WINDOW_TITLE, ChromeMultiInstancePersistentStore.readCustomTitle(INSTANCE_ID_0));

        // Verify that the value is successfully cleared.
        ChromeMultiInstancePersistentStore.writeCustomTitle(INSTANCE_ID_0, null);
        assertNull(ChromeMultiInstancePersistentStore.readCustomTitle(INSTANCE_ID_0));
    }

    @Test
    public void testProfileType() {
        IncognitoUtils.setShouldOpenIncognitoAsWindowForTesting(true);

        // Test default value.
        assertEquals(
                SupportedProfileType.UNSET,
                ChromeMultiInstancePersistentStore.readProfileType(INSTANCE_ID_0));

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        // Verify that the value is successfully written to the store.
        @SupportedProfileType int profileType = SupportedProfileType.OFF_THE_RECORD;
        ChromeMultiInstancePersistentStore.writeProfileType(INSTANCE_ID_0, profileType);
        assertEquals(
                profileType, ChromeMultiInstancePersistentStore.readProfileType(INSTANCE_ID_0));
    }

    @Test
    public void testLatestPersistentStateId() {
        // Verify default value.
        assertFalse(
                ChromeMultiInstancePersistentStore.containsLatestPersistentStateId(INSTANCE_ID_0));
        assertEquals(
                INVALID_WINDOW_ID,
                ChromeMultiInstancePersistentStore.readLatestPersistentStateId(INSTANCE_ID_0));

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        // Verify that the value is successfully written to the store.
        int persistentStateId = INSTANCE_ID_1;
        ChromeMultiInstancePersistentStore.writeLatestPersistentStateId(
                INSTANCE_ID_0, persistentStateId);
        assertTrue(
                ChromeMultiInstancePersistentStore.containsLatestPersistentStateId(INSTANCE_ID_0));
        assertEquals(
                persistentStateId,
                ChromeMultiInstancePersistentStore.readLatestPersistentStateId(INSTANCE_ID_0));
    }

    @Test
    public void testIncognitoSelected() {
        // Verify default value.
        assertFalse(ChromeMultiInstancePersistentStore.readIncognitoSelected(INSTANCE_ID_0));

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        // Verify that the value is successfully written to the store.
        ChromeMultiInstancePersistentStore.writeIncognitoSelected(INSTANCE_ID_0, true);
        assertTrue(ChromeMultiInstancePersistentStore.readIncognitoSelected(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeIncognitoSelected(INSTANCE_ID_0, false);
        assertFalse(ChromeMultiInstancePersistentStore.readIncognitoSelected(INSTANCE_ID_0));
    }

    @Test
    public void testMarkedForDeletion() {
        // Verify default value.
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(INSTANCE_ID_0));

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        // Verify that the value is successfully written to the store.
        ChromeMultiInstancePersistentStore.writeMarkedForDeletion(INSTANCE_ID_0, true);
        assertTrue(ChromeMultiInstancePersistentStore.readMarkedForDeletion(INSTANCE_ID_0));

        ChromeMultiInstancePersistentStore.writeMarkedForDeletion(INSTANCE_ID_0, false);
        assertFalse(ChromeMultiInstancePersistentStore.readMarkedForDeletion(INSTANCE_ID_0));
    }

    @Test
    public void testCrashRecoveryData() {
        // Initially, no crash recovery data.
        assertTrue(ChromeMultiInstancePersistentStore.readCrashRecoveryData().isEmpty());

        // Create instance first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);

        ChromeMultiInstancePersistentStore.writeIsVisible(INSTANCE_ID_0, true);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(INSTANCE_ID_0, true);
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_0, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);

        var recoveryData = ChromeMultiInstancePersistentStore.readCrashRecoveryData();
        assertEquals(1, recoveryData.size());
        assertEquals(INSTANCE_ID_0, recoveryData.get(0).windowId);
        assertTrue(recoveryData.get(0).isVisible);
    }

    @Test
    public void testReadCrashRecoveryData_filtering() {
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(INSTANCE_ID_0, true);
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_0, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_1);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(INSTANCE_ID_1, false);
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_1, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);

        var recoveryData = ChromeMultiInstancePersistentStore.readCrashRecoveryData();
        assertEquals(1, recoveryData.size());
        assertEquals(INSTANCE_ID_0, recoveryData.get(0).windowId);
    }

    @Test
    public void testReadCrashRecoveryData_markedForDeletion() {
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);
        // Instance 0: recoverable but marked for deletion. Should be filtered out.
        ChromeMultiInstancePersistentStore.writeIsRecoverable(INSTANCE_ID_0, true);
        ChromeMultiInstancePersistentStore.writeMarkedForDeletion(INSTANCE_ID_0, true);
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_0, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);

        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_1);
        // Instance 1: recoverable and NOT marked for deletion. Should be included.
        ChromeMultiInstancePersistentStore.writeIsRecoverable(INSTANCE_ID_1, true);
        ChromeMultiInstancePersistentStore.writeMarkedForDeletion(INSTANCE_ID_1, false);
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_1, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);

        var recoveryData = ChromeMultiInstancePersistentStore.readCrashRecoveryData();
        assertEquals(1, recoveryData.size());
        assertEquals(INSTANCE_ID_1, recoveryData.get(0).windowId);
    }

    @Test
    public void testReadCrashRecoveryData_sorting() {
        // Write data for three instances in non-sequential order of IDs and access times.
        // Order of access: Instance 2 (oldest), Instance 0, Instance 1 (newest).

        // 1. Instance 2 accessed first.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_2);
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_2, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(INSTANCE_ID_2, true);
        ShadowSystemClock.advanceBy(Duration.ofMillis(100));

        // 2. Instance 0 accessed second.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_0, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(INSTANCE_ID_0, true);
        ShadowSystemClock.advanceBy(Duration.ofMillis(100));

        // 3. Instance 1 accessed last.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_1);
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_1, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(INSTANCE_ID_1, true);

        var recoveryData = ChromeMultiInstancePersistentStore.readCrashRecoveryData();
        assertEquals(3, recoveryData.size());

        // Sorted by increasing order of last_accessed_time.
        assertEquals(INSTANCE_ID_2, recoveryData.get(0).windowId);
        assertEquals(INSTANCE_ID_0, recoveryData.get(1).windowId);
        assertEquals(INSTANCE_ID_1, recoveryData.get(2).windowId);
    }

    @Test
    public void testReadCrashRecoveryData_includesWindowsWithOnlyIncognitoOrEmptyTabs() {
        // Instance 0: recoverable with 1 normal tab. Should be included.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_0);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(INSTANCE_ID_0, true);
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_0, /* normalTabCount= */ 1, /* incognitoTabCount= */ 0);

        ShadowSystemClock.advanceBy(Duration.ofSeconds(1));

        // Instance 1: recoverable with 0 normal tabs and 2 incognito tabs. Should also be included.
        ChromeMultiInstancePersistentStore.writeLastAccessedTime(INSTANCE_ID_1);
        ChromeMultiInstancePersistentStore.writeIsRecoverable(INSTANCE_ID_1, true);
        ChromeMultiInstancePersistentStore.writeTabCount(
                INSTANCE_ID_1, /* normalTabCount= */ 0, /* incognitoTabCount= */ 2);

        var recoveryData = ChromeMultiInstancePersistentStore.readCrashRecoveryData();
        assertEquals(2, recoveryData.size());
        assertEquals(INSTANCE_ID_0, recoveryData.get(0).windowId);
        assertEquals(INSTANCE_ID_1, recoveryData.get(1).windowId);
    }

    @Test
    public void testIsCrashRecoveryPending() {
        // Verify default value.
        assertFalse(ChromeMultiInstancePersistentStore.readIsCrashRecoveryPending());

        // Verify that the value is successfully written to the store.
        ChromeMultiInstancePersistentStore.writeIsCrashRecoveryPending(true);
        assertTrue(ChromeMultiInstancePersistentStore.readIsCrashRecoveryPending());

        ChromeMultiInstancePersistentStore.writeIsCrashRecoveryPending(false);
        assertFalse(ChromeMultiInstancePersistentStore.readIsCrashRecoveryPending());
    }

    @Test
    public void testRestoreOnStartupPrefValue() {
        // Verify default value.
        assertEquals(
                TabbedStartupWindowPolicyDelegate.PREF_UNSET,
                ChromeMultiInstancePersistentStore.readRestoreOnStartupPrefValue());

        // Verify writing and reading.
        ChromeMultiInstancePersistentStore.writeRestoreOnStartupPrefValue(
                SessionStartupPref.NEW_TAB);
        assertEquals(
                SessionStartupPref.NEW_TAB,
                ChromeMultiInstancePersistentStore.readRestoreOnStartupPrefValue());
    }

    @Test
    public void testRestoreOnStartupUrls() {
        // Verify default value is empty list when unset.
        assertTrue(ChromeMultiInstancePersistentStore.readRestoreOnStartupUrls().isEmpty());

        // Verify writing and reading non-empty list.
        List<String> urls = List.of("https://www.google.com", "https://www.example.com");
        ChromeMultiInstancePersistentStore.writeRestoreOnStartupUrls(urls);
        assertEquals(urls, ChromeMultiInstancePersistentStore.readRestoreOnStartupUrls());

        // Verify writing an empty list clears the field and returns empty list.
        ChromeMultiInstancePersistentStore.writeRestoreOnStartupUrls(List.of());
        assertTrue(ChromeMultiInstancePersistentStore.readRestoreOnStartupUrls().isEmpty());
    }
}
