// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.base.test.transit;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

import android.app.Activity;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.transit.ConditionalState.Phase;
import org.chromium.build.annotations.Nullable;

/**
 * Unit tests for {@link Station#declareDefaultChild(ConditionalState)} and {@link
 * Station#getActiveFacility(Class)}.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class DefaultFacilitiesUnitTest {
    @Rule public final PublicTransitUnitTestRule mTransitRule = new PublicTransitUnitTestRule();

    /** A Station without default Facilities. */
    private static class PlainStation extends Station<Activity> {
        PlainStation() {
            super(Activity.class);
        }
    }

    /** A Station with one default Facility. */
    private static class StationWithDefaultFacility extends Station<Activity> {
        public final TestFacility defaultFacility;

        StationWithDefaultFacility() {
            this(Activity.class);
        }

        StationWithDefaultFacility(@Nullable Class<Activity> activityClass) {
            super(activityClass);
            defaultFacility = declareDefaultChild(new TestFacility());
        }
    }

    /** A Station with one default State. */
    private static class StationWithDefaultState extends Station<Activity> {
        public final TestState defaultState;

        StationWithDefaultState() {
            super(Activity.class);
            defaultState = declareDefaultChild(new TestState());
        }
    }

    /** A Facility with a single Element fulfilled as soon as it is checked. */
    private static class TestFacility extends Facility<StationWithDefaultFacility> {
        public final Element<String> valueElement;

        TestFacility() {
            valueElement = declareEnterConditionAsElement(new AlwaysFulfilledCondition());
        }
    }

    /** A State with a single Element fulfilled as soon as it is checked. */
    private static class TestState extends State {
        public final Element<String> valueElement;

        TestState() {
            valueElement = declareEnterConditionAsElement(new AlwaysFulfilledCondition());
        }
    }

    private static class AlwaysFulfilledCondition extends ConditionWithResult<String> {
        private AlwaysFulfilledCondition() {
            super(/* isRunOnUiThread= */ false);
        }

        @Override
        protected ConditionStatusWithResult<String> resolveWithSuppliers() {
            return fulfilled("always fulfilled").withResult("value");
        }

        @Override
        public String buildDescription() {
            return "Always fulfilled Condition";
        }
    }

    private <T extends Station<?>> T hopOnTo(T station) throws Throwable {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        mTransitRule.runTransition(() -> TrafficControl.hopOnAt(activity, station));
        return station;
    }

    @Test
    public void testHopOn_entersDefaultFacility() throws Throwable {
        StationWithDefaultFacility station = hopOnTo(new StationWithDefaultFacility());

        assertEquals(Phase.ACTIVE, station.defaultFacility.getPhase());
        assertEquals(station, station.defaultFacility.getHostStation());
        assertEquals("value", station.defaultFacility.valueElement.value());
    }

    @Test
    public void testArriveAt_entersDefaultFacility() throws Throwable {
        PlainStation origin = hopOnTo(new PlainStation());

        StationWithDefaultFacility destination = new StationWithDefaultFacility();
        mTransitRule.runTransition(() -> origin.noopTo().arriveAt(destination));

        assertEquals(Phase.ACTIVE, destination.getPhase());
        assertEquals(Phase.ACTIVE, destination.defaultFacility.getPhase());
    }

    @Test
    public void testArriveAt_defaultFacilityAlsoPassedExplicitly_isEnteredOnce() throws Throwable {
        PlainStation origin = hopOnTo(new PlainStation());

        StationWithDefaultFacility destination = new StationWithDefaultFacility();
        mTransitRule.runTransition(
                () -> origin.noopTo().arriveAt(destination, destination.defaultFacility));

        assertEquals(Phase.ACTIVE, destination.defaultFacility.getPhase());
    }

    @Test
    public void testReach_withoutDefaultFacility_doesNotEnterIt() throws Throwable {
        PlainStation origin = hopOnTo(new PlainStation());

        StationWithDefaultFacility destination = new StationWithDefaultFacility();
        mTransitRule.runTransition(
                () ->
                        origin.noopTo()
                                .reach(
                                        Outcome.enter(destination)
                                                .withoutDefaultChild(destination.defaultFacility)));

        assertEquals(Phase.ACTIVE, destination.getPhase());
        assertEquals(Phase.NEW, destination.defaultFacility.getPhase());
    }

    @Test
    public void testReach_withoutNonDefaultFacility_throws() throws Throwable {
        PlainStation origin = hopOnTo(new PlainStation());
        StationWithDefaultFacility destination = new StationWithDefaultFacility();
        TestFacility notDefaultFacility = new TestFacility();

        AssertionError error =
                mTransitRule.runTransitionExpectingThrow(
                        AssertionError.class,
                        () ->
                                origin.noopTo()
                                        .reach(
                                                Outcome.enter(destination)
                                                        .withoutDefaultChild(notDefaultFacility)));
        assertTrue(error.getMessage(), error.getMessage().contains("is not a default child"));
    }

    @Test
    public void testReach_withoutAndEnteringSameDefaultFacility_throws() throws Throwable {
        PlainStation origin = hopOnTo(new PlainStation());
        StationWithDefaultFacility destination = new StationWithDefaultFacility();

        AssertionError error =
                mTransitRule.runTransitionExpectingThrow(
                        AssertionError.class,
                        () ->
                                origin.noopTo()
                                        .reach(
                                                Outcome.enter(destination)
                                                        .and(destination.defaultFacility)
                                                        .withoutDefaultChild(
                                                                destination.defaultFacility)));
        assertTrue(error.getMessage(), error.getMessage().contains("is both skipped and entered"));
    }

    @Test
    public void testLeavingStation_exitsDefaultFacility() throws Throwable {
        StationWithDefaultFacility origin = hopOnTo(new StationWithDefaultFacility());

        PlainStation destination = new PlainStation();
        mTransitRule.runTransition(() -> origin.noopTo().arriveAt(destination));

        assertEquals(Phase.FINISHED, origin.defaultFacility.getPhase());
    }

    @Test
    public void testExitDefaultFacility_stationStaysActive() throws Throwable {
        StationWithDefaultFacility origin = hopOnTo(new StationWithDefaultFacility());

        mTransitRule.runTransition(() -> origin.noopTo().exitFacility(origin.defaultFacility));
        assertEquals(Phase.ACTIVE, origin.getPhase());
        assertEquals(Phase.FINISHED, origin.defaultFacility.getPhase());

        // Leaving the Station doesn't exit the default Facility a second time.
        PlainStation destination = new PlainStation();
        mTransitRule.runTransition(() -> origin.noopTo().arriveAt(destination));
        assertEquals(Phase.ACTIVE, destination.getPhase());
    }

    @Test
    public void testInNewTask_entersDefaultFacility() throws Throwable {
        PlainStation origin = hopOnTo(new PlainStation());

        // Without an Activity, so the destination doesn't need to be found in a new task.
        StationWithDefaultFacility destination =
                new StationWithDefaultFacility(/* activityClass= */ null);
        mTransitRule.runTransition(
                () -> origin.noopTo().reach(Outcome.enter(destination).inNewTask()));

        assertEquals(Phase.ACTIVE, destination.getPhase());
        assertEquals(Phase.ACTIVE, destination.defaultFacility.getPhase());
    }

    @Test
    public void testGetActiveFacility_returnsActiveDefaultFacility() throws Throwable {
        StationWithDefaultFacility station = hopOnTo(new StationWithDefaultFacility());

        assertSame(station.defaultFacility, station.getActiveFacility(TestFacility.class));
    }

    @Test
    public void testGetActiveFacility_afterExit_returnsNull() throws Throwable {
        StationWithDefaultFacility station = hopOnTo(new StationWithDefaultFacility());

        mTransitRule.runTransition(() -> station.noopTo().exitFacility(station.defaultFacility));

        assertNull(station.getActiveFacility(TestFacility.class));
    }

    @Test
    public void testGetActiveFacility_afterReplacing_returnsNewFacility() throws Throwable {
        StationWithDefaultFacility station = hopOnTo(new StationWithDefaultFacility());

        TestFacility replacement = new TestFacility();
        mTransitRule.runTransition(
                () ->
                        station.noopTo()
                                .exitFacilityAnd(station.defaultFacility)
                                .enterFacility(replacement));

        assertSame(replacement, station.getActiveFacility(TestFacility.class));
    }

    @Test
    public void testGetActiveFacility_twoActive_throws() throws Throwable {
        StationWithDefaultFacility station = hopOnTo(new StationWithDefaultFacility());

        mTransitRule.runTransition(() -> station.noopTo().enterFacility(new TestFacility()));

        assertThrows(AssertionError.class, () -> station.getActiveFacility(TestFacility.class));
    }

    @Test
    public void testArriveAt_entersDefaultState() throws Throwable {
        PlainStation origin = hopOnTo(new PlainStation());

        StationWithDefaultState destination = new StationWithDefaultState();
        mTransitRule.runTransition(() -> origin.noopTo().arriveAt(destination));

        assertEquals(Phase.ACTIVE, destination.getPhase());
        assertEquals(Phase.ACTIVE, destination.defaultState.getPhase());
        assertSame(destination, destination.defaultState.getParent());
        assertEquals("value", destination.defaultState.valueElement.value());
    }

    @Test
    public void testReach_defaultStateAlsoPassedExplicitly_isEnteredOnce() throws Throwable {
        PlainStation origin = hopOnTo(new PlainStation());

        StationWithDefaultState destination = new StationWithDefaultState();
        mTransitRule.runTransition(
                () ->
                        origin.noopTo()
                                .reach(Outcome.enter(destination).and(destination.defaultState)));

        assertEquals(Phase.ACTIVE, destination.defaultState.getPhase());
        assertSame(destination, destination.defaultState.getParent());
    }

    @Test
    public void testReach_withoutDefaultState_doesNotEnterIt() throws Throwable {
        PlainStation origin = hopOnTo(new PlainStation());

        StationWithDefaultState destination = new StationWithDefaultState();
        mTransitRule.runTransition(
                () ->
                        origin.noopTo()
                                .reach(
                                        Outcome.enter(destination)
                                                .withoutDefaultChild(destination.defaultState)));

        assertEquals(Phase.ACTIVE, destination.getPhase());
        assertEquals(Phase.NEW, destination.defaultState.getPhase());
        assertNull(destination.defaultState.getParent());
    }

    @Test
    public void testReach_withoutAndEnteringSameDefaultState_throws() throws Throwable {
        PlainStation origin = hopOnTo(new PlainStation());
        StationWithDefaultState destination = new StationWithDefaultState();

        AssertionError error =
                mTransitRule.runTransitionExpectingThrow(
                        AssertionError.class,
                        () ->
                                origin.noopTo()
                                        .reach(
                                                Outcome.enter(destination)
                                                        .and(destination.defaultState)
                                                        .withoutDefaultChild(
                                                                destination.defaultState)));
        assertTrue(error.getMessage(), error.getMessage().contains("is both skipped and entered"));
    }

    @Test
    public void testLeavingStation_exitsDefaultState() throws Throwable {
        StationWithDefaultState origin = hopOnTo(new StationWithDefaultState());

        PlainStation destination = new PlainStation();
        mTransitRule.runTransition(() -> origin.noopTo().arriveAt(destination));

        assertEquals(Phase.FINISHED, origin.defaultState.getPhase());
    }

    @Test
    public void testDeclareDefaultChild_preservesExplicitParent() throws Throwable {
        StationWithDefaultFacility station = new StationWithDefaultFacility();
        TestState childState = new TestState();
        childState.setParent(station.defaultFacility);
        station.declareDefaultChild(childState);

        hopOnTo(station);
        assertEquals(Phase.ACTIVE, childState.getPhase());
        assertSame(station.defaultFacility, childState.getParent());

        PlainStation destination = new PlainStation();
        mTransitRule.runTransition(() -> station.noopTo().arriveAt(destination));
        assertEquals(Phase.FINISHED, childState.getPhase());
    }

    @Test
    public void testDeclareDefaultChild_nonNewChild_throws() throws Throwable {
        StationWithDefaultState activeStation = hopOnTo(new StationWithDefaultState());
        PlainStation newStation = new PlainStation();

        assertThrows(
                AssertionError.class,
                () -> newStation.declareDefaultChild(activeStation.defaultState));
    }

    @Test
    public void testDeclareDefaultChild_station_throws() {
        PlainStation station = new PlainStation();
        PlainStation child = new PlainStation();
        assertThrows(AssertionError.class, () -> station.declareDefaultChild(child));
    }
}
