// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.test.util.multidisplay;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.TaskLocation;
import android.content.Context;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.OutcomeReceiver;
import android.view.Display;
import android.view.WindowManager;
import android.view.WindowMetrics;

import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.StrictModeContext;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.base.test.util.TestThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.display.DisplayUtil;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Static helpers to put windows on displays, for use with {@link SimulatedDisplayRule}.
 *
 * <p>Each helper requests what it needs and then waits for the result: a resumed activity on the
 * target display. {@link #startMoveToDisplay} is the exception and leaves the wait to the caller.
 * None of them asserts window bounds.
 */
@NullMarked
public final class SimulatedDisplayTestUtils {
    /**
     * Opens a new window of a given type. The embedder implements it, annotates the implementation
     * with {@code @ServiceImpl(SimulatedDisplayTestUtils.WindowLauncher.class)}, and it is found at
     * run time through {@link ServiceLoaderUtil}. In Chrome, this is {@code
     * ChromeMultiDisplayTestUtils}.
     */
    public interface WindowLauncher {
        /**
         * Starts opening a new window and returns without waiting for it to appear.
         *
         * <p>Called on the test (instrumentation) thread, so that an implementation can wait for
         * the app to be ready before it opens the window. Work that needs the UI thread must be
         * posted there.
         *
         * @param windowType The embedder's window type. In Chrome, a {@code BrowserWindowType}.
         * @param sourceActivity The activity the new window is opened from.
         * @param displayId The display to open the window on.
         * @param bounds The window bounds to request, in the target display's pixels.
         * @throws IllegalArgumentException if {@code windowType} is not supported.
         */
        void launchWindow(int windowType, Activity sourceActivity, int displayId, Rect bounds);
    }

    /** Unscaled timeout of every wait. One move in the spike took 11.5 s. */
    private static final long WAIT_TIMEOUT_MS = 15000;

    private static final String TAG = "SimDisplayUtils";

    private static final long CHECK_INTERVAL_MS = 50;

    /**
     * The minimal size of a task, for both width and height.
     *
     * <p>Matches the Android framework's {@code default_minimal_size_resizable_task}, which apps
     * can't read. {@code ChromeAndroidTaskBoundsConstraints} uses the same value.
     */
    private static final int MINIMAL_TASK_SIZE_DP = 220;

    /**
     * The default bounds leave 1/8 of the display's width and height free on each side, so they are
     * 3/4 of the display's size.
     */
    private static final int DEFAULT_MARGIN_DIVISOR = 8;

    private static final Pattern WINDOWING_MODE_PATTERN =
            Pattern.compile("mWindowingMode=([a-z_-]+)");

    private SimulatedDisplayTestUtils() {}

    /**
     * Opens a new freeform window of {@code windowType} on {@code displayId} and returns its
     * activity once that activity:
     *
     * <ul>
     *   <li>is resumed
     *   <li>reports the display
     *   <li>is in multi-window mode
     *   <li>is still that activity after the main thread has run what was queued on it
     * </ul>
     *
     * <p>On some OS builds, WM Shell does not learn that the display is now the focused one. If
     * that matters, call {@link #focusWindow}.
     *
     * <p>The window is opened by the registered {@link WindowLauncher}, which asks for the
     * display's default bounds. Asking for bounds is how a window is requested as freeform. If the
     * new window ends up on another display or not freeform, this fails. It does not move or resize
     * the window to correct it.
     *
     * @param windowType The embedder's window type. In Chrome, a {@code BrowserWindowType}.
     * @param sourceActivity The activity the new window is opened from.
     * @param displayId The display to open the window on.
     * @throws IllegalStateException if no {@link WindowLauncher} is registered in this APK.
     */
    public static Activity launchOnDisplay(int windowType, Activity sourceActivity, int displayId) {
        WindowLauncher launcher = ServiceLoaderUtil.maybeCreate(WindowLauncher.class);
        if (launcher == null) {
            throw new IllegalStateException(
                    "launchOnDisplay needs a SimulatedDisplayTestUtils.WindowLauncher, and none is"
                            + " registered in this APK. Chrome registers one"
                            + " (ChromeMultiDisplayTestUtils) in chrome_public_test_apk; other"
                            + " APKs must depend on an implementation annotated with"
                            + " @ServiceImpl(SimulatedDisplayTestUtils.WindowLauncher.class).");
        }
        Set<Activity> preExistingActivities =
                new HashSet<>(ApplicationStatus.getRunningActivities());
        launcher.launchWindow(
                windowType, sourceActivity, displayId, getDefaultBoundsInPx(displayId));
        return waitForStableActivity(
                () -> findNewActivityOnDisplay(preExistingActivities, displayId));
    }

    /**
     * Gives the activity's window the global focus by touching it, and returns once WM Shell has
     * registered that.
     *
     * <p>This works around b/518655428. A launch gives the new window the focus, but on some OS
     * builds WindowManager does not tell WM Shell that the focused display changed. That matters
     * when a display is removed: WM Shell brings a window from it to the front of the default
     * display only if it considers the window to have the global focus.
     *
     * <p>In that state, touching the window changes nothing, because WindowManager already
     * considers it focused. So this first touches the display that WM Shell considers focused.
     *
     * <p>The touch is at the center of the window, which no other window may cover. Touches are
     * canceled instead of lifted, so they don't click, but a slow device could take one for a long
     * press.
     */
    public static void focusWindow(Activity activity) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.CINNAMON_BUN) {
            throw new AssertionError(SimulatedDisplayRule.UNSUPPORTED_DEVICE_MESSAGE);
        }
        int displayId = ThreadUtils.runOnUiThreadBlocking(() -> getDisplayId(activity));
        int taskId = ThreadUtils.runOnUiThreadBlocking(activity::getTaskId);
        Rect boundsInPx =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> activity.getWindowManager().getCurrentWindowMetrics().getBounds());
        WmShellWrapper wmShell = new WmShellWrapper(SimulatedDisplayRule::runShellCommand);
        AtomicInteger shellFocusedDisplayId = new AtomicInteger();
        waitFor(() -> shellFocusedDisplayId.set(wmShell.readFocusedDisplayOrThrow()));
        int otherDisplayId = shellFocusedDisplayId.get();
        if (otherDisplayId != displayId) {
            touchAndCancel(otherDisplayId, getDefaultBoundsInPx(otherDisplayId));
            waitForWindowManagerFocus(otherDisplayId);
            // Until the transition for that touch has been sent, WindowManager would add the next
            // touch to it. The focused display would then be the same before and after, and
            // WindowManager would not report it.
            wmShell.waitForNoPendingTransitions();
        }
        touchAndCancel(displayId, boundsInPx);
        wmShell.waitForGlobalFocus(displayId, taskId);
    }

    /**
     * Waits until WindowManager, as opposed to WM Shell, considers a display to be the focused one.
     */
    private static void waitForWindowManagerFocus(int displayId) {
        String expected = "mTopFocusedDisplayId=" + displayId;
        waitFor(
                () -> {
                    String actual = null;
                    for (String line :
                            SimulatedDisplayRule.runShellCommand("dumpsys window").split("\n")) {
                        if (line.trim().startsWith("mTopFocusedDisplayId=")) actual = line.trim();
                    }
                    if (!expected.equals(actual)) {
                        throw new CriteriaNotSatisfiedException(
                                "Expected "
                                        + expected
                                        + " in WindowManager's dump, found "
                                        + actual);
                    }
                });
    }

    /**
     * Puts a finger down in the middle of {@code boundsInPx} on the display and cancels the
     * gesture. The OS focuses the window there when the finger goes down.
     */
    private static void touchAndCancel(int displayId, Rect boundsInPx) {
        String command = "input touchscreen -d " + displayId + " motionevent ";
        String position = " " + boundsInPx.centerX() + " " + boundsInPx.centerY();
        SimulatedDisplayRule.runShellCommand(command + "DOWN" + position);
        SimulatedDisplayRule.runShellCommand(command + "CANCEL" + position);
    }

    /**
     * Moves the activity's task to {@code displayId} with the display's default bounds. See {@link
     * #moveToDisplay(Activity, int, Rect)}.
     */
    public static Activity moveToDisplay(Activity activity, int displayId) {
        return moveToDisplay(activity, displayId, getDefaultBoundsInPx(displayId));
    }

    /**
     * Moves the activity's task to {@code displayId} with {@link
     * ActivityManager.AppTask#moveTaskTo}, and returns the activity in that task that is resumed on
     * the display, waiting as {@link #waitForTaskOnDisplay} does. That is the same instance, or a
     * new one if the move recreated it, so keep using the returned activity.
     *
     * <p>A platform error fails the test, and so does a result that reports another display.
     *
     * @param bounds The task bounds to request, in the target display's pixels.
     */
    public static Activity moveToDisplay(Activity activity, int displayId, Rect bounds) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.CINNAMON_BUN) {
            throw new AssertionError(SimulatedDisplayRule.UNSUPPORTED_DEVICE_MESSAGE);
        }
        int taskId = activity.getTaskId();
        TaskLocation location =
                moveTaskToBlocking(findAppTask(activity, taskId), taskId, displayId, bounds);
        if (location.getDisplayId() != displayId) {
            throw new AssertionError(
                    "moveTaskTo for task "
                            + taskId
                            + " reported display "
                            + location.getDisplayId()
                            + ", expected "
                            + displayId);
        }
        return waitForTaskOnDisplay(taskId, displayId);
    }

    /**
     * Starts moving the activity's task to {@code displayId} with the display's default bounds, and
     * returns without waiting. See {@link #startMoveToDisplay(Activity, int, Rect)}.
     */
    public static void startMoveToDisplay(Activity activity, int displayId) {
        startMoveToDisplay(activity, displayId, getDefaultBoundsInPx(displayId));
    }

    /**
     * Requests the same move as {@link #moveToDisplay(Activity, int, Rect)} and returns without
     * waiting for its outcome or for an activity to be resumed on the display. It is for callers
     * that wait for the result themselves, such as the Trigger of a Public Transit Trip.
     *
     * <p>If the platform call throws, the test fails here. An error, or a result on another
     * display, that is reported later is only logged.
     *
     * @param bounds The task bounds to request, in the target display's pixels.
     */
    public static void startMoveToDisplay(Activity activity, int displayId, Rect bounds) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.CINNAMON_BUN) {
            throw new AssertionError(SimulatedDisplayRule.UNSUPPORTED_DEVICE_MESSAGE);
        }
        int taskId = activity.getTaskId();
        startMoveTaskTo(
                findAppTask(activity, taskId),
                taskId,
                displayId,
                bounds,
                createLoggingMoveReceiver(taskId, displayId, bounds));
    }

    /** Returns a receiver that logs the outcome of a move nothing waits for, if it went wrong. */
    @RequiresApi(Build.VERSION_CODES.CINNAMON_BUN)
    private static OutcomeReceiver<TaskLocation, Exception> createLoggingMoveReceiver(
            int taskId, int displayId, Rect boundsInPx) {
        return new OutcomeReceiver<TaskLocation, Exception>() {
            @Override
            public void onResult(TaskLocation location) {
                if (location.getDisplayId() != displayId) {
                    Log.e(
                            TAG,
                            "moveTaskTo for task %d reported display %d, expected %d",
                            taskId,
                            location.getDisplayId(),
                            displayId);
                }
            }

            @Override
            public void onError(Exception e) {
                Log.e(TAG, describeMove(displayId, boundsInPx) + " failed for task " + taskId, e);
            }
        };
    }

    /**
     * Waits until an activity in task {@code taskId} is resumed on {@code displayId}, and returns
     * it. It causes nothing to happen: it is for a task that something else moves, such as the OS
     * when the task's display is removed.
     *
     * <p>The activity returned is the one that was in the task before, or a new one if the app
     * recreated it, so keep using the returned activity. It is never an instance whose relaunch was
     * already queued when the wait ended.
     */
    public static Activity waitForTaskOnDisplay(int taskId, int displayId) {
        return waitForStableActivity(() -> findInTaskOnDisplay(taskId, displayId));
    }

    /**
     * Waits until a resumed activity of class {@code activityClass} reports {@code displayId}, and
     * returns it. It causes nothing to happen: it is for windows the test did not place itself.
     */
    public static <T extends Activity> T waitForActivityOnDisplay(
            Class<T> activityClass, int displayId) {
        return activityClass.cast(
                waitForActivity(() -> findByClassOnDisplay(activityClass, displayId)));
    }

    /**
     * Returns the default window bounds on {@code displayId}, in pixels relative to the display's
     * top-left corner: 3/4 of the display's width and height, centered, and never smaller than the
     * OS minimum task size.
     */
    static Rect getDefaultBoundsInPx(int displayId) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.CINNAMON_BUN) {
            throw new AssertionError(SimulatedDisplayRule.UNSUPPORTED_DEVICE_MESSAGE);
        }
        WindowMetrics metrics = getDisplayWindowMetrics(displayId);
        Rect displayBoundsInPx = metrics.getBounds();
        int minTaskSizeInPx = (int) Math.ceil(MINIMAL_TASK_SIZE_DP * metrics.getDensity());
        return computeDefaultBoundsInPx(displayBoundsInPx, minTaskSizeInPx);
    }

    /**
     * Returns the default window bounds for a display with the given bounds.
     *
     * @see #getDefaultBoundsInPx(int)
     */
    @VisibleForTesting
    static Rect computeDefaultBoundsInPx(Rect displayBoundsInPx, int minTaskSizeInPx) {
        int displayWidthInPx = displayBoundsInPx.width();
        int displayHeightInPx = displayBoundsInPx.height();

        // 1. Leave a margin on each side of the display.
        int widthInPx = displayWidthInPx - 2 * (displayWidthInPx / DEFAULT_MARGIN_DIVISOR);
        int heightInPx = displayHeightInPx - 2 * (displayHeightInPx / DEFAULT_MARGIN_DIVISOR);

        // 2. Make sure the bounds are no smaller than the minimal task size.
        widthInPx = Math.max(widthInPx, minTaskSizeInPx);
        heightInPx = Math.max(heightInPx, minTaskSizeInPx);

        // 3. Center the bounds on the display.
        int leftInPx = displayBoundsInPx.left + (displayWidthInPx - widthInPx) / 2;
        int topInPx = displayBoundsInPx.top + (displayHeightInPx - heightInPx) / 2;
        Rect boundsInPx = new Rect(leftInPx, topInPx, leftInPx + widthInPx, topInPx + heightInPx);

        // 4. Fit the bounds within the display, even if that makes them smaller than the minimal
        //    task size.
        return DisplayUtil.clampRect(boundsInPx, displayBoundsInPx);
    }

    /**
     * Returns the metrics of the whole display, from a window context that is not attached to any
     * window.
     */
    @RequiresApi(Build.VERSION_CODES.R)
    private static WindowMetrics getDisplayWindowMetrics(int displayId) {
        Context context = ContextUtils.getApplicationContext();
        Display display = context.getSystemService(DisplayManager.class).getDisplay(displayId);
        if (display == null) {
            throw new IllegalArgumentException("Display " + displayId + " does not exist");
        }
        Context windowContext;
        // `createWindowContext` on some devices writes to disk. See crbug.com/1408587.
        try (StrictModeContext ignored = StrictModeContext.allowAllThreadPolicies()) {
            windowContext =
                    context.createWindowContext(
                            display, WindowManager.LayoutParams.TYPE_APPLICATION, null);
        }
        return windowContext.getSystemService(WindowManager.class).getCurrentWindowMetrics();
    }

    /**
     * Looks for an activity. Runs on the UI thread, and throws {@link
     * CriteriaNotSatisfiedException} saying why if there is none.
     */
    @FunctionalInterface
    private interface ActivityFinder {
        Activity find();
    }

    /** Waits until {@code finder} finds an activity, and returns it. */
    private static Activity waitForActivity(ActivityFinder finder) {
        AtomicReference<@Nullable Activity> found = new AtomicReference<>();
        CriteriaHelper.pollUiThread(
                () -> found.set(finder.find()), WAIT_TIMEOUT_MS, CHECK_INTERVAL_MS);
        Activity activity = found.get();
        assert activity != null;
        return activity;
    }

    /**
     * Waits for an activity found by {@code finder} that is still the one found after the main
     * thread has run what was queued on it, and returns it.
     *
     * <p>One check is not enough. {@link Activity#recreate()} only queues the relaunch on the main
     * thread's Handler, so until that message runs, the old instance is still resumed. The checks
     * here are posted with PostTask, which is not ordered against Handler messages, so any number
     * of them can run before the relaunch. Draining the Handler between two checks makes a queued
     * relaunch run first, and the second check then finds the new instance.
     */
    private static Activity waitForStableActivity(ActivityFinder finder) {
        AtomicReference<@Nullable Activity> stable = new AtomicReference<>();
        waitFor(
                () -> {
                    // runOnUiThreadBlocking wraps the finder's CriteriaNotSatisfiedException in a
                    // RuntimeException, and CriteriaHelper still retries on it.
                    Activity candidate = ThreadUtils.runOnUiThreadBlocking(finder::find);
                    TestThreadUtils.flushNonDelayedLooperTasks();
                    Activity current = ThreadUtils.runOnUiThreadBlocking(finder::find);
                    if (current != candidate) {
                        throw new CriteriaNotSatisfiedException(
                                candidate
                                        + " was replaced by "
                                        + current
                                        + " while the main thread caught up");
                    }
                    stable.set(candidate);
                });
        Activity activity = stable.get();
        assert activity != null;
        return activity;
    }

    /** Finds the activity in task {@code taskId} that is resumed on {@code displayId}. */
    private static Activity findInTaskOnDisplay(int taskId, int displayId) {
        Activity last = null;
        for (Activity candidate : ApplicationStatus.getRunningActivities()) {
            if (candidate.getTaskId() != taskId) continue;
            if (isResumedOnDisplay(candidate, displayId)) return candidate;
            last = candidate;
        }
        if (last == null) {
            throw new CriteriaNotSatisfiedException("No activity is running in task " + taskId);
        }
        throw new CriteriaNotSatisfiedException(
                "No activity in task "
                        + taskId
                        + " is resumed on display "
                        + displayId
                        + ": "
                        + describe(last));
    }

    /** Finds a resumed activity of class {@code activityClass} on {@code displayId}. */
    private static Activity findByClassOnDisplay(
            Class<? extends Activity> activityClass, int displayId) {
        List<String> seen = new ArrayList<>();
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (!activityClass.isInstance(activity)) continue;
            if (isResumedOnDisplay(activity, displayId)) return activity;
            seen.add(describe(activity));
        }
        throw new CriteriaNotSatisfiedException(
                "No resumed "
                        + activityClass.getSimpleName()
                        + " on display "
                        + displayId
                        + ". Found: "
                        + seen);
    }

    /**
     * Finds an activity that is not in {@code preExistingActivities} and is resumed on {@code
     * displayId} in multi-window mode.
     */
    private static Activity findNewActivityOnDisplay(
            Set<Activity> preExistingActivities, int displayId) {
        for (Activity activity : ApplicationStatus.getRunningActivities()) {
            if (preExistingActivities.contains(activity)) continue;
            if (isResumedOnDisplay(activity, displayId) && activity.isInMultiWindowMode()) {
                return activity;
            }
        }
        throw new CriteriaNotSatisfiedException(
                "No new activity is resumed in multi-window mode on display " + displayId);
    }

    /**
     * Calls {@link ActivityManager.AppTask#moveTaskTo} and waits for its outcome. A platform error
     * fails the test.
     */
    @RequiresApi(Build.VERSION_CODES.CINNAMON_BUN)
    private static TaskLocation moveTaskToBlocking(
            ActivityManager.AppTask appTask, int taskId, int displayId, Rect boundsInPx) {
        AtomicReference<@Nullable TaskLocation> result = new AtomicReference<>();
        AtomicReference<@Nullable Exception> error = new AtomicReference<>();
        startMoveTaskTo(
                appTask,
                taskId,
                displayId,
                boundsInPx,
                new OutcomeReceiver<TaskLocation, Exception>() {
                    @Override
                    public void onResult(TaskLocation location) {
                        result.set(location);
                    }

                    @Override
                    public void onError(Exception e) {
                        error.set(e);
                    }
                });
        waitFor(
                () -> {
                    if (result.get() == null && error.get() == null) {
                        throw new CriteriaNotSatisfiedException(
                                "moveTaskTo for task " + taskId + " reported no outcome");
                    }
                });
        Exception moveError = error.get();
        if (moveError != null) {
            throw new AssertionError(
                    describeMove(displayId, boundsInPx) + " failed for task " + taskId, moveError);
        }
        TaskLocation location = result.get();
        assert location != null;
        return location;
    }

    /**
     * Calls {@link ActivityManager.AppTask#moveTaskTo}, which reports its outcome to {@code
     * receiver} later. A platform exception from the call itself fails the test.
     */
    @RequiresApi(Build.VERSION_CODES.CINNAMON_BUN)
    private static void startMoveTaskTo(
            ActivityManager.AppTask appTask,
            int taskId,
            int displayId,
            Rect boundsInPx,
            OutcomeReceiver<TaskLocation, Exception> receiver) {
        try {
            appTask.moveTaskTo(new TaskLocation(displayId, boundsInPx), Runnable::run, receiver);
        } catch (RuntimeException e) {
            throw new AssertionError(
                    describeMove(displayId, boundsInPx) + " threw for task " + taskId, e);
        }
    }

    /** Describes a {@code moveTaskTo} call for a failure message. */
    private static String describeMove(int displayId, Rect boundsInPx) {
        return "moveTaskTo(display " + displayId + ", " + boundsInPx + ")";
    }

    private static ActivityManager.AppTask findAppTask(Activity activity, int taskId) {
        ActivityManager activityManager = activity.getSystemService(ActivityManager.class);
        List<Integer> seen = new ArrayList<>();
        for (ActivityManager.AppTask appTask : activityManager.getAppTasks()) {
            try {
                ActivityManager.RecentTaskInfo info = appTask.getTaskInfo();
                if (info == null) continue;
                int id = info.taskId;
                if (id == taskId) return appTask;
                seen.add(id);
            } catch (IllegalArgumentException e) {
                // The task went away while iterating.
            }
        }
        throw new AssertionError(
                "No AppTask for task " + taskId + " of " + activity + ". Tasks: " + seen);
    }

    private static boolean isResumedOnDisplay(Activity activity, int displayId) {
        return ApplicationStatus.getStateForActivity(activity) == ActivityState.RESUMED
                && getDisplayId(activity) == displayId;
    }

    private static int getDisplayId(Activity activity) {
        Display display = activity.getDisplay();
        return display == null ? Display.INVALID_DISPLAY : display.getDisplayId();
    }

    /** Describes an activity for a failure message, with its windowing mode. */
    private static String describe(Activity activity) {
        return String.format(
                Locale.US,
                "%s{task=%d, display=%d, state=%d, multiWindow=%b, windowingMode=%s}",
                activity.getClass().getSimpleName(),
                activity.getTaskId(),
                getDisplayId(activity),
                ApplicationStatus.getStateForActivity(activity),
                activity.isInMultiWindowMode(),
                getWindowingMode(activity));
    }

    /** Reads the windowing mode from the activity's configuration dump. */
    private static String getWindowingMode(Activity activity) {
        String configuration = activity.getResources().getConfiguration().toString();
        Matcher matcher = WINDOWING_MODE_PATTERN.matcher(configuration);
        return matcher.find() ? matcher.group(1) : "unknown";
    }

    private static void waitFor(Runnable criteria) {
        CriteriaHelper.pollInstrumentationThread(criteria, WAIT_TIMEOUT_MS, CHECK_INTERVAL_MS);
    }
}
