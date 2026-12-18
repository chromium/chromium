// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.ui;

import com.google.errorprone.annotations.CheckReturnValue;

import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.ConditionStatusWithResult;
import org.chromium.base.test.transit.ConditionWithResult;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.ui.base.WindowAndroid;

import java.util.Objects;
import java.util.function.Supplier;

/**
 * Condition waiting for a {@link ChromeActivity}'s {@link BottomSheetController} to settle in one
 * of the expected {@link SheetState}s (with {@link BottomSheetController#getTargetSheetState()}
 * equal to {@link SheetState#NONE}).
 */
@NullMarked
public class BottomSheetStateCondition extends ConditionWithResult<BottomSheetController> {
    private final Supplier<? extends @Nullable ChromeActivity> mActivitySupplier;
    private final @SheetState int[] mExpectedStates;

    private BottomSheetStateCondition(
            Supplier<? extends @Nullable ChromeActivity> activitySupplier,
            @SheetState int[] expectedStates) {
        super(/* isRunOnUiThread= */ true);
        mActivitySupplier = dependOnSupplier(activitySupplier, "Activity");
        mExpectedStates = expectedStates;
    }

    /**
     * Waits for the bottom sheet to settle in one of the expected visible states.
     *
     * <p>Prefer passing both {@link SheetState#HALF} and {@link SheetState#FULL} unless
     * specifically asserting {@link SheetState#PEEK} or {@link SheetState#FULL}, because sheets
     * with {@code WRAP_CONTENT} or short/desktop viewports promote {@link SheetState#HALF} to
     * {@link SheetState#FULL}.
     *
     * @param activitySupplier Supplier of the host {@link ChromeActivity}.
     * @param firstExpectedState First expected visible {@link SheetState} ({@link SheetState#PEEK},
     *     {@link SheetState#HALF}, or {@link SheetState#FULL}).
     * @param otherExpectedStates Additional expected visible {@link SheetState}s (no duplicates;
     *     use {@link #forHidden} for {@link SheetState#HIDDEN}).
     */
    @CheckReturnValue
    public static BottomSheetStateCondition forStates(
            Supplier<? extends @Nullable ChromeActivity> activitySupplier,
            @SheetState int firstExpectedState,
            @SheetState int... otherExpectedStates) {
        return new BottomSheetStateCondition(
                activitySupplier, validateVisibleStates(firstExpectedState, otherExpectedStates));
    }

    /**
     * Waits for the bottom sheet to settle in {@link SheetState#HIDDEN}, or treats it as fulfilled
     * if the {@link ChromeActivity} is finishing or destroyed, or its {@link WindowAndroid} is
     * destroyed.
     *
     * <p>Models {@link SheetState#HIDDEN} specifically (including suppressed sheets where {@link
     * BottomSheetController#getCurrentSheetContent()} is still non-null); {@link
     * BottomSheetFacility} exit additionally waits for {@code R.id.sheet_container} to disappear.
     *
     * <p>Awaits while {@code activitySupplier} returns {@code null} (matching {@link #forStates}).
     *
     * @param activitySupplier Supplier of the host {@link ChromeActivity}.
     */
    @CheckReturnValue
    public static Condition forHidden(
            Supplier<? extends @Nullable ChromeActivity> activitySupplier) {
        return new HiddenCondition(activitySupplier);
    }

    static @SheetState int[] validateVisibleStates(
            @SheetState int firstExpectedState, @SheetState int... otherExpectedStates) {
        Objects.requireNonNull(otherExpectedStates, "otherExpectedStates must not be null");
        @SheetState int[] states = new int[1 + otherExpectedStates.length];
        states[0] = firstExpectedState;
        System.arraycopy(otherExpectedStates, 0, states, 1, otherExpectedStates.length);
        for (int i = 0; i < states.length; i++) {
            @SheetState int state = states[i];
            if (state != SheetState.PEEK && state != SheetState.HALF && state != SheetState.FULL) {
                throw new IllegalArgumentException(
                        "Expected PEEK, HALF, or FULL (use BottomSheetStateCondition.forHidden()"
                                + " for HIDDEN), got "
                                + sheetStateToString(state));
            }
            for (int j = 0; j < i; j++) {
                if (states[j] == state) {
                    throw new IllegalArgumentException(
                            "Duplicate expected SheetState: " + sheetStateToString(state));
                }
            }
        }
        return states;
    }

    @Override
    protected ConditionStatusWithResult<BottomSheetController> resolveWithSuppliers() {
        // dependOnSupplier() guarantees a non-null Activity unless a custom non-monotonic supplier
        // returned null between checkDependentSuppliers() and here.
        ChromeActivity activity = mActivitySupplier.get();
        if (activity == null) {
            return awaiting("Activity is null").withoutResult();
        }
        if (activity.isFinishing() || activity.isDestroyed()) {
            return error("Activity is finishing or destroyed").withoutResult();
        }
        WindowAndroid windowAndroid = activity.getWindowAndroid();
        if (windowAndroid == null) {
            return awaiting("WindowAndroid is null").withoutResult();
        }
        if (windowAndroid.isDestroyed()) {
            return error("WindowAndroid is destroyed").withoutResult();
        }
        BottomSheetController controller = BottomSheetControllerProvider.from(windowAndroid);
        if (controller == null) {
            return awaiting("BottomSheetController is null").withoutResult();
        }

        @SheetState int currentState = controller.getSheetState();
        @SheetState int targetState = controller.getTargetSheetState();
        boolean settled = targetState == SheetState.NONE;
        boolean matches = settled && isExpectedState(currentState);
        String status = formatSheetStatus(controller, currentState, targetState);
        return matches
                ? fulfilled(status).withResult(controller)
                : notFulfilled(status).withoutResult();
    }

    @Override
    public String buildDescription() {
        return "Bottom sheet is settled in " + formatExpectedStates(mExpectedStates);
    }

    private boolean isExpectedState(@SheetState int state) {
        for (@SheetState int expected : mExpectedStates) {
            if (state == expected) return true;
        }
        return false;
    }

    private static String formatSheetStatus(
            BottomSheetController controller,
            @SheetState int currentState,
            @SheetState int targetState) {
        return String.format(
                "state=%s, target=%s, content=%s",
                sheetStateToString(currentState),
                sheetStateToString(targetState),
                controller.getCurrentSheetContent() == null ? "null" : "present");
    }

    private static String formatExpectedStates(@SheetState int[] expectedStates) {
        if (expectedStates.length == 1) {
            return sheetStateToString(expectedStates[0]);
        }
        if (expectedStates.length == 2) {
            return sheetStateToString(expectedStates[0])
                    + " or "
                    + sheetStateToString(expectedStates[1]);
        }
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < expectedStates.length; i++) {
            if (i > 0) {
                sb.append(i == expectedStates.length - 1 ? ", or " : ", ");
            }
            sb.append(sheetStateToString(expectedStates[i]));
        }
        return sb.toString();
    }

    static String sheetStateToString(@SheetState int state) {
        return switch (state) {
            case SheetState.NONE -> "NONE";
            case SheetState.HIDDEN -> "HIDDEN";
            case SheetState.PEEK -> "PEEK";
            case SheetState.HALF -> "HALF";
            case SheetState.FULL -> "FULL";
            case SheetState.SCROLLING -> "SCROLLING";
            default -> "UNKNOWN(" + state + ")";
        };
    }

    private static class HiddenCondition extends Condition {
        private final Supplier<? extends @Nullable ChromeActivity> mActivitySupplier;

        private HiddenCondition(Supplier<? extends @Nullable ChromeActivity> activitySupplier) {
            super(/* isRunOnUiThread= */ true);
            mActivitySupplier = dependOnSupplier(activitySupplier, "Activity");
        }

        @Override
        protected ConditionStatus checkWithSuppliers() {
            ChromeActivity activity = mActivitySupplier.get();
            if (activity == null) {
                return awaiting("Activity is null");
            }
            if (activity.isFinishing() || activity.isDestroyed()) {
                return fulfilled("Activity is finishing or destroyed");
            }
            WindowAndroid windowAndroid = activity.getWindowAndroid();
            if (windowAndroid == null) {
                return awaiting("WindowAndroid is null");
            }
            if (windowAndroid.isDestroyed()) {
                return fulfilled("WindowAndroid is destroyed");
            }
            BottomSheetController controller = BottomSheetControllerProvider.from(windowAndroid);
            if (controller == null) {
                return awaiting("BottomSheetController is null");
            }

            @SheetState int currentState = controller.getSheetState();
            @SheetState int targetState = controller.getTargetSheetState();
            boolean settledHidden =
                    targetState == SheetState.NONE && currentState == SheetState.HIDDEN;
            return whether(
                    settledHidden, "%s", formatSheetStatus(controller, currentState, targetState));
        }

        @Override
        public String buildDescription() {
            return "Bottom sheet is settled in HIDDEN (or absent)";
        }
    }
}
