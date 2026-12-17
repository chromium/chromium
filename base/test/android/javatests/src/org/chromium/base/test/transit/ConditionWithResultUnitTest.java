// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertThrows;

import static org.chromium.base.test.transit.Conditions.onInstrumentationThread;
import static org.chromium.base.test.transit.Conditions.waitFor;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link ConditionWithResult}. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class ConditionWithResultUnitTest {
    @Rule public final PublicTransitUnitTestRule mTransitRule = new PublicTransitUnitTestRule();

    private static class FakeConditionWithResult extends ConditionWithResult<String> {
        private ConditionStatusWithResult<String> mNextStatus =
                Condition.notFulfilled().withoutResult();
        private @Nullable RuntimeException mNextException;

        FakeConditionWithResult() {
            super(/* isRunOnUiThread= */ false);
        }

        @Override
        protected ConditionStatusWithResult<String> resolveWithSuppliers() {
            if (mNextException != null) {
                throw mNextException;
            }
            return mNextStatus;
        }

        @Override
        public String buildDescription() {
            return "fake producer";
        }
    }

    @Test
    public void testClearsResultOnWithoutResultAndException() throws Exception {
        FakeConditionWithResult condition = new FakeConditionWithResult();
        State state = new State("test state");
        state.declareEnterConditionAsElement(condition);
        state.setStateTransitioningTo();

        condition.mNextStatus = Condition.fulfilled().withResult("first");
        assertThat(condition.check().isFulfilled()).isTrue();
        assertThat(condition.get()).isEqualTo("first");

        // Returning withoutResult() clears the previously latched result.
        condition.mNextStatus = Condition.notFulfilled().withoutResult();
        assertThat(condition.check().isFulfilled()).isFalse();
        assertThat(condition.get()).isNull();

        // A non-fulfilled status with an explicit result still supplies that result.
        condition.mNextStatus = Condition.notFulfilled().withResult("partial");
        assertThat(condition.check().isFulfilled()).isFalse();
        assertThat(condition.get()).isEqualTo("partial");

        condition.mNextStatus = Condition.awaiting("waiting").withoutResult();
        assertThat(condition.check().isAwaiting()).isTrue();
        assertThat(condition.get()).isNull();

        // Throwing from resolveWithSuppliers() does not leave a stale result behind.
        condition.mNextStatus = Condition.fulfilled().withResult("second");
        assertThat(condition.check().isFulfilled()).isTrue();
        assertThat(condition.get()).isEqualTo("second");

        condition.mNextException = new IllegalStateException("boom");
        assertThrows(IllegalStateException.class, condition::check);
        assertThat(condition.get()).isNull();

        // A throwing dependent supplier in checkDependentSuppliers() also clears a prior result.
        AtomicReference<@Nullable RuntimeException> inputError = new AtomicReference<>();
        ConditionWithResult<String> dependent =
                onInstrumentationThread()
                        .notNullCondition(
                                "derived",
                                () -> {
                                    RuntimeException error = inputError.get();
                                    if (error != null) {
                                        throw error;
                                    }
                                    return "ok";
                                },
                                value -> value);
        State dependentState = new State("dependent state");
        dependentState.declareEnterConditionAsElement(dependent);
        dependentState.setStateTransitioningTo();
        assertThat(dependent.check().isFulfilled()).isTrue();
        assertThat(dependent.get()).isEqualTo("ok");

        inputError.set(new IllegalStateException("supplier boom"));
        assertThrows(IllegalStateException.class, dependent::check);
        assertThat(dependent.get()).isNull();
    }

    @Test
    public void testDependentConditionBlocksWhenProducerClearsResult() {
        AtomicReference<@Nullable String> raw = new AtomicReference<>("stale");
        ConditionWithResult<String> producer =
                onInstrumentationThread().notNullCondition("value", raw::get);
        Condition dependent =
                onInstrumentationThread().equalsCondition("dependent", producer, "stale");
        AtomicInteger gateChecks = new AtomicInteger();
        Condition gate =
                onInstrumentationThread()
                        .booleanCondition(
                                "gate",
                                () -> {
                                    if (gateChecks.getAndIncrement() == 0) {
                                        raw.set(null);
                                        return false;
                                    }
                                    return true;
                                });

        TravelException e =
                mTransitRule.runTransitionExpectingThrow(
                        TravelException.class, () -> waitFor(100, producer, dependent, gate));
        assertThat(producer.get()).isNull();
        assertThat(e).hasMessageThat().contains("[FAIL] value is not null");
        assertThat(e).hasMessageThat().contains("[BLKD] dependent is \"stale\" {blocked on [1]");
    }

    @Test
    public void testDependentConditionDoesNotSeeStaleResultBeforeRecovery() throws Throwable {
        AtomicReference<@Nullable String> raw = new AtomicReference<>("stale");
        List<String> observedByDependent = new ArrayList<>();
        ConditionWithResult<String> producer =
                onInstrumentationThread().notNullCondition("value", raw::get);
        Condition dependent =
                onInstrumentationThread()
                        .booleanCondition(
                                "dependent",
                                producer,
                                value -> {
                                    observedByDependent.add(value);
                                    return "fresh".equals(value);
                                });
        AtomicInteger driverChecks = new AtomicInteger();
        Condition driver =
                onInstrumentationThread()
                        .booleanCondition(
                                "driver",
                                () -> {
                                    int step = driverChecks.getAndIncrement();
                                    if (step == 0) {
                                        raw.set(null);
                                        return false;
                                    }
                                    if (step == 1) {
                                        raw.set("fresh");
                                        return false;
                                    }
                                    return true;
                                });

        mTransitRule.runTransition(() -> waitFor(producer, dependent, driver));

        assertThat(observedByDependent).containsExactly("stale", "fresh").inOrder();
        assertThat(producer.getFromPast()).isEqualTo("fresh");
    }

    @Test
    public void testChainedConditionWithResultClearsResultWhenBlocked() {
        AtomicReference<@Nullable String> raw = new AtomicReference<>(" stale ");
        ConditionWithResult<String> parent =
                onInstrumentationThread().notNullCondition("raw", raw::get);
        ConditionWithResult<String> derived =
                onInstrumentationThread().notNullCondition("trimmed", parent, String::trim);
        Condition leaf = onInstrumentationThread().equalsCondition("leaf", derived, "stale");
        AtomicInteger gateChecks = new AtomicInteger();
        Condition gate =
                onInstrumentationThread()
                        .booleanCondition(
                                "gate",
                                () -> {
                                    if (gateChecks.getAndIncrement() == 0) {
                                        raw.set(null);
                                        return false;
                                    }
                                    return true;
                                });

        TravelException e =
                mTransitRule.runTransitionExpectingThrow(
                        TravelException.class, () -> waitFor(100, parent, derived, leaf, gate));
        assertThat(parent.get()).isNull();
        assertThat(derived.get()).isNull();
        assertThat(e).hasMessageThat().contains("[FAIL] raw is not null");
        assertThat(e).hasMessageThat().contains("[BLKD] trimmed is not null {blocked on [1]");
        assertThat(e).hasMessageThat().contains("[BLKD] leaf is \"stale\" {blocked on [2]");
    }
}
