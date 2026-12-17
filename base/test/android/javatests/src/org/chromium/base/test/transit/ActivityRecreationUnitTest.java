// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.containsString;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.Intent;
import android.view.Display;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.transit.ConditionalState.Phase;
import org.chromium.base.test.transit.PublicTransitUnitTestRule.AsyncTransition;

import java.util.List;

/** Unit tests for Activity recreation in Public Transit. */
@RunWith(BaseRobolectricTestRunner.class)
public class ActivityRecreationUnitTest {
    private static final String EXTRA_TASK_ID = "task_id";

    @Rule public final PublicTransitUnitTestRule mTransitRule = new PublicTransitUnitTestRule();

    /** Activity with a configurable task id for multi-window tests. */
    public static class TaskActivity extends Activity {
        @Override
        public int getTaskId() {
            return getIntent().getIntExtra(EXTRA_TASK_ID, 1);
        }
    }

    /** Subclass of {@link TaskActivity}, analogous to ChromeTabbedActivity2. */
    public static class SubTaskActivity extends TaskActivity {}

    /** An unrelated Activity class. */
    public static class OtherActivity extends Activity {}

    private static class TaskStation extends Station<TaskActivity> {
        TaskStation() {
            super(TaskActivity.class);
        }
    }

    private static class ActivitylessStation extends Station<Activity> {
        ActivitylessStation() {
            super(/* activityClass= */ null);
        }
    }

    private static class OtherStation extends Station<OtherActivity> {
        OtherStation() {
            super(OtherActivity.class);
        }
    }

    private static class TestFacility extends Facility<TaskStation> {}

    private static <T extends Activity> ActivityController<T> buildResumed(
            Class<T> activityClass, int taskId) {
        Intent intent = new Intent().putExtra(EXTRA_TASK_ID, taskId);
        return Robolectric.buildActivity(activityClass, intent).setup();
    }

    private TaskStation hopOn(Activity activity, Facility<?>... facilities) throws Throwable {
        TaskStation station = new TaskStation();
        mTransitRule.runTransition(() -> TrafficControl.hopOnAt(activity, station, facilities));
        return station;
    }

    @Test
    public void testInRecreatedActivity_invalidCombinations_asserts() {
        Outcome<TestFacility> withoutStation = Outcome.enter(new TestFacility());
        assertThrows(
                AssertionError.class,
                () -> {
                    var _ = withoutStation.inRecreatedActivity();
                });

        Outcome<TaskStation> newTaskFirst = Outcome.enter(new TaskStation()).inNewTask();
        assertThrows(
                AssertionError.class,
                () -> {
                    var _ = newTaskFirst.inRecreatedActivity();
                });

        Outcome<TaskStation> recreatedFirst =
                Outcome.enter(new TaskStation()).inRecreatedActivity();
        assertThrows(
                AssertionError.class,
                () -> {
                    var _ = recreatedFirst.inNewTask();
                });

        Activity activity = buildResumed(TaskActivity.class, /* taskId= */ 1).get();
        Outcome<TaskStation> hopOn = Outcome.hopOnAt(activity, new TaskStation());
        assertThrows(
                AssertionError.class,
                () -> {
                    var _ = hopOn.inRecreatedActivity();
                });

        Outcome<TaskStation> recreatedToHopOn =
                Outcome.enter(new TaskStation()).inRecreatedActivity();
        assertThrows(
                AssertionError.class,
                () -> {
                    var _ = recreatedToHopOn.hoppingOnAt(activity);
                });
    }

    @Test
    public void testInRecreatedActivity_invalidStations_asserts() throws Throwable {
        Activity activity = buildResumed(TaskActivity.class, /* taskId= */ 1).get();
        TaskStation origin = hopOn(activity);

        mTransitRule.runTransitionExpectingThrow(
                AssertionError.class,
                () ->
                        origin.noopTo()
                                .reach(
                                        Outcome.enter(new ActivitylessStation())
                                                .inRecreatedActivity()));

        mTransitRule.runTransitionExpectingThrow(
                AssertionError.class,
                () ->
                        origin.noopTo()
                                .reach(Outcome.enter(new OtherStation()).inRecreatedActivity()));

        TrafficControl.hopOffPublicTransit();
        ActivitylessStation activitylessOrigin = new ActivitylessStation();
        activitylessOrigin.setStateActiveWithoutTransition();
        TrafficControl.notifyActiveStationsChanged(List.of(), List.of(activitylessOrigin));

        mTransitRule.runTransitionExpectingThrow(
                AssertionError.class,
                () ->
                        activitylessOrigin
                                .noopTo()
                                .reach(Outcome.enter(new TaskStation()).inRecreatedActivity()));
    }

    @Test
    public void testRecreateConditions_followRelaunchSequence() throws Throwable {
        ActivityController<TaskActivity> oldController =
                buildResumed(TaskActivity.class, /* taskId= */ 1);
        TaskActivity oldActivity = oldController.get();
        TaskStation origin = hopOn(oldActivity);
        TaskStation destination = new TaskStation();
        destination.requireToBeRecreatedInSameTask(origin);
        destination.setStateTransitioningTo();

        ActivityElement<TaskActivity> destElement = destination.getActivityElement();
        assertNotNull(destElement);

        Condition destroyedCondition = ActivityElement.createDestroyedCondition(oldActivity);
        assertEquals("Activity is DESTROYED: " + oldActivity, destroyedCondition.getDescription());

        ConditionWithResult<TaskActivity> enterCondition = destElement.getEnterCondition();
        assertNotNull(enterCondition);
        assertEquals(
                Integer.valueOf(ActivityElement.RECREATE_TIMEOUT_MS),
                enterCondition.getTimeoutMs());
        assertThat(
                enterCondition.getDescription(),
                containsString(
                        "Activity exists and is RESUMED: TaskActivity in the same task as"
                                + " previous Station, recreated (not "
                                + oldActivity
                                + ")"));

        // Steps follow ActivityThread#handleRelaunchActivityInner(): the origin instance is paused,
        // stopped and destroyed before the new instance is created and resumed.

        // 1. Activity#recreate() only posts the relaunch, so right after the Trigger the origin is
        //    still RESUMED in the same task. It must not be matched.
        assertFalse(destroyedCondition.check().isFulfilled());
        ConditionStatus enterStatus = enterCondition.check();
        assertFalse(enterStatus.isFulfilled());
        assertThat(enterStatus.getMessage(), containsString("Origin Activity not yet replaced"));

        // 2. Origin being torn down: still not matched.
        oldController.pause().stop();
        assertFalse(destroyedCondition.check().isFulfilled());
        enterStatus = enterCondition.check();
        assertFalse(enterStatus.isFulfilled());
        assertThat(enterStatus.getMessage(), containsString("Origin Activity not yet replaced"));

        // 3. Origin DESTROYED, new instance not created yet.
        oldController.destroy();
        assertTrue(destroyedCondition.check().isFulfilled());
        enterStatus = enterCondition.check();
        assertFalse(enterStatus.isFulfilled());
        assertThat(enterStatus.getMessage(), containsString("No Activity with expected class"));

        // 4. New instance CREATED in the same task: awaiting RESUMED.
        ActivityController<TaskActivity> newController =
                Robolectric.buildActivity(
                                TaskActivity.class, new Intent().putExtra(EXTRA_TASK_ID, 1))
                        .create();
        enterStatus = enterCondition.check();
        assertFalse(enterStatus.isFulfilled());
        assertFalse(enterStatus.isError());
        assertThat(enterStatus.getMessage(), containsString("state=CREATED"));

        // 5. New instance RESUMED: the enter Condition resolves to it.
        newController.start().resume();
        enterStatus = enterCondition.check();
        assertTrue(enterStatus.isFulfilled());
        assertSame(newController.get(), enterCondition.get());
        assertTrue(destroyedCondition.check().isFulfilled());
    }

    @Test
    public void testRecreate_newInstanceWithoutDestroyingOrigin_fails() throws Throwable {
        ActivityController<TaskActivity> oldController =
                buildResumed(TaskActivity.class, /* taskId= */ 1);
        TaskStation origin = hopOn(oldController.get());

        AsyncTransition transition =
                mTransitRule.startTransition(
                        () ->
                                origin.noopTo()
                                        .reach(
                                                Outcome.enter(new TaskStation())
                                                        .inRecreatedActivity()));
        // A Trigger that starts a second instance in the same task instead of recreating: the
        // origin is only STOPPED while the new instance is RESUMED.
        oldController.pause().stop();
        buildResumed(TaskActivity.class, /* taskId= */ 1);

        TravelException error = assertThrows(TravelException.class, transition::join);
        assertThat(error.getMessage(), containsString("Expected: DESTROYED; Actual: STOPPED"));
    }

    @Test
    public void testRecreate_destroysOldAndResumesNewInSameTask_succeeds() throws Throwable {
        ActivityController<TaskActivity> oldController =
                buildResumed(TaskActivity.class, /* taskId= */ 1);
        TestFacility facility = new TestFacility();
        TaskStation origin = hopOn(oldController.get(), facility);
        TaskStation destination = new TaskStation();

        AsyncTransition transition =
                mTransitRule.startTransition(
                        () ->
                                origin.noopTo()
                                        .reach(Outcome.enter(destination).inRecreatedActivity()));
        oldController.pause().stop().destroy();
        TaskActivity newActivity = buildResumed(TaskActivity.class, /* taskId= */ 1).get();
        transition.join();

        assertEquals(Phase.FINISHED, origin.getPhase());
        assertEquals(Phase.FINISHED, facility.getPhase());
        assertEquals(Phase.ACTIVE, destination.getPhase());
        assertNotSame(oldController.get(), destination.getActivity());
        assertSame(newActivity, destination.getActivity());
        assertEquals(List.of(destination), TrafficControl.getActiveStations());
    }

    @Test
    public void testRecreate_multiWindow_preservesOtherWindowAndOrder() throws Throwable {
        ActivityController<TaskActivity> window1Controller =
                buildResumed(TaskActivity.class, /* taskId= */ 1);
        TaskStation window1 = hopOn(window1Controller.get());

        // Enter a second window in task 2 (using SubTaskActivity, like ChromeTabbedActivity2).
        TaskStation window2 = new TaskStation();
        window2.getActivityElement().allowSubclasses();
        AsyncTransition openWindow2 =
                mTransitRule.startTransition(
                        () -> window1.noopTo().reach(Outcome.enter(window2).inNewTask()));
        ActivityController<SubTaskActivity> window2Controller =
                buildResumed(SubTaskActivity.class, /* taskId= */ 2);
        openWindow2.join();
        assertEquals(List.of(window1, window2), TrafficControl.getActiveStations());

        // Without context Station, recreating fails because there are two active Stations.
        mTransitRule.runTransitionExpectingThrow(
                AssertionError.class,
                () ->
                        Triggers.noopTo()
                                .reach(Outcome.enter(new TaskStation()).inRecreatedActivity()));

        // Recreate window 1: window 2 stays ACTIVE and window 1 keeps slot 0.
        TaskStation window1Recreated = new TaskStation();
        AsyncTransition recreateWindow1 =
                mTransitRule.startTransition(
                        () ->
                                window1.noopTo()
                                        .reach(
                                                Outcome.enter(window1Recreated)
                                                        .inRecreatedActivity()));
        window1Controller.pause().stop().destroy();
        TaskActivity newWindow1Activity = buildResumed(TaskActivity.class, /* taskId= */ 1).get();
        recreateWindow1.join();

        assertEquals(Phase.FINISHED, window1.getPhase());
        assertEquals(Phase.ACTIVE, window1Recreated.getPhase());
        assertEquals(Phase.ACTIVE, window2.getPhase());
        assertSame(newWindow1Activity, window1Recreated.getActivity());
        assertEquals(List.of(window1Recreated, window2), TrafficControl.getActiveStations());

        // Recreate window 2 (a SubTaskActivity): subclass matching works automatically, window 1
        // stays ACTIVE, and window 2 keeps slot 1.
        TaskStation window2Recreated = new TaskStation();
        AsyncTransition recreateWindow2 =
                mTransitRule.startTransition(
                        () ->
                                window2.noopTo()
                                        .reach(
                                                Outcome.enter(window2Recreated)
                                                        .inRecreatedActivity()));
        window2Controller.pause().stop().destroy();
        SubTaskActivity newWindow2Activity =
                buildResumed(SubTaskActivity.class, /* taskId= */ 2).get();
        recreateWindow2.join();

        assertEquals(Phase.FINISHED, window2.getPhase());
        assertEquals(Phase.ACTIVE, window1Recreated.getPhase());
        assertEquals(Phase.ACTIVE, window2Recreated.getPhase());
        assertSame(newWindow2Activity, window2Recreated.getActivity());
        assertEquals(
                List.of(window1Recreated, window2Recreated), TrafficControl.getActiveStations());
    }

    @Test
    public void testRecreate_multiWindow_otherWindowInDifferentTaskDoesNotSatisfy()
            throws Throwable {
        ActivityController<TaskActivity> window1Controller =
                buildResumed(TaskActivity.class, /* taskId= */ 1);
        TaskStation window1 = hopOn(window1Controller.get());

        TaskStation window2 = new TaskStation();
        AsyncTransition openWindow2 =
                mTransitRule.startTransition(
                        () -> window1.noopTo().reach(Outcome.enter(window2).inNewTask()));
        buildResumed(TaskActivity.class, /* taskId= */ 2);
        openWindow2.join();

        TaskStation destination = new TaskStation();
        destination.requireToBeRecreatedInSameTask(window1);
        destination.setStateTransitioningTo();
        ConditionWithResult<TaskActivity> enterCondition =
                destination.getActivityElement().getEnterCondition();
        assertNotNull(enterCondition);

        // Destroy window 1 without creating its replacement: window 2 (same class, different task)
        // must not satisfy window 1's recreated Activity condition.
        window1Controller.pause().stop().destroy();
        ConditionStatus status = enterCondition.check();
        assertFalse(status.isFulfilled());
        assertThat(status.getMessage(), containsString("Activity not in expected task"));
    }

    @Test
    public void testRecreateInDisplay_matchesDefaultDisplay() throws Throwable {
        ActivityController<TaskActivity> oldController =
                buildResumed(TaskActivity.class, /* taskId= */ 1);
        TaskStation origin = hopOn(oldController.get());
        TaskStation destination = new TaskStation();

        AsyncTransition transition =
                mTransitRule.startTransition(
                        () ->
                                origin.noopTo()
                                        .reach(
                                                Outcome.enter(destination)
                                                        .inRecreatedActivity()
                                                        .inDisplay(Display.DEFAULT_DISPLAY)));
        oldController.pause().stop().destroy();
        TaskActivity newActivity = buildResumed(TaskActivity.class, /* taskId= */ 1).get();
        transition.join();

        assertEquals(Phase.ACTIVE, destination.getPhase());
        assertSame(newActivity, destination.getActivity());
    }

    @Test
    public void testRecreateInDisplay_mismatchedDisplay_failsWithDisplayIds() throws Throwable {
        ActivityController<TaskActivity> oldController =
                buildResumed(TaskActivity.class, /* taskId= */ 1);
        TaskStation origin = hopOn(oldController.get());
        TaskStation destination = new TaskStation();

        // Shorten the timeout of the Condition inDisplay() adds, so that it times out without
        // waiting for the full timeout of the recreated Activity.
        Outcome<TaskStation> outcome =
                Outcome.enter(destination).inRecreatedActivity().inDisplay(42);
        outcome.getConditions().get(0).withTimeout(100);
        AsyncTransition transition =
                mTransitRule.startTransition(() -> origin.noopTo().reach(outcome));
        oldController.pause().stop().destroy();
        buildResumed(TaskActivity.class, /* taskId= */ 1);

        // The Activity was recreated, but on the wrong display.
        TravelException error = assertThrows(TravelException.class, transition::join);
        assertThat(error.getMessage(), containsString("Expected displayId=42; Actual=0"));
    }

    @Test
    public void testRecreate_updatesMatchingBaseActivityTestRuleOnly() throws Throwable {
        ActivityController<TaskActivity> window1Controller =
                buildResumed(TaskActivity.class, /* taskId= */ 1);
        TaskActivity oldWindow1 = window1Controller.get();
        TaskStation window1 = hopOn(oldWindow1);

        TaskStation window2 = new TaskStation();
        window2.getActivityElement().allowSubclasses();
        AsyncTransition openWindow2 =
                mTransitRule.startTransition(
                        () -> window1.noopTo().reach(Outcome.enter(window2).inNewTask()));
        ActivityController<SubTaskActivity> window2Controller =
                buildResumed(SubTaskActivity.class, /* taskId= */ 2);
        SubTaskActivity oldWindow2 = window2Controller.get();
        openWindow2.join();

        BaseActivityTestRule<TaskActivity> window1Rule =
                new BaseActivityTestRule<>(TaskActivity.class);
        BaseActivityTestRule<SubTaskActivity> window2Rule =
                new BaseActivityTestRule<>(SubTaskActivity.class);
        window1Rule.setActivity(oldWindow1);
        window2Rule.setActivity(oldWindow2);
        try {
            // Recreate window 1: only window1Rule updates; window2Rule stays on oldWindow2.
            TaskStation window1Recreated = new TaskStation();
            AsyncTransition recreateWindow1 =
                    mTransitRule.startTransition(
                            () ->
                                    window1.noopTo()
                                            .reach(
                                                    Outcome.enter(window1Recreated)
                                                            .inRecreatedActivity()));
            window1Controller.pause().stop().destroy();
            TaskActivity newWindow1 = buildResumed(TaskActivity.class, /* taskId= */ 1).get();
            recreateWindow1.join();

            assertSame(newWindow1, window1Rule.getActivity());
            assertSame(oldWindow2, window2Rule.getActivity());

            // Recreate window 2: only window2Rule updates; window1Rule stays on newWindow1.
            TaskStation window2Recreated = new TaskStation();
            AsyncTransition recreateWindow2 =
                    mTransitRule.startTransition(
                            () ->
                                    window2.noopTo()
                                            .reach(
                                                    Outcome.enter(window2Recreated)
                                                            .inRecreatedActivity()));
            window2Controller.pause().stop().destroy();
            SubTaskActivity newWindow2 = buildResumed(SubTaskActivity.class, /* taskId= */ 2).get();
            recreateWindow2.join();

            assertSame(newWindow1, window1Rule.getActivity());
            assertSame(newWindow2, window2Rule.getActivity());
        } finally {
            window1Rule.setActivity(null);
            window2Rule.setActivity(null);
        }
    }
}
