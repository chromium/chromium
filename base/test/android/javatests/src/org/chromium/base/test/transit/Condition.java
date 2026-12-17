// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.util.ArrayMap;

import androidx.annotation.CallSuper;
import androidx.annotation.VisibleForTesting;

import com.google.errorprone.annotations.FormatMethod;

import org.chromium.base.test.transit.ConditionStatus.Status;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Map;
import java.util.Objects;
import java.util.function.Function;
import java.util.function.Supplier;

/**
 * A condition that needs to be fulfilled for a state transition to be considered done.
 *
 * <p>{@link ConditionWaiter} waits for multiple Conditions to be fulfilled.
 */
@NullMarked
public abstract class Condition {
    private @MonotonicNonNull String mDescription;

    private final boolean mIsRunOnUiThread;
    private @MonotonicNonNull ArrayMap<String, Supplier<?>> mDependentSuppliers;
    private @Nullable Integer mTimeoutMs;

    @VisibleForTesting boolean mHasStartedMonitoringForTesting;
    @VisibleForTesting boolean mHasStoppedMonitoringForTesting;
    protected @Nullable ConditionalState mOwnerState;
    protected @Nullable Transition mOwnerTransition;

    /**
     * @param isRunOnUiThread true if the Condition should be checked on the UI Thread, false if it
     *     should be checked on the Instrumentation Thread. Other hooks such as {@link
     *     #onStartMonitoring()} are always run on the Instrumentation Thread.
     */
    public Condition(boolean isRunOnUiThread) {
        mIsRunOnUiThread = isRunOnUiThread;
    }

    /**
     * Set a custom timeout for this Condition.
     *
     * @param timeoutMs 0 for expect fulfilled from outset, >0 for custom timeout.
     * @return this Condition for chaining.
     */
    public Condition withTimeout(@Nullable Integer timeoutMs) {
        mTimeoutMs = timeoutMs;
        return this;
    }

    /**
     * @return the custom timeout for this Condition, or null if default should be used.
     */
    public @Nullable Integer getTimeoutMs() {
        return mTimeoutMs;
    }

    void bindToState(ConditionalState owner) {
        assert mOwnerState == null
                : String.format(
                        "Condition already bound to %s, cannot bind to %s", mOwnerState, owner);
        assert mOwnerTransition == null
                : String.format(
                        "Condition already bound to %s, cannot bind to %s",
                        mOwnerTransition, owner);
        mOwnerState = owner;
    }

    void bindToTransition(Transition transition) {
        assert mOwnerState == null
                : String.format(
                        "Condition already bound to %s, cannot bind to %s",
                        mOwnerState, transition);
        assert mOwnerTransition == null
                : String.format(
                        "Condition already bound to %s, cannot bind to %s",
                        mOwnerTransition, transition);
        mOwnerTransition = transition;
    }

    void assertIsBound() {
        assert mOwnerTransition != null || mOwnerState != null
                : String.format("Condition \"%s\" is not bound.", getDescription());
    }

    /**
     * Should check the condition, report its status (if useful) and return whether it is fulfilled.
     *
     * <p>Depending on #shouldRunOnUiThread(), called on the UI or the instrumentation thread.
     *
     * @return {@link ConditionStatus} stating whether the condition has been fulfilled and
     *     optionally more details about its state.
     */
    protected abstract ConditionStatus checkWithSuppliers() throws Exception;

    /**
     * @return a short description to be printed as part of a list of conditions. Use {@link
     *     #getDescription()} to get a description as it caches the description until {@link
     *     #rebuildDescription()} invalidates it.
     */
    public abstract String buildDescription();

    /** Override if Condition should not be run in preCheck(). */
    public boolean shouldRunInPreCheck() {
        return true;
    }

    /**
     * Hook run right before the condition starts being checked. Used, for example, to get initial
     * callback counts and install observers.
     */
    @CallSuper
    public void onStartMonitoring() {
        assert !mHasStartedMonitoringForTesting
                : getDescription() + ": onStartMonitoring should only be called once";
        mHasStartedMonitoringForTesting = true;
    }

    /**
     * Hook run right after the condition stops being checked. Used, for example, to uninstall
     * observers.
     */
    @CallSuper
    public void onStopMonitoring() {
        assert mHasStartedMonitoringForTesting
                : getDescription()
                        + ": onStartMonitoring was not called before onStopMonitoring (did you"
                        + " forget to call super.onStartMonitoring()?)";
        assert !mHasStoppedMonitoringForTesting
                : getDescription() + ": onStopMonitoring should only be called once";
        mHasStoppedMonitoringForTesting = true;
    }

    /**
     * @return a short description to be printed as part of a list of conditions.
     */
    public String getDescription() {
        if (mDescription == null) {
            rebuildDescription();
        }
        return mDescription;
    }

    /**
     * Invalidates last description; the next time {@link #getDescription()}, it will get a new one
     * from {@link #buildDescription()}.
     */
    @EnsuresNonNull("mDescription")
    protected void rebuildDescription() {
        mDescription = buildDescription();
        assert mDescription != null
                : this.getClass().getCanonicalName() + "#buildDescription() should not return null";
    }

    /**
     * @return true if the check is intended to be run on the UI Thread, false if it should be run
     *     on the instrumentation thread.
     */
    public boolean isRunOnUiThread() {
        return mIsRunOnUiThread;
    }

    /**
     * Declare a Supplier this Condition's check() depends on.
     *
     * <p>Call this from the constructor to delay check() to be called until |supplier| supplies a
     * value.
     */
    protected <T extends Supplier<?>> T dependOnSupplier(T supplier, String inputName) {
        if (mDependentSuppliers == null) {
            mDependentSuppliers = new ArrayMap<>();
        }
        mDependentSuppliers.put(inputName, supplier);
        return supplier;
    }

    /**
     * The method called to actually check the Condition, including checking dependencies of
     * check().
     */
    public final ConditionStatus check() throws Exception {
        onBeforeCheck();

        // If any Supplier is missing a value, the Condition can't be checked yet.
        ConditionStatus status = checkDependentSuppliers();
        if (status != null) {
            return status;
        }

        // Call the subclass' checkWithSuppliers().
        return checkWithSuppliers();
    }

    /** Hook called at the start of {@link #check()}, before dependent suppliers are evaluated. */
    void onBeforeCheck() {}

    private @Nullable ConditionStatus checkDependentSuppliers() {
        if (mDependentSuppliers == null) {
            return null;
        }

        StringBuilder suppliersMissing = null;
        Map<String, Supplier<?>> blockingSuppliers = null;
        for (var kv : mDependentSuppliers.entrySet()) {
            Supplier<?> supplier = kv.getValue();
            var value = supplier.get();
            if (value == null) {
                if (suppliersMissing == null) {
                    suppliersMissing = new StringBuilder("waiting for suppliers of: ");
                } else {
                    suppliersMissing.append(", ");
                }
                if (blockingSuppliers == null) {
                    blockingSuppliers = new ArrayMap<>();
                }
                String inputName = kv.getKey();
                suppliersMissing.append(inputName);
                blockingSuppliers.put(inputName, supplier);
            }
        }

        if (suppliersMissing != null) {
            assumeNonNull(blockingSuppliers);
            ConditionStatus status = awaiting(suppliersMissing.toString());
            status.setBlockingSuppliers(blockingSuppliers);
            return status;
        }

        return null;
    }

    /** {@link #checkWithSuppliers()} should return this when a Condition is fulfilled. */
    public static ConditionStatus fulfilled() {
        return fulfilled(/* message= */ null);
    }

    /** {@link #fulfilled()} with more details to be logged as a short message. */
    public static ConditionStatus fulfilled(@Nullable String message) {
        return new ConditionStatus(Status.FULFILLED, message);
    }

    /** {@link #fulfilled()} with more details to be logged as a short message. */
    @FormatMethod
    public static ConditionStatus fulfilled(String message, Object... args) {
        return new ConditionStatus(Status.FULFILLED, String.format(message, args));
    }

    /** {@link #checkWithSuppliers()} should return this when a Condition is not fulfilled. */
    public static ConditionStatus notFulfilled() {
        return notFulfilled(/* message= */ null);
    }

    /** {@link #notFulfilled()} with more details to be logged as a short message. */
    public static ConditionStatus notFulfilled(@Nullable String message) {
        return new ConditionStatus(Status.NOT_FULFILLED, message);
    }

    /** {@link #notFulfilled()} with more details to be logged as a short message. */
    @FormatMethod
    public static ConditionStatus notFulfilled(String message, Object... args) {
        return new ConditionStatus(Status.NOT_FULFILLED, String.format(message, args));
    }

    /**
     * {@link #checkWithSuppliers()} should return this when an error happens while checking a
     * Condition.
     *
     * <p>A short message is required.
     *
     * <p>Throwing an error in check() has the same effect.
     */
    public static ConditionStatus error(@Nullable String message) {
        return new ConditionStatus(Status.ERROR, message);
    }

    /** {@link #error(String)} with format parameters. */
    @FormatMethod
    public static ConditionStatus error(String message, Object... args) {
        return new ConditionStatus(Status.ERROR, String.format(message, args));
    }

    /** {@link #checkWithSuppliers()} should return this as a convenience method. */
    public static ConditionStatus whether(boolean isFulfilled) {
        return isFulfilled ? fulfilled() : notFulfilled();
    }

    /** {@link #whether(boolean)} with more details to be logged as a short message. */
    public static ConditionStatus whether(boolean isFulfilled, @Nullable String message) {
        return isFulfilled ? fulfilled(message) : notFulfilled(message);
    }

    /** {@link #whether(boolean)} with more details to be logged as a short message. */
    @FormatMethod
    public static ConditionStatus whether(boolean isFulfilled, String message, Object... args) {
        return whether(isFulfilled, String.format(message, args));
    }

    /** {@link #checkWithSuppliers()} should return this as a convenience method to compare ints. */
    public static ConditionStatus whetherEquals(
            int expected, int actual, Function<Integer, String> nameConversion) {
        return whether(
                expected == actual,
                "Expected: %s; Actual: %s",
                nameConversion.apply(expected),
                nameConversion.apply(actual));
    }

    /** {@link #checkWithSuppliers()} should return this as a convenience method to compare ints. */
    public static ConditionStatus whetherEquals(int expected, int actual) {
        return whether(expected == actual, "Expected: %d; Actual: %d", expected, actual);
    }

    /**
     * {@link #checkWithSuppliers()} should return this as a convenience method to compare Objects
     * (including Strings).
     */
    public static ConditionStatus whetherEquals(Object expected, Object actual) {
        return whether(
                Objects.equals(expected, actual),
                "Expected: \"%s\"; Actual: \"%s\"",
                expected,
                actual);
    }

    /**
     * {@link #checkWithSuppliers()} should return this when it does not have information to check
     * the Condition yet.
     *
     * <p>It is considered not fulfilled for most purposes. The exception is that if the Condition
     * is used as a gate Condition, the gated Condition will not be checked, considered FULFILLED,
     * or considered NOT_FULFILLED until the gate resolves to FULFILLED or NOT_FULFILLED.
     *
     * @param message A short message stating what is being awaited for
     */
    public static ConditionStatus awaiting(@Nullable String message) {
        return new ConditionStatus(Status.AWAITING, message);
    }

    /** {@link #awaiting(String)} with format parameters. */
    @FormatMethod
    public static ConditionStatus awaiting(String message, Object... args) {
        return new ConditionStatus(Status.AWAITING, String.format(message, args));
    }

    /** {@link #checkWithSuppliers()} can return this as a convenience method. */
    public static ConditionStatus fulfilledOrAwaiting(
            boolean isFulfilled, @Nullable String message) {
        return isFulfilled ? fulfilled(message) : awaiting(message);
    }

    /**
     * {@link #fulfilledOrAwaiting(boolean, String)} with more details to be logged as a short
     * message.
     */
    @FormatMethod
    public static ConditionStatus fulfilledOrAwaiting(
            boolean isFulfilled, String message, Object... args) {
        return fulfilledOrAwaiting(isFulfilled, String.format(message, args));
    }
}
