// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import android.app.Activity;
import android.content.Intent;

import androidx.test.espresso.Espresso;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.uiautomator.UiDevice;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;

/** Common Triggers to start Transitions. */
public class Triggers {
    /**
     * Do nothing to trigger a Transition.
     *
     * <p>This is useful to wait ConditionalStates/Conditions to be reached without performing any
     * action.
     */
    public static TripBuilder noopTo() {
        return new TripBuilder().withTrigger(Transition.NOOP_TRIGGER);
    }

    /**
     * Run an arbitrary function on the instrumentation thread to trigger a Transition.
     *
     * @return a {@link TripBuilder} to perform the Transition.
     */
    public static TripBuilder runTo(Runnable runnable) {
        return new TripBuilder().withRunnableTrigger(runnable);
    }

    /**
     * Run an arbitrary function on the UI thread to trigger a Transition.
     *
     * @return a {@link TripBuilder} to perform the Transition.
     */
    public static TripBuilder runOnUiThreadTo(Runnable runnable) {
        return new TripBuilder().withRunnableTrigger(runnable).withRunOnUiThread();
    }

    /**
     * Start an Activity with an Intent from the application context to trigger a Transition.
     *
     * <p>The Intent needs {@link Intent#FLAG_ACTIVITY_NEW_TASK}, since it is started from the
     * application context.
     *
     * @return a {@link TripBuilder} to perform the Transition.
     */
    public static TripBuilder startActivityTo(Intent intent) {
        assert (intent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0
                : "Starting an Activity from the application context requires"
                        + " FLAG_ACTIVITY_NEW_TASK";
        return runTo(() -> ContextUtils.getApplicationContext().startActivity(intent));
    }

    /**
     * Press back to trigger a Transition.
     *
     * <p>When multiple activities are {@code RESUMED} (e.g. in multi-window or split-screen), this
     * falls back to {@link UiDevice#pressBack()}, which targets whichever window currently holds
     * input focus. Unfocused callers must call {@link Station#bringWindowToFront()} first.
     *
     * @return a {@link TripBuilder} to perform the Transition.
     */
    public static TripBuilder pressBackTo() {
        return new TripBuilder()
                .withTrigger(
                        () -> {
                            int resumedCount = 0;
                            for (Activity activity : ApplicationStatus.getRunningActivities()) {
                                if (ApplicationStatus.getStateForActivity(activity)
                                        == ActivityState.RESUMED) {
                                    resumedCount++;
                                }
                            }
                            if (resumedCount > 1) {
                                // Espresso.pressBack() fails or hangs in RootViewPicker on an
                                // unfocused window when multiple activities are RESUMED in
                                // multi-window environments (Desktop Android or split-screen).
                                UiDevice.getInstance(InstrumentationRegistry.getInstrumentation())
                                        .pressBack();
                                return;
                            }
                            try {
                                Espresso.pressBack();
                            } catch (IllegalStateException e) {
                                if (e.getMessage() != null
                                        && e.getMessage()
                                                .contains(
                                                        "There is not a single resumed Activity")) {
                                    UiDevice.getInstance(
                                                    InstrumentationRegistry.getInstrumentation())
                                            .pressBack();
                                } else {
                                    throw e;
                                }
                            }
                        });
    }
}
