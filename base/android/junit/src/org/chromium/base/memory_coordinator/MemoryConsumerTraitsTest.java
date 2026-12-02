// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.memory_coordinator;

import static org.junit.Assert.assertEquals;

import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Tests for {@link MemoryConsumerTraits}. */
@RunWith(BaseRobolectricTestRunner.class)
public class MemoryConsumerTraitsTest {
    @Test
    public void testActiveTraitsBuilder() {
        MemoryConsumerTraits traits =
                new MemoryConsumerTraits.Builder(
                                EstimatedMemoryUsage.SMALL,
                                ReleaseMemoryDataAccess.NONE,
                                InformationRetention.LOSSLESS,
                                ExecutionType.SYNCHRONOUS)
                        .setSupportsMemoryLimit(SupportsMemoryLimit.YES)
                        .setInProcess(InProcess.YES)
                        .setIsStateful(IsStateful.YES)
                        .setRecoveryBehavior(RecoveryBehavior.IMMEDIATE)
                        .setReleaseMemoryCpuCost(ReleaseMemoryCpuCost.EXPENSIVE)
                        .setAffectedByBackgrounding(AffectedByBackgrounding.AFTER_MEDIUM_DELAY)
                        .setAffectedByMemoryPressure(AffectedByMemoryPressure.NO)
                        .build();

        assertEquals(ConsumerType.ACTIVE, traits.getConsumerType());
        assertEquals(EstimatedMemoryUsage.SMALL, traits.getEstimatedMemoryUsage());
        assertEquals(ReleaseMemoryDataAccess.NONE, traits.getReleaseMemoryDataAccess());
        assertEquals(InformationRetention.LOSSLESS, traits.getInformationRetention());
        assertEquals(ExecutionType.SYNCHRONOUS, traits.getExecutionType());
        assertEquals(SupportsMemoryLimit.YES, traits.getSupportsMemoryLimit());
        assertEquals(InProcess.YES, traits.getInProcess());
        assertEquals(MemoryType.JAVA_HEAP, traits.getMemoryType());
        assertEquals(IsStateful.YES, traits.getIsStateful());
        assertEquals(RecoveryBehavior.IMMEDIATE, traits.getRecoveryBehavior());
        assertEquals(ReleaseMemoryCpuCost.EXPENSIVE, traits.getReleaseMemoryCpuCost());
        assertEquals(
                AffectedByBackgrounding.AFTER_MEDIUM_DELAY, traits.getAffectedByBackgrounding());
        assertEquals(AffectedByMemoryPressure.NO, traits.getAffectedByMemoryPressure());
    }

    @Test
    public void testPassiveTraits() {
        MemoryConsumerTraits passive = MemoryConsumerTraits.createPassive();

        assertEquals(ConsumerType.PASSIVE, passive.getConsumerType());
        assertEquals(EstimatedMemoryUsage.NA, passive.getEstimatedMemoryUsage());
        assertEquals(ReleaseMemoryDataAccess.NA, passive.getReleaseMemoryDataAccess());
        assertEquals(InformationRetention.NA, passive.getInformationRetention());
        assertEquals(ExecutionType.SYNCHRONOUS, passive.getExecutionType());
        assertEquals(SupportsMemoryLimit.YES, passive.getSupportsMemoryLimit());
        assertEquals(InProcess.NA, passive.getInProcess());
        assertEquals(MemoryType.JAVA_HEAP, passive.getMemoryType());
        assertEquals(RecoveryBehavior.NA, passive.getRecoveryBehavior());
        assertEquals(ReleaseMemoryCpuCost.NA, passive.getReleaseMemoryCpuCost());
        assertEquals(AffectedByBackgrounding.NO, passive.getAffectedByBackgrounding());
        assertEquals(AffectedByMemoryPressure.YES, passive.getAffectedByMemoryPressure());
    }

    @Test
    public void testEqualsAndHashCode() {
        MemoryConsumerTraits traitsA =
                new MemoryConsumerTraits.Builder(
                                EstimatedMemoryUsage.SMALL,
                                ReleaseMemoryDataAccess.NONE,
                                InformationRetention.LOSSLESS,
                                ExecutionType.SYNCHRONOUS)
                        .build();

        MemoryConsumerTraits traitsB =
                new MemoryConsumerTraits.Builder(
                                EstimatedMemoryUsage.SMALL,
                                ReleaseMemoryDataAccess.NONE,
                                InformationRetention.LOSSLESS,
                                ExecutionType.SYNCHRONOUS)
                        .build();

        MemoryConsumerTraits traitsC =
                new MemoryConsumerTraits.Builder(
                                EstimatedMemoryUsage.LARGE,
                                ReleaseMemoryDataAccess.READS,
                                InformationRetention.LOSSY,
                                ExecutionType.ASYNCHRONOUS)
                        .build();

        assertEquals(traitsA, traitsB);
        assertEquals(traitsA.hashCode(), traitsB.hashCode());
        org.junit.Assert.assertNotEquals(traitsA, traitsC);
        org.junit.Assert.assertNotEquals(traitsA, MemoryConsumerTraits.createPassive());
    }

    @Test
    public void testGetPackedTraits() {
        MemoryConsumerTraits traits =
                new MemoryConsumerTraits.Builder(
                                EstimatedMemoryUsage.SMALL,
                                ReleaseMemoryDataAccess.NONE,
                                InformationRetention.LOSSLESS,
                                ExecutionType.SYNCHRONOUS)
                        .setSupportsMemoryLimit(SupportsMemoryLimit.YES)
                        .setInProcess(InProcess.YES)
                        .setMemoryType(MemoryType.UNMANAGED)
                        .setIsStateful(IsStateful.YES)
                        .setRecoveryBehavior(RecoveryBehavior.IMMEDIATE)
                        .setReleaseMemoryCpuCost(ReleaseMemoryCpuCost.EXPENSIVE)
                        .setAffectedByBackgrounding(AffectedByBackgrounding.AFTER_MEDIUM_DELAY)
                        .setAffectedByMemoryPressure(AffectedByMemoryPressure.NO)
                        .build();

        int packed = traits.getPackedTraits();
        assertEquals(ConsumerType.ACTIVE, packed & 0x1);
        assertEquals(EstimatedMemoryUsage.SMALL, (packed >> 1) & 0x3);
        assertEquals(ReleaseMemoryDataAccess.NONE, (packed >> 3) & 0x3);
        assertEquals(InformationRetention.LOSSLESS, (packed >> 5) & 0x3);
        assertEquals(ExecutionType.SYNCHRONOUS, (packed >> 7) & 0x1);
        assertEquals(SupportsMemoryLimit.YES, (packed >> 8) & 0x1);
        assertEquals(InProcess.YES, (packed >> 9) & 0x3);
        assertEquals(RecreateMemoryCost.NA, (packed >> 11) & 0x3);
        assertEquals(MemoryType.UNMANAGED, (packed >> 13) & 0x7);
        assertEquals(GarbageCollectsV8Heap.NO, (packed >> 16) & 0x1);
        assertEquals(IsStateful.YES, (packed >> 17) & 0x1);
        assertEquals(ReleaseMemoryCpuCost.EXPENSIVE, (packed >> 18) & 0x3);
        assertEquals(RecoveryBehavior.IMMEDIATE, (packed >> 20) & 0x3);
        assertEquals(AffectedByBackgrounding.AFTER_MEDIUM_DELAY, (packed >> 22) & 0x3);
        assertEquals(AffectedByMemoryPressure.NO, (packed >> 24) & 0x1);
    }
}
