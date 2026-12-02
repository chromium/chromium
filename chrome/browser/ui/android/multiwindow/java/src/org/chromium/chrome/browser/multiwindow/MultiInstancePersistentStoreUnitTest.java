// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.multiwindow.MultiInstanceDataProto.MultiInstanceData;
import org.chromium.chrome.browser.multiwindow.MultiWindowMetricsUtils.WindowingMode;

import java.util.HashSet;
import java.util.Set;

/**
 * Unit tests for {@link MultiInstancePersistentStore}. Focuses on the Protobuf implementation for
 * global fields.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class MultiInstancePersistentStoreUnitTest {

    @Before
    public void setUp() {
        MultiInstancePersistentStore.ensureInitialized();
    }

    @After
    public void tearDown() {
        MultiInstancePersistentStore.resetForTesting();
    }

    @Test
    public void testMultiWindowModeCycleStartTime() {
        // Test default value.
        assertFalse(MultiInstancePersistentStore.containsMultiWindowModeCycleStartTime());
        assertEquals(0L, MultiInstancePersistentStore.readMultiWindowModeCycleStartTime());

        // Verify that the value is successfully written to the store.
        long startTime = 11111L;
        MultiInstancePersistentStore.writeMultiWindowModeCycleStartTime(startTime);
        assertTrue(MultiInstancePersistentStore.containsMultiWindowModeCycleStartTime());
        assertEquals(startTime, MultiInstancePersistentStore.readMultiWindowModeCycleStartTime());
    }

    @Test
    public void testMultiWindowModeStartTime() {
        int modeIndex = WindowingMode.DESKTOP_WINDOW;
        long startTime = 22222L;

        // Test default value.
        assertFalse(MultiInstancePersistentStore.containsMultiWindowModeStartTime(modeIndex));
        assertEquals(0L, MultiInstancePersistentStore.readMultiWindowModeStartTime(modeIndex, 0L));

        // Verify that the value is successfully written to the store.
        MultiInstancePersistentStore.writeMultiWindowModeStartTime(modeIndex, startTime);
        assertTrue(MultiInstancePersistentStore.containsMultiWindowModeStartTime(modeIndex));
        assertEquals(
                startTime,
                MultiInstancePersistentStore.readMultiWindowModeStartTime(modeIndex, 0L));

        // Verify that the value is successfully cleared.
        MultiInstancePersistentStore.removeMultiWindowModeStartTime(modeIndex);
        assertFalse(MultiInstancePersistentStore.containsMultiWindowModeStartTime(modeIndex));
        assertEquals(0L, MultiInstancePersistentStore.readMultiWindowModeStartTime(modeIndex, 0L));
    }

    @Test
    public void testMultiWindowStartTime() {
        // Test default value.
        assertEquals(0L, MultiInstancePersistentStore.readMultiWindowStartTime());

        // Verify that the value is successfully written to the store.
        long startTime = 12345L;
        MultiInstancePersistentStore.writeMultiWindowStartTime(startTime);
        assertEquals(startTime, MultiInstancePersistentStore.readMultiWindowStartTime());
    }

    @Test
    public void testCloseWindowSkipConfirm() {
        // Test default value.
        assertFalse(MultiInstancePersistentStore.readCloseWindowSkipConfirm());

        // Verify that the value is successfully written to the store.
        MultiInstancePersistentStore.writeCloseWindowSkipConfirm(true);
        assertTrue(MultiInstancePersistentStore.readCloseWindowSkipConfirm());

        MultiInstancePersistentStore.writeCloseWindowSkipConfirm(false);
        assertFalse(MultiInstancePersistentStore.readCloseWindowSkipConfirm());
    }

    @Test
    public void testMaxInstanceLimit() {
        // Test default value.
        int defaultLimit = 5;
        assertEquals(defaultLimit, MultiInstancePersistentStore.readMaxInstanceLimit(defaultLimit));

        // Verify that the value is successfully written to the store.
        int limit = 10;
        MultiInstancePersistentStore.writeMaxInstanceLimit(limit);
        assertEquals(limit, MultiInstancePersistentStore.readMaxInstanceLimit(defaultLimit));
    }

    @Test
    public void testInstanceLimitDowngradeTriggered() {
        // Test default value.
        assertFalse(MultiInstancePersistentStore.readInstanceLimitDowngradeTriggered());

        // Verify that the value is successfully written to the store.
        MultiInstancePersistentStore.writeInstanceLimitDowngradeTriggered(true);
        assertTrue(MultiInstancePersistentStore.readInstanceLimitDowngradeTriggered());

        MultiInstancePersistentStore.writeInstanceLimitDowngradeTriggered(false);
        assertFalse(MultiInstancePersistentStore.readInstanceLimitDowngradeTriggered());
    }

    @Test
    public void testMaxCountHistogramStartTime() {
        // Test default value.
        assertEquals(0L, MultiInstancePersistentStore.readMaxCountHistogramStartTime());

        // Verify that the value is successfully written to the store.
        long startTime = 54321L;
        MultiInstancePersistentStore.writeMaxCountHistogramStartTime(startTime);
        assertEquals(startTime, MultiInstancePersistentStore.readMaxCountHistogramStartTime());
    }

    @Test
    public void testDailyMaxActiveInstanceCount() {
        // Test default value.
        assertEquals(0, MultiInstancePersistentStore.readDailyMaxActiveInstanceCount());

        // Verify that the value is successfully written to the store.
        int instanceCount = 7;
        MultiInstancePersistentStore.writeDailyMaxActiveInstanceCount(instanceCount);
        assertEquals(instanceCount, MultiInstancePersistentStore.readDailyMaxActiveInstanceCount());
    }

    @Test
    public void testDailyMaxInstanceCount() {
        // Test default value.
        assertEquals(0, MultiInstancePersistentStore.readDailyMaxInstanceCount());

        // Verify that the value is successfully written to the store.
        int instanceCount = 12;
        MultiInstancePersistentStore.writeDailyMaxInstanceCount(instanceCount);
        assertEquals(instanceCount, MultiInstancePersistentStore.readDailyMaxInstanceCount());
    }

    @Test
    public void testDailyMaxIncognitoInstanceCount() {
        // Test default value.
        assertEquals(0, MultiInstancePersistentStore.readDailyMaxIncognitoInstanceCount());

        // Verify that the value is successfully written to the store.
        int instanceCount = 3;
        MultiInstancePersistentStore.writeDailyMaxIncognitoInstanceCount(instanceCount);
        assertEquals(
                instanceCount, MultiInstancePersistentStore.readDailyMaxIncognitoInstanceCount());
    }

    @Test
    public void testMultiInstanceStartTime() {
        // Test default value.
        assertEquals(0L, MultiInstancePersistentStore.readMultiInstanceStartTime());

        // Verify that the value is successfully written to the store.
        long startTime = 99999L;
        MultiInstancePersistentStore.writeMultiInstanceStartTime(startTime);
        assertEquals(startTime, MultiInstancePersistentStore.readMultiInstanceStartTime());
    }

    @Test
    public void testMultiWindowModeDurationMs() {
        int modeIndex = WindowingMode.FULLSCREEN;
        long duration = 33333L;
        // Test default value.
        assertFalse(MultiInstancePersistentStore.containsMultiWindowModeDurationMs(modeIndex));
        assertEquals(0L, MultiInstancePersistentStore.readMultiWindowModeDurationMs(modeIndex));

        // Verify that the value is successfully written to the store.
        MultiInstancePersistentStore.writeMultiWindowModeDurationMs(modeIndex, duration);
        assertTrue(MultiInstancePersistentStore.containsMultiWindowModeDurationMs(modeIndex));
        assertEquals(
                duration, MultiInstancePersistentStore.readMultiWindowModeDurationMs(modeIndex));

        // Verify that the value is successfully cleared.
        MultiInstancePersistentStore.removeMultiWindowModeDurationMs(modeIndex);
        assertFalse(MultiInstancePersistentStore.containsMultiWindowModeDurationMs(modeIndex));
        assertEquals(0L, MultiInstancePersistentStore.readMultiWindowModeDurationMs(modeIndex));
    }

    @Test
    public void testMultiWindowModeActivities() {
        int modeIndex = WindowingMode.MULTI_WINDOW;
        Set<String> activities = new HashSet<>();
        activities.add("Activity1");
        activities.add("Activity2");

        // Test default value.
        assertTrue(MultiInstancePersistentStore.readMultiWindowModeActivities(modeIndex).isEmpty());

        // Verify that the value is successfully written to the store.
        MultiInstancePersistentStore.writeMultiWindowModeActivities(modeIndex, activities);
        assertEquals(
                activities, MultiInstancePersistentStore.readMultiWindowModeActivities(modeIndex));

        // Verify that the value is successfully cleared.
        MultiInstancePersistentStore.writeMultiWindowModeActivities(modeIndex, new HashSet<>());
        assertTrue(MultiInstancePersistentStore.readMultiWindowModeActivities(modeIndex).isEmpty());
    }

    @Test
    public void testWritesCoalesced() {
        MultiInstancePersistentStore.writeMaxInstanceLimit(1);
        MultiInstancePersistentStore.writeMaxInstanceLimit(2);
        MultiInstancePersistentStore.writeMaxInstanceLimit(3);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(1, MultiInstancePersistentStore.getWriteCountForTesting());
        assertEquals(
                3,
                MultiInstancePersistentStore.loadProtoFromFile()
                        .getMultiInstanceMaxInstanceLimit());
    }

    @Test
    public void testLazyWriteDelayed() {
        MultiInstancePersistentStore.sData =
                MultiInstanceData.newBuilder().setMultiInstanceMaxInstanceLimit(4).build();
        MultiInstancePersistentStore.saveProtoLazily();
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(0, MultiInstancePersistentStore.getWriteCountForTesting());

        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(1, MultiInstancePersistentStore.getWriteCountForTesting());
        assertEquals(
                4,
                MultiInstancePersistentStore.loadProtoFromFile()
                        .getMultiInstanceMaxInstanceLimit());
    }

    @Test
    public void testImmediateWriteIncludesLazyChanges() {
        MultiInstancePersistentStore.sData =
                MultiInstanceData.newBuilder().setMultiInstanceMaxInstanceLimit(4).build();
        MultiInstancePersistentStore.saveProtoLazily();
        MultiInstancePersistentStore.writeCloseWindowSkipConfirm(true);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(1, MultiInstancePersistentStore.getWriteCountForTesting());

        // The delayed write has nothing left to write.
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        assertEquals(1, MultiInstancePersistentStore.getWriteCountForTesting());
        MultiInstanceData data = MultiInstancePersistentStore.loadProtoFromFile();
        assertEquals(4, data.getMultiInstanceMaxInstanceLimit());
        assertTrue(data.getMultiInstanceCloseWindowSkipConfirm());
    }
}
