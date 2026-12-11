// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static com.google.common.truth.Truth.assertThat;
import static com.google.common.truth.Truth.assertWithMessage;

import static org.hamcrest.Matchers.containsString;
import static org.hamcrest.Matchers.greaterThan;
import static org.hamcrest.Matchers.hasSize;
import static org.hamcrest.Matchers.nullValue;
import static org.junit.Assert.assertThrows;

import static org.chromium.base.test.transit.Conditions.booleanCondition;
import static org.chromium.base.test.transit.Conditions.equalsCondition;
import static org.chromium.base.test.transit.Conditions.matcherCondition;
import static org.chromium.base.test.transit.Conditions.notNullCondition;
import static org.chromium.base.test.transit.Conditions.onInstrumentationThread;
import static org.chromium.base.test.transit.Conditions.waitFor;
import static org.chromium.base.test.transit.Triggers.runTo;

import android.os.Looper;

import org.hamcrest.BaseMatcher;
import org.hamcrest.Description;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.transit.PublicTransitUnitTestRule.AsyncTransition;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.List;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link Conditions}. */
@RunWith(BaseRobolectricTestRunner.class)
@NullMarked
public class ConditionsUnitTest {
    @Rule public final PublicTransitUnitTestRule mTransitRule = new PublicTransitUnitTestRule();

    @Test
    public void testEqualsCondition_objectAndNull() throws Exception {
        AtomicReference<@Nullable String> title = new AtomicReference<>("bar");
        Condition condition = equalsCondition("tab title", title::get, "foo");
        assertThat(condition.isRunOnUiThread()).isTrue();
        assertThat(condition.buildDescription()).isEqualTo("tab title is \"foo\"");

        ConditionStatus unfulfilled = condition.check();
        assertThat(unfulfilled.isFulfilled()).isFalse();
        assertThat(unfulfilled.getMessage()).isEqualTo("actual: \"bar\"");

        title.set("foo");
        ConditionStatus fulfilled = condition.check();
        assertThat(fulfilled.isFulfilled()).isTrue();
        assertThat(fulfilled.getMessage()).isEqualTo("actual: \"foo\"");

        Condition nullExpected = equalsCondition("active dialog", title::get, null);
        assertThat(nullExpected.buildDescription()).isEqualTo("active dialog is null");
        assertThat(nullExpected.check().isFulfilled()).isFalse();
        title.set(null);
        assertThat(nullExpected.check().isFulfilled()).isTrue();
        assertThat(nullExpected.check().getMessage()).isEqualTo("actual: null");
    }

    @Test
    public void testEqualsCondition_int() throws Exception {
        AtomicInteger count = new AtomicInteger(1);
        Condition condition = equalsCondition("tab count", count::get, 2);
        assertThat(condition.isRunOnUiThread()).isTrue();
        assertThat(condition.buildDescription()).isEqualTo("tab count is 2");

        ConditionStatus unfulfilled = condition.check();
        assertThat(unfulfilled.isFulfilled()).isFalse();
        assertThat(unfulfilled.getMessage()).isEqualTo("actual: 1");

        count.set(2);
        ConditionStatus fulfilled = condition.check();
        assertThat(fulfilled.isFulfilled()).isTrue();
        assertThat(fulfilled.getMessage()).isEqualTo("actual: 2");

        // Nullable boxed Integer compared against a primitive int literal stays null-safe.
        AtomicReference<@Nullable Integer> nullableCount = new AtomicReference<>(null);
        Condition nullableIntCondition = equalsCondition("nullable count", nullableCount::get, 2);
        assertThat(nullableIntCondition.check().isFulfilled()).isFalse();
        assertThat(nullableIntCondition.check().getMessage()).isEqualTo("actual: null");
        nullableCount.set(2);
        assertThat(nullableIntCondition.check().isFulfilled()).isTrue();
    }

    @Test
    public void testBooleanCondition() throws Exception {
        AtomicBoolean showing = new AtomicBoolean(false);
        Condition condition = booleanCondition("app menu showing", showing::get);
        assertThat(condition.isRunOnUiThread()).isTrue();
        assertThat(condition.buildDescription()).isEqualTo("app menu showing");

        assertThat(condition.check().isFulfilled()).isFalse();
        showing.set(true);
        assertThat(condition.check().isFulfilled()).isTrue();
    }

    @Test
    public void testMatcherCondition_mismatchAndCollectionMatcher() throws Exception {
        AtomicReference<String> url = new AtomicReference<>("https://example.com/bar");
        Condition condition = matcherCondition("tab URL", url::get, containsString("foo"));
        assertThat(condition.isRunOnUiThread()).isTrue();
        assertThat(condition.buildDescription())
                .isEqualTo("tab URL matches a string containing \"foo\"");

        ConditionStatus mismatch = condition.check();
        assertThat(mismatch.isFulfilled()).isFalse();
        assertThat(mismatch.getMessage()).isEqualTo("was \"https://example.com/bar\"");

        url.set("https://example.com/foo");
        ConditionStatus matched = condition.check();
        assertThat(matched.isFulfilled()).isTrue();
        assertThat(matched.getMessage()).isEqualTo("actual: \"https://example.com/foo\"");

        // Matcher<? super T> accepts supertype matchers like hasSize(2) on List<String>.
        AtomicReference<List<String>> items = new AtomicReference<>(List.of("a"));
        Condition sizeCondition = matcherCondition("items", items::get, hasSize(2));
        assertThat(sizeCondition.check().isFulfilled()).isFalse();
        items.set(List.of("a", "b"));
        assertThat(sizeCondition.check().isFulfilled()).isTrue();

        // Fallback message when a Matcher writes no mismatch description.
        Condition silentMatcherCondition =
                matcherCondition(
                        "value",
                        () -> 42,
                        new BaseMatcher<Integer>() {
                            @Override
                            public boolean matches(Object item) {
                                return false;
                            }

                            @Override
                            public void describeTo(Description description) {
                                description.appendText("never");
                            }

                            @Override
                            public void describeMismatch(Object item, Description description) {}
                        });
        assertThat(silentMatcherCondition.check().getMessage()).isEqualTo("actual: 42");
    }

    @Test
    public void testNotNullCondition_dependentChainAndWaitFor() throws Throwable {
        AtomicReference<@Nullable String> raw = new AtomicReference<>(null);
        ConditionWithResult<String> parent =
                onInstrumentationThread().notNullCondition("label", raw::get);
        ConditionWithResult<String> trimmed =
                onInstrumentationThread().notNullCondition("trimmed", parent, String::trim);

        mTransitRule.runTransition(
                () ->
                        runTo(() -> raw.set(" hello "))
                                .waitFor(
                                        parent,
                                        trimmed,
                                        onInstrumentationThread()
                                                .equalsCondition("trimmed text", trimmed, "hello"),
                                        onInstrumentationThread()
                                                .equalsCondition(
                                                        "trimmed length",
                                                        trimmed,
                                                        String::length,
                                                        5),
                                        onInstrumentationThread()
                                                .booleanCondition(
                                                        "starts with h",
                                                        trimmed,
                                                        s -> s.startsWith("h")),
                                        onInstrumentationThread()
                                                .matcherCondition(
                                                        "length > 0",
                                                        trimmed,
                                                        String::length,
                                                        greaterThan(0))));

        assertThat(parent.get()).isEqualTo(" hello ");
        assertThat(trimmed.getFromPast()).isEqualTo("hello");
    }

    @Test
    public void testWaitFor_blockedDependentConditionReport() {
        ConditionWithResult<String> producer =
                onInstrumentationThread()
                        .notNullCondition("first child", () -> (@Nullable String) null);
        Condition dependent =
                onInstrumentationThread()
                        .matcherCondition("child length", producer, String::length, greaterThan(0));
        // The producer passed directly is awaited, so a null |expected| cannot pass early.
        Condition directDependent =
                onInstrumentationThread().equalsCondition("child", producer, null);

        TravelException e =
                mTransitRule.runTransitionExpectingThrow(
                        TravelException.class,
                        () -> waitFor(100, producer, dependent, directDependent));
        assertThat(e).hasMessageThat().contains("[FAIL] first child is not null");
        assertThat(e)
                .hasMessageThat()
                .contains("[BLKD] child length matches a value greater than <0> {blocked on [1]");
        assertThat(e).hasMessageThat().contains("[BLKD] child is null {blocked on [1]");
    }

    @Test
    public void testWaitFor_pollsUntilFulfilledAndEmptyAsserts() throws Throwable {
        AtomicInteger polls = new AtomicInteger();
        mTransitRule.runTransition(
                () ->
                        waitFor(
                                onInstrumentationThread()
                                        .equalsCondition("poll count", polls::incrementAndGet, 2)));
        assertThat(polls.get()).isEqualTo(2);

        AtomicReference<@Nullable String> result = new AtomicReference<>();
        mTransitRule.runTransition(
                () ->
                        result.set(
                                waitFor(
                                        onInstrumentationThread()
                                                .notNullCondition("item", () -> "ok"))));
        assertThat(result.get()).isEqualTo("ok");

        assertThrows(AssertionError.class, () -> waitFor());
    }

    @Test
    public void testThreadDefaultUiAndOnInstrumentationThread() throws Throwable {
        AtomicBoolean uiRanOnMain = new AtomicBoolean(false);
        AtomicBoolean done = new AtomicBoolean(false);
        AsyncTransition uiTransition =
                mTransitRule.startTransition(
                        () -> {
                            try {
                                waitFor(
                                        booleanCondition(
                                                "runs on UI thread",
                                                () -> {
                                                    uiRanOnMain.set(
                                                            Looper.myLooper()
                                                                    == Looper.getMainLooper());
                                                    return true;
                                                }));
                            } finally {
                                done.set(true);
                            }
                        });
        long deadline = System.nanoTime() + 5_000_000_000L;
        while (!done.get() && System.nanoTime() < deadline) {
            ShadowLooper.idleMainLooper();
            Thread.sleep(5);
        }
        assertWithMessage("Timed out waiting for UI thread transition").that(done.get()).isTrue();
        uiTransition.join();
        assertThat(uiRanOnMain.get()).isTrue();

        AtomicBoolean instRanOnMain = new AtomicBoolean(true);
        mTransitRule.runTransition(
                () ->
                        waitFor(
                                onInstrumentationThread()
                                        .booleanCondition(
                                                "runs on instrumentation thread",
                                                () -> {
                                                    instRanOnMain.set(
                                                            Looper.myLooper()
                                                                    == Looper.getMainLooper());
                                                    return true;
                                                })));
        assertThat(instRanOnMain.get()).isFalse();
    }

    @Test
    public void testOnInstrumentationThread_flagAndCovariantWithTimeout() {
        ConditionWithResult<String> notNull =
                onInstrumentationThread().notNullCondition("item", () -> "ok").withTimeout(100);
        assertThat(notNull.isRunOnUiThread()).isFalse();
        assertThat(notNull.getTimeoutMs()).isEqualTo(100);
        assertThat(onInstrumentationThread().equalsCondition("x", () -> 1, 1).isRunOnUiThread())
                .isFalse();
        assertThat(onInstrumentationThread().booleanCondition("b", () -> true).isRunOnUiThread())
                .isFalse();
        assertThat(
                        onInstrumentationThread()
                                .matcherCondition("m", () -> "abc", containsString("b"))
                                .isRunOnUiThread())
                .isFalse();

        // Top-level factories default to UI thread, including dependent overloads.
        ConditionWithResult<String> uiParent = notNullCondition("ui item", () -> "ok");
        assertThat(uiParent.isRunOnUiThread()).isTrue();
        assertThat(equalsCondition("eq", uiParent, String::length, 2).isRunOnUiThread()).isTrue();
        assertThat(booleanCondition("bool", uiParent, s -> !s.isEmpty()).isRunOnUiThread())
                .isTrue();
        assertThat(notNullCondition("nn", uiParent, String::trim).isRunOnUiThread()).isTrue();
        assertThat(
                        matcherCondition("m", uiParent, String::length, greaterThan(0))
                                .isRunOnUiThread())
                .isTrue();
    }

    @Test
    public void testInputSupplier_blockedThenNotFulfilledThenFulfilled() throws Exception {
        AtomicReference<@Nullable String> input = new AtomicReference<>(null);
        AtomicReference<@Nullable String> extracted = new AtomicReference<>(null);
        ConditionWithResult<String> condition =
                notNullCondition("extracted", input::get, unused -> extracted.get());
        assertThat(condition.isRunOnUiThread()).isTrue();

        assertThat(condition.check().isAwaiting()).isTrue();
        input.set("in");
        ConditionStatus notFulfilled = condition.check();
        assertThat(notFulfilled.isAwaiting()).isFalse();
        assertThat(notFulfilled.isFulfilled()).isFalse();
        extracted.set("out");
        assertThat(condition.check().isFulfilled()).isTrue();

        AtomicReference<@Nullable String> value = new AtomicReference<>(null);
        ConditionWithResult<String> simple = notNullCondition("value", value::get);
        assertThat(simple.check().isFulfilled()).isFalse();
        value.set("set");
        assertThat(simple.check().isFulfilled()).isTrue();

        // The input is read once per check: going back to null between reads blocks, not NPEs.
        AtomicInteger reads = new AtomicInteger();
        Condition flaky =
                equalsCondition(
                        "length",
                        () -> reads.getAndIncrement() == 0 ? "a" : (@Nullable String) null,
                        String::length,
                        1);
        assertThat(flaky.check().isAwaiting()).isTrue();
    }

    @Test
    public void testElementInput() throws Throwable {
        AtomicReference<@Nullable String> raw = new AtomicReference<>(null);
        State state = new State("label state");
        Element<String> label =
                state.declareEnterConditionAsElement(
                        onInstrumentationThread().notNullCondition("label", raw::get));

        mTransitRule.runTransition(
                () ->
                        runTo(() -> raw.set("hello"))
                                .enterStateAnd(state)
                                .waitForAnd(
                                        onInstrumentationThread()
                                                .equalsCondition("label text", label, "hello"),
                                        onInstrumentationThread()
                                                .matcherCondition(
                                                        "label length",
                                                        label,
                                                        String::length,
                                                        greaterThan(0)))
                                .complete());

        assertThat(label.value()).isEqualTo("hello");
    }

    @Test
    public void testMatcherCondition_nullActual() throws Exception {
        Condition isNull = matcherCondition("dialog", () -> (@Nullable String) null, nullValue());
        ConditionStatus fulfilled = isNull.check();
        assertThat(fulfilled.isFulfilled()).isTrue();
        assertThat(fulfilled.getMessage()).isEqualTo("actual: null");

        Condition contains =
                matcherCondition("title", () -> (@Nullable String) null, containsString("a"));
        ConditionStatus mismatch = contains.check();
        assertThat(mismatch.isFulfilled()).isFalse();
        assertThat(mismatch.getMessage()).isEqualTo("was null");
    }

    @Test
    public void testEqualsCondition_sameTextDifferentType() throws Exception {
        Condition condition = equalsCondition("count", () -> 0L, 0);
        ConditionStatus status = condition.check();
        assertThat(status.isFulfilled()).isFalse();
        assertThat(status.getMessage()).isEqualTo("actual: 0 (Long), expected: 0 (Integer)");
    }
}
