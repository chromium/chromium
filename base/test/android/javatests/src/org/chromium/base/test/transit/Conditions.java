// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static org.chromium.build.NullUtil.assumeNonNull;

import com.google.errorprone.annotations.CanIgnoreReturnValue;
import com.google.errorprone.annotations.CheckReturnValue;

import org.hamcrest.Matcher;
import org.hamcrest.StringDescription;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Objects;
import java.util.function.BooleanSupplier;
import java.util.function.Function;
import java.util.function.Predicate;
import java.util.function.Supplier;

/**
 * Concise factories for ad-hoc {@link Condition}s and standalone {@link #waitFor(Condition...)}
 * helpers.
 *
 * <p>All top-level factories create UI-thread Conditions; use {@link #onInstrumentationThread()}
 * when a check should run on the instrumentation thread.
 *
 * <p>Suppliers that are an {@link Element} or a {@link ConditionWithResult}, and all input
 * suppliers, are waited for: the Condition is blocked until they supply a non-null value.
 *
 * <pre>{@code
 * waitFor(
 *         equalsCondition("tab count", mTabModel::getCount, 2),
 *         matcherCondition("tab URL", () -> tab.getUrl().getSpec(), containsString("foo")),
 *         booleanCondition("app menu showing", handler::isAppMenuShowing));
 *
 * var dialog = notNullCondition("modal dialog", this::getCurrentModalDialog);
 * waitFor(dialog, equalsCondition("dialog title", dialog, m -> m.get(TITLE), expectedTitle));
 *
 * waitFor(onInstrumentationThread().booleanCondition("callback ran", mDone::get));
 * }</pre>
 */
@NullMarked
@CheckReturnValue
public class Conditions {
    private static final Factory UI_THREAD = new Factory(/* isRunOnUiThread= */ true);
    private static final Factory INSTRUMENTATION_THREAD = new Factory(/* isRunOnUiThread= */ false);

    private Conditions() {}

    /**
     * Returns a factory whose {@link Condition}s are checked on the instrumentation thread instead
     * of the UI thread.
     */
    public static Factory onInstrumentationThread() {
        return INSTRUMENTATION_THREAD;
    }

    /** Waits for all {@code conditions} to be fulfilled without running a trigger. */
    public static void waitFor(Condition... conditions) {
        assert conditions.length > 0 : "At least one Condition is required";
        Triggers.noopTo().waitFor(conditions);
    }

    /**
     * Same as {@link #waitFor(Condition...)} with a custom {@code timeoutMs} for the whole wait.
     */
    public static void waitFor(long timeoutMs, Condition... conditions) {
        assert conditions.length > 0 : "At least one Condition is required";
        Triggers.noopTo().withTimeout(timeoutMs).waitFor(conditions);
    }

    /**
     * Waits for {@code condition} to be fulfilled without running a trigger and returns its result.
     */
    @CanIgnoreReturnValue
    public static <T> T waitFor(ConditionWithResult<T> condition) {
        Triggers.noopTo().waitFor(condition);
        return condition.getFromPast();
    }

    /** Creates a Condition fulfilled when {@code actualSupplier} equals {@code expected}. */
    public static <T extends @Nullable Object> Condition equalsCondition(
            String subject, Supplier<? extends T> actualSupplier, @Nullable T expected) {
        return UI_THREAD.equalsCondition(subject, actualSupplier, expected);
    }

    /**
     * Creates a Condition fulfilled when {@code valueFunction} applied to {@code inputSupplier}'s
     * value equals {@code expected}.
     */
    public static <InputT, T extends @Nullable Object> Condition equalsCondition(
            String subject,
            Supplier<? extends @Nullable InputT> inputSupplier,
            Function<? super InputT, ? extends T> valueFunction,
            @Nullable T expected) {
        return UI_THREAD.equalsCondition(subject, inputSupplier, valueFunction, expected);
    }

    /** Creates a Condition fulfilled when {@code check} returns true. */
    public static Condition booleanCondition(String subject, BooleanSupplier check) {
        return UI_THREAD.booleanCondition(subject, check);
    }

    /**
     * Creates a Condition fulfilled when {@code check} returns true for {@code inputSupplier}'s
     * value.
     */
    public static <InputT> Condition booleanCondition(
            String subject,
            Supplier<? extends @Nullable InputT> inputSupplier,
            Predicate<? super InputT> check) {
        return UI_THREAD.booleanCondition(subject, inputSupplier, check);
    }

    /**
     * Creates a {@link ConditionWithResult} fulfilled when {@code supplier} returns a non-null
     * value, supplying that value for dependent Conditions.
     */
    public static <T> ConditionWithResult<T> notNullCondition(
            String subject, Supplier<? extends @Nullable T> supplier) {
        return UI_THREAD.notNullCondition(subject, supplier);
    }

    /**
     * Creates a {@link ConditionWithResult} fulfilled when {@code extractor} applied to {@code
     * inputSupplier}'s value returns a non-null value.
     */
    public static <InputT, T> ConditionWithResult<T> notNullCondition(
            String subject,
            Supplier<? extends @Nullable InputT> inputSupplier,
            Function<? super InputT, ? extends @Nullable T> extractor) {
        return UI_THREAD.notNullCondition(subject, inputSupplier, extractor);
    }

    /**
     * Creates a Condition fulfilled when {@code actualSupplier}'s value matches {@code matcher}.
     */
    public static <T> Condition matcherCondition(
            String subject,
            Supplier<? extends @Nullable T> actualSupplier,
            Matcher<? super T> matcher) {
        return UI_THREAD.matcherCondition(subject, actualSupplier, matcher);
    }

    /**
     * Creates a Condition fulfilled when {@code valueFunction} applied to {@code inputSupplier}'s
     * value matches {@code matcher}.
     */
    public static <InputT, T> Condition matcherCondition(
            String subject,
            Supplier<? extends @Nullable InputT> inputSupplier,
            Function<? super InputT, ? extends @Nullable T> valueFunction,
            Matcher<? super T> matcher) {
        return UI_THREAD.matcherCondition(subject, inputSupplier, valueFunction, matcher);
    }

    /** Factory creating {@link Condition}s checked on a fixed thread. */
    @CheckReturnValue
    public static final class Factory {
        private final boolean mIsRunOnUiThread;

        private Factory(boolean isRunOnUiThread) {
            mIsRunOnUiThread = isRunOnUiThread;
        }

        /** See {@link Conditions#equalsCondition(String, Supplier, Object)}. */
        public <T extends @Nullable Object> Condition equalsCondition(
                String subject, Supplier<? extends T> actualSupplier, @Nullable T expected) {
            return new FactoryCondition<T>(
                    mIsRunOnUiThread,
                    subject + " is " + formatValue(expected),
                    actualSupplier,
                    isProducer(actualSupplier),
                    actual -> equalsStatus(actual, expected));
        }

        /** See {@link Conditions#equalsCondition(String, Supplier, Function, Object)}. */
        public <InputT, T extends @Nullable Object> Condition equalsCondition(
                String subject,
                Supplier<? extends @Nullable InputT> inputSupplier,
                Function<? super InputT, ? extends T> valueFunction,
                @Nullable T expected) {
            return new FactoryCondition<InputT>(
                    mIsRunOnUiThread,
                    subject + " is " + formatValue(expected),
                    inputSupplier,
                    /* requireInput= */ true,
                    input -> equalsStatus(valueFunction.apply(assumeNonNull(input)), expected));
        }

        /** See {@link Conditions#booleanCondition(String, BooleanSupplier)}. */
        public Condition booleanCondition(String subject, BooleanSupplier check) {
            return new FactoryCondition<@Nullable Void>(
                    mIsRunOnUiThread,
                    subject,
                    () -> null,
                    /* requireInput= */ false,
                    unused -> Condition.whether(check.getAsBoolean()));
        }

        /** See {@link Conditions#booleanCondition(String, Supplier, Predicate)}. */
        public <InputT> Condition booleanCondition(
                String subject,
                Supplier<? extends @Nullable InputT> inputSupplier,
                Predicate<? super InputT> check) {
            return new FactoryCondition<InputT>(
                    mIsRunOnUiThread,
                    subject,
                    inputSupplier,
                    /* requireInput= */ true,
                    input -> Condition.whether(check.test(assumeNonNull(input))));
        }

        /** See {@link Conditions#notNullCondition(String, Supplier)}. */
        public <T> ConditionWithResult<T> notNullCondition(
                String subject, Supplier<? extends @Nullable T> supplier) {
            return new NotNullCondition<T, T>(
                    mIsRunOnUiThread, subject, supplier, isProducer(supplier), value -> value);
        }

        /** See {@link Conditions#notNullCondition(String, Supplier, Function)}. */
        public <InputT, T> ConditionWithResult<T> notNullCondition(
                String subject,
                Supplier<? extends @Nullable InputT> inputSupplier,
                Function<? super InputT, ? extends @Nullable T> extractor) {
            return new NotNullCondition<InputT, T>(
                    mIsRunOnUiThread,
                    subject,
                    inputSupplier,
                    /* requireInput= */ true,
                    input -> extractor.apply(assumeNonNull(input)));
        }

        /** See {@link Conditions#matcherCondition(String, Supplier, Matcher)}. */
        public <T> Condition matcherCondition(
                String subject,
                Supplier<? extends @Nullable T> actualSupplier,
                Matcher<? super T> matcher) {
            return new FactoryCondition<T>(
                    mIsRunOnUiThread,
                    subject + " matches " + StringDescription.toString(matcher),
                    actualSupplier,
                    isProducer(actualSupplier),
                    actual -> matcherStatus(matcher, actual));
        }

        /** See {@link Conditions#matcherCondition(String, Supplier, Function, Matcher)}. */
        public <InputT, T> Condition matcherCondition(
                String subject,
                Supplier<? extends @Nullable InputT> inputSupplier,
                Function<? super InputT, ? extends @Nullable T> valueFunction,
                Matcher<? super T> matcher) {
            return new FactoryCondition<InputT>(
                    mIsRunOnUiThread,
                    subject + " matches " + StringDescription.toString(matcher),
                    inputSupplier,
                    /* requireInput= */ true,
                    input -> matcherStatus(matcher, valueFunction.apply(assumeNonNull(input))));
        }
    }

    /** Whether {@code supplier}'s value comes from another Condition, so it should be awaited. */
    private static boolean isProducer(Supplier<?> supplier) {
        return supplier instanceof Element || supplier instanceof ConditionWithResult;
    }

    private static String formatValue(@Nullable Object value) {
        if (value instanceof String) {
            return "\"" + value + "\"";
        }
        return String.valueOf(value);
    }

    private static ConditionStatus equalsStatus(
            @Nullable Object actual, @Nullable Object expected) {
        if (Objects.equals(actual, expected)) {
            return Condition.fulfilled("actual: %s", formatValue(actual));
        }
        if (actual != null
                && expected != null
                && String.valueOf(actual).equals(String.valueOf(expected))) {
            // Same text but different types, e.g. Long 0 vs Integer 0.
            return Condition.notFulfilled(
                    "actual: %s (%s), expected: %s (%s)",
                    actual,
                    actual.getClass().getSimpleName(),
                    expected,
                    expected.getClass().getSimpleName());
        }
        return Condition.notFulfilled("actual: %s", formatValue(actual));
    }

    private static ConditionStatus matcherStatus(Matcher<?> matcher, @Nullable Object actual) {
        if (matcher.matches(actual)) {
            return Condition.fulfilled("actual: %s", formatValue(actual));
        }
        StringDescription description = new StringDescription();
        matcher.describeMismatch(actual, description);
        String mismatch = description.toString();
        return Condition.notFulfilled(
                mismatch.isEmpty() ? "actual: " + formatValue(actual) : mismatch);
    }

    /**
     * Condition that reads its input once per check and, if the input is required, is blocked until
     * the input is non-null.
     */
    private static final class FactoryCondition<InputT extends @Nullable Object> extends Condition {
        private final String mDescription;
        private final Supplier<? extends @Nullable InputT> mInputSupplier;
        private final boolean mRequireInput;
        private final Function<@Nullable InputT, ConditionStatus> mCheck;

        private FactoryCondition(
                boolean isRunOnUiThread,
                String description,
                Supplier<? extends @Nullable InputT> inputSupplier,
                boolean requireInput,
                Function<@Nullable InputT, ConditionStatus> check) {
            super(isRunOnUiThread);
            mDescription = description;
            mInputSupplier = inputSupplier;
            mRequireInput = requireInput;
            mCheck = check;
            if (requireInput) {
                dependOnSupplier(inputSupplier, "Input");
            }
        }

        @Override
        protected ConditionStatus checkWithSuppliers() {
            @Nullable InputT input = mInputSupplier.get();
            if (input == null && mRequireInput) {
                // The input went back to null after checkDependentSuppliers() read it.
                return awaiting("waiting for suppliers of: Input");
            }
            return mCheck.apply(input);
        }

        @Override
        public String buildDescription() {
            return mDescription;
        }
    }

    /** {@link FactoryCondition} that supplies the non-null value it waited for. */
    private static final class NotNullCondition<InputT extends @Nullable Object, T>
            extends ConditionWithResult<T> {
        private final String mSubject;
        private final Supplier<? extends @Nullable InputT> mInputSupplier;
        private final boolean mRequireInput;
        private final Function<@Nullable InputT, ? extends @Nullable T> mExtractor;

        private NotNullCondition(
                boolean isRunOnUiThread,
                String subject,
                Supplier<? extends @Nullable InputT> inputSupplier,
                boolean requireInput,
                Function<@Nullable InputT, ? extends @Nullable T> extractor) {
            super(isRunOnUiThread);
            mSubject = subject;
            mInputSupplier = inputSupplier;
            mRequireInput = requireInput;
            mExtractor = extractor;
            if (requireInput) {
                dependOnSupplier(inputSupplier, "Input");
            }
        }

        @Override
        protected ConditionStatusWithResult<T> resolveWithSuppliers() {
            @Nullable InputT input = mInputSupplier.get();
            if (input == null && mRequireInput) {
                return awaiting("waiting for suppliers of: Input").withoutResult();
            }
            @Nullable T value = mExtractor.apply(input);
            if (value != null) {
                return fulfilled().withResult(value);
            }
            return notFulfilled().withoutResult();
        }

        @Override
        public String buildDescription() {
            return mSubject + " is not null";
        }
    }
}
