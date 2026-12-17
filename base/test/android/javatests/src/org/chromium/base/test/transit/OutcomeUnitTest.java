// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.containsString;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;

import android.app.Activity;
import android.view.Display;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.transit.ConditionalState.Phase;
import org.chromium.base.test.transit.PublicTransitUnitTestRule.AsyncTransition;

import java.util.concurrent.atomic.AtomicReference;

/** Unit tests for {@link Outcome}. */
@RunWith(BaseRobolectricTestRunner.class)
public class OutcomeUnitTest {
    @Rule public final PublicTransitUnitTestRule mTransitRule = new PublicTransitUnitTestRule();

    private static class TestStation extends Station<Activity> {
        TestStation() {
            super(Activity.class);
        }
    }

    private static class TestFacility extends Facility<TestStation> {}

    /** An Activity in a task of its own, as when a new window opens. */
    public static class NewWindowActivity extends Activity {
        @Override
        public int getTaskId() {
            return 2;
        }
    }

    private static class NewWindowStation extends Station<NewWindowActivity> {
        NewWindowStation() {
            super(NewWindowActivity.class);
        }
    }

    private TestStation hopOn() throws Throwable {
        TestStation station = new TestStation();
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        mTransitRule.runTransition(() -> TrafficControl.hopOnAt(activity, station));
        return station;
    }

    @Test
    public void testReach_entersAndReturnsResult() throws Throwable {
        TestStation station = hopOn();
        TestFacility facility = new TestFacility();
        AtomicReference<TestFacility> result = new AtomicReference<>();

        mTransitRule.runTransition(
                () -> result.set(station.noopTo().reach(Outcome.enter(facility))));

        assertSame(facility, result.get());
        assertEquals(Phase.ACTIVE, facility.getPhase());
    }

    @Test
    public void testAfter_sameAsReach() throws Throwable {
        TestStation station = hopOn();
        TestFacility facility = new TestFacility();
        AtomicReference<TestFacility> result = new AtomicReference<>();

        mTransitRule.runTransition(
                () -> result.set(Outcome.enter(facility).after(station.noopTo())));

        assertSame(facility, result.get());
        assertEquals(Phase.ACTIVE, facility.getPhase());
    }

    @Test
    public void testArriveAt_exitsOrigin() throws Throwable {
        TestStation origin = hopOn();
        TestStation destination = new TestStation();

        mTransitRule.runTransition(() -> origin.noopTo().reach(Outcome.enter(destination)));

        assertEquals(Phase.FINISHED, origin.getPhase());
        assertEquals(Phase.ACTIVE, destination.getPhase());
    }

    @Test
    public void testAndAndExit_combinedInOneTrip() throws Throwable {
        TestStation station = hopOn();
        TestFacility old = new TestFacility();
        mTransitRule.runTransition(() -> station.noopTo().reach(Outcome.enter(old)));
        TestFacility first = new TestFacility();
        TestFacility second = new TestFacility();

        mTransitRule.runTransition(
                () -> station.noopTo().reach(Outcome.enter(first).and(second).andExit(old)));

        assertEquals(Phase.FINISHED, old.getPhase());
        assertEquals(Phase.ACTIVE, first.getPhase());
        assertEquals(Phase.ACTIVE, second.getPhase());
    }

    @Test
    public void testReturning_replacesResult() throws Throwable {
        TestStation station = hopOn();
        TestFacility first = new TestFacility();
        TestFacility second = new TestFacility();
        Outcome<TestFacility> outcome = Outcome.enter(first).and(second).returning(() -> second);
        AtomicReference<TestFacility> result = new AtomicReference<>();

        mTransitRule.runTransition(() -> result.set(station.noopTo().reach(outcome)));

        assertSame(second, result.get());
        assertEquals(Phase.ACTIVE, first.getPhase());
    }

    @Test
    public void testReachTwice_asserts() throws Throwable {
        TestStation station = hopOn();
        Outcome<TestFacility> outcome = Outcome.enter(new TestFacility());
        mTransitRule.runTransition(() -> station.noopTo().reach(outcome));

        mTransitRule.runTransitionExpectingThrow(
                AssertionError.class, () -> station.noopTo().reach(outcome));
    }

    @Test
    public void testExitNotActive_asserts() throws Throwable {
        TestStation station = hopOn();
        // Building the Outcome is fine; the Facility only has to be ACTIVE when it is reached.
        Outcome<?> outcome = Outcome.exit(new TestFacility());

        mTransitRule.runTransitionExpectingThrow(
                AssertionError.class, () -> station.noopTo().reach(outcome));
    }

    @Test
    public void testAwait_noTrigger() throws Throwable {
        hopOn();
        TestFacility facility = new TestFacility();
        AtomicReference<TestFacility> result = new AtomicReference<>();

        mTransitRule.runTransition(() -> result.set(Outcome.enter(facility).await()));

        assertSame(facility, result.get());
        assertEquals(Phase.ACTIVE, facility.getPhase());
    }

    @Test
    public void testHopOnAt_entersStationWithoutOrigin() throws Throwable {
        TestStation station = new TestStation();
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();

        mTransitRule.runTransition(() -> Outcome.hopOnAt(activity, station).await());

        assertEquals(Phase.ACTIVE, station.getPhase());
    }

    @Test
    public void testWithoutDefaultChild_onEnteredState() throws Throwable {
        TestStation origin = hopOn();
        TestFacility skipped = new TestFacility();
        TestStation destination = new TestStation();
        destination.declareDefaultChild(skipped);

        mTransitRule.runTransition(
                () ->
                        origin.noopTo()
                                .reach(
                                        Outcome.enter(destination)
                                                .withoutDefaultChild(s -> skipped)));

        assertEquals(Phase.ACTIVE, destination.getPhase());
        assertEquals(Phase.NEW, skipped.getPhase());
    }

    @Test
    public void testInNewTask_withoutStation_asserts() {
        Outcome<TestFacility> outcome = Outcome.enter(new TestFacility());

        assertThrows(
                AssertionError.class,
                () -> {
                    var _ = outcome.inNewTask();
                });
    }

    @Test
    public void testInDisplay_matchesDefaultDisplay() throws Throwable {
        TestStation origin = hopOn();
        TestStation destination = new TestStation();

        mTransitRule.runTransition(
                () ->
                        origin.noopTo()
                                .reach(
                                        Outcome.enter(destination)
                                                .inDisplay(Display.DEFAULT_DISPLAY)));

        assertEquals(Phase.ACTIVE, destination.getPhase());
    }

    @Test
    public void testInDisplay_mismatchedDisplay_failsWithDisplayIds() throws Throwable {
        TestStation origin = hopOn();
        TestStation destination = new TestStation();

        TravelException error =
                mTransitRule.runTransitionExpectingThrow(
                        TravelException.class,
                        () ->
                                origin.noopTo()
                                        .withTimeout(100)
                                        .reach(Outcome.enter(destination).inDisplay(42)));

        assertThat(error.getMessage(), containsString("Activity is on display 42"));
        assertThat(error.getMessage(), containsString("Expected displayId=42; Actual=0"));
    }

    @Test
    public void testInDisplay_withoutStation_asserts() {
        Outcome<TestFacility> outcome = Outcome.enter(new TestFacility());

        assertThrows(
                AssertionError.class,
                () -> {
                    var _ = outcome.inDisplay(Display.DEFAULT_DISPLAY);
                });
    }

    @Test
    public void testInDisplay_activitylessStation_asserts() {
        Station<Activity> activityless = new Station<>(null) {};
        Outcome<Station<Activity>> outcome = Outcome.enter(activityless);

        assertThrows(
                AssertionError.class,
                () -> {
                    var _ = outcome.inDisplay(Display.DEFAULT_DISPLAY);
                });
    }

    @Test
    public void testStationOnDisplay_matchesDefaultDisplay() throws Throwable {
        TestStation station = hopOn();

        mTransitRule.runTransition(
                () -> station.noopTo().waitFor(station.onDisplay(Display.DEFAULT_DISPLAY)));

        assertEquals(Phase.ACTIVE, station.getPhase());
    }

    @Test
    public void testStationOnDisplay_mismatchedDisplay_failsWithDisplayIds() throws Throwable {
        TestStation station = hopOn();

        TravelException error =
                mTransitRule.runTransitionExpectingThrow(
                        TravelException.class,
                        () -> station.noopTo().withTimeout(100).waitFor(station.onDisplay(42)));

        assertThat(error.getMessage(), containsString("Expected displayId=42; Actual=0"));
    }

    @Test
    public void testInNewTaskInDisplay_matchesDefaultDisplay() throws Throwable {
        TestStation origin = hopOn();
        NewWindowStation newWindow = new NewWindowStation();

        AsyncTransition transition =
                mTransitRule.startTransition(
                        () ->
                                origin.noopTo()
                                        .reach(
                                                Outcome.enter(newWindow)
                                                        .inNewTask()
                                                        .inDisplay(Display.DEFAULT_DISPLAY)));
        Robolectric.buildActivity(NewWindowActivity.class).setup();
        transition.join();

        assertEquals(Phase.ACTIVE, origin.getPhase());
        assertEquals(Phase.ACTIVE, newWindow.getPhase());
    }

    @Test
    public void testInNewTaskInDisplay_mismatchedDisplay_failsWithDisplayIds() throws Throwable {
        TestStation origin = hopOn();
        NewWindowStation newWindow = new NewWindowStation();

        // Shorten the timeout of the Condition inDisplay() adds, so that it times out without
        // waiting for the full timeout of the new task's Activity.
        Outcome<NewWindowStation> outcome = Outcome.enter(newWindow).inNewTask().inDisplay(42);
        outcome.getConditions().get(0).withTimeout(100);
        AsyncTransition transition =
                mTransitRule.startTransition(() -> origin.noopTo().reach(outcome));
        Robolectric.buildActivity(NewWindowActivity.class).setup();

        // The new window opened, but on the wrong display.
        TravelException error = assertThrows(TravelException.class, transition::join);
        assertThat(error.getMessage(), containsString("Expected displayId=42; Actual=0"));
    }
}
