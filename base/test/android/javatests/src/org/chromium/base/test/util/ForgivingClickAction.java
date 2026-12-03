// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.util;

import static org.hamcrest.CoreMatchers.instanceOf;
import static org.hamcrest.Matchers.allOf;

import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.webkit.WebView;

import androidx.annotation.Nullable;
import androidx.test.espresso.AppNotIdleException;
import androidx.test.espresso.InjectEventSecurityException;
import androidx.test.espresso.PerformException;
import androidx.test.espresso.UiController;
import androidx.test.espresso.ViewAction;
import androidx.test.espresso.action.CoordinatesProvider;
import androidx.test.espresso.action.GeneralLocation;
import androidx.test.espresso.action.MotionEvents;
import androidx.test.espresso.action.PrecisionDescriber;
import androidx.test.espresso.action.Press;
import androidx.test.espresso.action.Tap;
import androidx.test.espresso.action.Tapper;
import androidx.test.espresso.util.HumanReadables;

import org.hamcrest.Matcher;

import org.chromium.base.Log;

import java.util.List;
import java.util.Locale;

/**
 * A ViewAction to click a View, regardless of how much of it is displayed.
 *
 * <p>Based on GeneralClickAction, cannot extend to remove displayed% constraint since it's final.
 */
public class ForgivingClickAction implements ViewAction {
    private static final String TAG = "ForgivingClickAction";
    private static final String MOTION_EVENTS_CLASS = "androidx.test.espresso.action.MotionEvents";

    // Dispatches ACTION_DOWN and ACTION_UP in one sequence with a 1ms delta so slow frames cannot
    // delay ACTION_UP past ViewConfiguration#getLongPressTimeout(), while avoiding Tap.SINGLE's
    // ~200ms settle waits. Used when animations are disabled; perform() falls back to Tap.SINGLE
    // when animations are enabled.
    private static final Tapper ATOMIC_SINGLE_TAP =
            new Tapper() {
                @Override
                public Status sendTap(
                        UiController uiController, float[] coordinates, float[] precision) {
                    return sendTap(
                            uiController,
                            coordinates,
                            precision,
                            InputDevice.SOURCE_UNKNOWN,
                            MotionEvent.BUTTON_PRIMARY);
                }

                @Override
                public Status sendTap(
                        UiController uiController,
                        float[] coordinates,
                        float[] precision,
                        int inputDevice,
                        int buttonState) {
                    MotionEvent downEvent =
                            MotionEvents.obtainDownEvent(
                                    coordinates, precision, inputDevice, buttonState);
                    MotionEvent upEvent =
                            MotionEvents.obtainUpEvent(
                                    downEvent, downEvent.getDownTime() + 1, coordinates);
                    boolean injected = false;
                    try {
                        boolean success =
                                uiController.injectMotionEventSequence(List.of(downEvent, upEvent));
                        injected = true;
                        if (!success) {
                            MotionEvents.sendCancel(uiController, downEvent);
                            return Status.FAILURE;
                        }
                    } catch (AppNotIdleException e) {
                        if (!injected) {
                            injected = isPostInjectionMainLooperIdle(e);
                        }
                        throw e;
                    } catch (InjectEventSecurityException e) {
                        injected = true;
                        throw new RuntimeException(e);
                    } finally {
                        // Only recycle if injection is known to have finished; otherwise
                        // UiController's keyEventExecutor may still be injecting the events on a
                        // background thread.
                        if (injected) {
                            downEvent.recycle();
                            upEvent.recycle();
                        }
                    }
                    return Status.SUCCESS;
                }

                @Override
                public String toString() {
                    return "ATOMIC_SINGLE_TAP";
                }
            };

    private final CoordinatesProvider mCoordinatesProvider;
    private final Tapper mTapper;
    private final PrecisionDescriber mPrecisionDescriber;
    private final int mInputDevice;
    private final int mButtonState;
    @Nullable private final ViewAction mRollbackAction;

    /**
     * Returns a click action that uses an atomic {@code ACTION_DOWN}/{@code ACTION_UP} sequence
     * when animations are disabled (avoiding spurious long-presses and {@link Tap#SINGLE}'s settle
     * waits) and falls back to {@link Tap#SINGLE} when animations are enabled.
     */
    public static ForgivingClickAction forgivingClick() {
        return forgivingClick(/* rollbackAction= */ null);
    }

    /**
     * Returns a click action, falling back to {@link Tap#SINGLE} when {@code rollbackAction} is
     * non-null or when animations are enabled.
     */
    public static ForgivingClickAction forgivingClick(@Nullable ViewAction rollbackAction) {
        return new ForgivingClickAction(
                // ATOMIC_SINGLE_TAP cannot return Status.WARNING, so use Tap.SINGLE when a
                // rollback action is provided.
                rollbackAction != null ? Tap.SINGLE : ATOMIC_SINGLE_TAP,
                GeneralLocation.VISIBLE_CENTER,
                Press.FINGER,
                InputDevice.SOURCE_UNKNOWN,
                MotionEvent.BUTTON_PRIMARY,
                rollbackAction);
    }

    public static ForgivingClickAction forgivingLongClick() {
        return new ForgivingClickAction(
                Tap.LONG,
                GeneralLocation.VISIBLE_CENTER,
                Press.FINGER,
                InputDevice.SOURCE_UNKNOWN,
                MotionEvent.BUTTON_PRIMARY);
    }

    public ForgivingClickAction(
            Tapper tapper,
            CoordinatesProvider coordinatesProvider,
            PrecisionDescriber precisionDescriber,
            int inputDevice,
            int buttonState) {
        this(tapper, coordinatesProvider, precisionDescriber, inputDevice, buttonState, null);
    }

    public ForgivingClickAction(
            Tapper tapper,
            CoordinatesProvider coordinatesProvider,
            PrecisionDescriber precisionDescriber,
            int inputDevice,
            int buttonState,
            @Nullable ViewAction rollbackAction) {
        this.mCoordinatesProvider = coordinatesProvider;
        this.mTapper = tapper;
        this.mPrecisionDescriber = precisionDescriber;
        this.mInputDevice = inputDevice;
        this.mButtonState = buttonState;
        this.mRollbackAction = rollbackAction;
    }

    @Override
    public String getDescription() {
        if (isSingleTap()) {
            return "click";
        } else if (mTapper == Tap.LONG) {
            return "long click";
        } else {
            return mTapper.toString().toLowerCase() + " click";
        }
    }

    @Override
    public Matcher<View> getConstraints() {
        Matcher<View> standardConstraint = instanceOf(View.class);
        if (mRollbackAction != null) {
            return allOf(standardConstraint, mRollbackAction.getConstraints());
        }
        return standardConstraint;
    }

    @Override
    public void perform(UiController uiController, View view) {
        float[] coordinates = mCoordinatesProvider.calculateCoordinates(view);
        float[] precision = mPrecisionDescriber.describePrecision();

        Tapper tapper =
                mTapper == ATOMIC_SINGLE_TAP && TestAnimations.isEnabled() ? Tap.SINGLE : mTapper;
        Tapper.Status status = Tapper.Status.FAILURE;
        int loopCount = 0;
        while (status != Tapper.Status.SUCCESS && loopCount < 3) {
            try {
                status =
                        tapper.sendTap(
                                uiController, coordinates, precision, mInputDevice, mButtonState);
                Log.d(
                        TAG,
                        "perform: "
                                + String.format(
                                        Locale.ROOT,
                                        "%s - At Coordinates: %d, %d and precision: %d, %d",
                                        this.getDescription(),
                                        (int) coordinates[0],
                                        (int) coordinates[1],
                                        (int) precision[0],
                                        (int) precision[1]));
            } catch (RuntimeException re) {
                if (isAppNotIdleExceptionAfterEventsSent(re)) {
                    Log.w(
                            TAG,
                            "Main looper never went idle after "
                                    + getDescription()
                                    + "; the tap was already delivered, so treating it as"
                                    + " successful and letting the caller's own conditions decide"
                                    + " whether the UI reacted.",
                            re);
                    status = Tapper.Status.SUCCESS;
                    break;
                }
                throw new PerformException.Builder()
                        .withActionDescription(
                                String.format(
                                        Locale.ROOT,
                                        "%s - At Coordinates: %d, %d and precision: %d, %d",
                                        this.getDescription(),
                                        (int) coordinates[0],
                                        (int) coordinates[1],
                                        (int) precision[0],
                                        (int) precision[1]))
                        .withViewDescription(HumanReadables.describe(view))
                        .withCause(re)
                        .build();
            }

            int duration = ViewConfiguration.getPressedStateDuration();
            // ensures that all work enqueued to process the tap has been run.
            if (duration > 0) {
                loopMainThreadForAtLeastForgivingly(uiController, duration);
            }

            if (status == Tapper.Status.WARNING) {
                if (mRollbackAction != null) {
                    mRollbackAction.perform(uiController, view);
                } else {
                    break;
                }
            }
            loopCount++;
        }

        if (status == Tapper.Status.FAILURE) {
            throw new PerformException.Builder()
                    .withActionDescription(this.getDescription())
                    .withViewDescription(HumanReadables.describe(view))
                    .withCause(
                            new RuntimeException(
                                    String.format(
                                            Locale.ROOT,
                                            "Couldn't click at: %s,%s precision: %s, %s . Tapper:"
                                                + " %s coordinate provider: %s precision describer:"
                                                + " %s. Tried %d times. With Rollback? %b",
                                            coordinates[0],
                                            coordinates[1],
                                            precision[0],
                                            precision[1],
                                            tapper,
                                            mCoordinatesProvider,
                                            mPrecisionDescriber,
                                            loopCount,
                                            mRollbackAction != null)))
                    .build();
        }

        if (isSingleTap() && view instanceof WebView) {
            // WebViews will not process click events until double tap
            // timeout. Not the best place for this - but good for now.
            loopMainThreadForAtLeastForgivingly(
                    uiController, ViewConfiguration.getDoubleTapTimeout());
        }
    }

    private boolean isSingleTap() {
        return mTapper == ATOMIC_SINGLE_TAP || mTapper == Tap.SINGLE;
    }

    /**
     * Waits for at least {@code duration} ms, tolerating the main looper never going idle.
     *
     * <p>{@link UiController#loopMainThreadForAtLeast(long)} ends with loopMainThreadUntilIdle(),
     * so it throws {@link AppNotIdleException} under a continuously animating UI. The tap has
     * already been delivered by the time this is called, so settling is best-effort.
     */
    private static void loopMainThreadForAtLeastForgivingly(
            UiController uiController, int duration) {
        try {
            uiController.loopMainThreadForAtLeast(duration);
        } catch (AppNotIdleException e) {
            Log.w(TAG, "Main looper did not settle after the tap; continuing anyway.", e);
        }
    }

    /**
     * Returns whether {@code t} is an {@link AppNotIdleException} raised after the tap's UP event
     * was already injected.
     *
     * <p>Espresso's UiControllerImpl#injectMotionEvent() and injectMotionEventSequence() submit the
     * injection task and call loopUntil(MOTION_INJECTION_HAS_COMPLETED). Once the event(s) are
     * injected and signaled, Interrogator only checks whether conditions are met when the queue is
     * empty or the head message is due more than 15ms out (taskDueLong); while a sync barrier is up
     * or the head message is due within 15ms (taskDueSoon, e.g. 60Hz frame callbacks every 16.6ms),
     * it keeps looping and eventually fails with MAIN_LOOPER_HAS_IDLED. An AppNotIdleException for
     * MAIN_LOOPER_HAS_IDLED without MOTION_INJECTION_HAS_COMPLETED raised underneath {@link
     * MotionEvents#sendUp} or {@code ATOMIC_SINGLE_TAP}'s {@code injectMotionEventSequence()} call
     * therefore means the whole DOWN/UP pair was delivered and only the post-injection quiescence
     * check failed. Callers verify the resulting UI state themselves (Public Transit does so via
     * its arrival Conditions), so the tap can be reported as successful.
     *
     * <p>Exceptions raised before the UP event are not forgiven: the gesture would be left open,
     * with no UP or CANCEL, free to decay into a spurious long press.
     */
    private boolean isAppNotIdleExceptionAfterEventsSent(Throwable t) {
        // Walking the cause chain is defensive; no Espresso path currently wraps
        // AppNotIdleException, but nothing guarantees that stays true.
        while (t != null) {
            if (t instanceof AppNotIdleException e) {
                return isPostInjectionMainLooperIdle(e) && isRaisedAfterUpEvent(e);
            }
            t = t.getCause();
        }
        return false;
    }

    private static boolean isPostInjectionMainLooperIdle(AppNotIdleException e) {
        String message = e.getMessage();
        return message != null
                && message.contains("MAIN_LOOPER_HAS_IDLED")
                && !message.contains("MOTION_INJECTION_HAS_COMPLETED");
    }

    private boolean isRaisedAfterUpEvent(Throwable t) {
        if (mTapper == Tap.DOUBLE) {
            return false;
        }
        if (hasStackFrame(t, MOTION_EVENTS_CLASS, "sendUp")) {
            return true;
        }
        // Tap.SINGLE waits a further 1.5 * tapTimeout after sendUp() has returned. That wait has
        // neither sendUp() nor sendDown() on the stack, yet both events are already out, so the
        // absence of a sendDown() frame is enough to conclude the tap completed. ATOMIC_SINGLE_TAP
        // injects ACTION_DOWN/ACTION_UP together via injectMotionEventSequence() (with completion
        // confirmed by !message.contains("MOTION_INJECTION_HAS_COMPLETED")), and perform() falls
        // back to Tap.SINGLE when animations are enabled; in neither case are sendDown() or
        // sendCancel() on the stack when UP has been delivered. Tap.LONG cannot use the same
        // deduction: it holds the press by waiting *before* calling sendUp(), so an exception with
        // no sendUp() frame may well mean the UP was never sent.
        if (!isSingleTap()) {
            return false;
        }
        return !hasStackFrame(t, MOTION_EVENTS_CLASS, "sendDown")
                && !hasStackFrame(t, MOTION_EVENTS_CLASS, "sendCancel");
    }

    private static boolean hasStackFrame(Throwable t, String className, String methodName) {
        for (StackTraceElement frame : t.getStackTrace()) {
            if (frame.getClassName().equals(className)
                    && frame.getMethodName().equals(methodName)) {
                return true;
            }
        }
        return false;
    }
}
