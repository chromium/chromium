// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.browser_controls;

import static org.chromium.build.NullUtil.assertNonNull;

import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.Outcome;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.toolbar.ToolbarFacility;

import java.util.function.Function;
import java.util.function.Supplier;

/**
 * The top browser controls in one state: their constraints and their physical offset.
 *
 * <p>Each state is a separate Facility; exit one and enter another when the controls move.
 */
@NullMarked
public class BrowserControlsFacility<HostStationT extends WebPageStation>
        extends Facility<HostStationT> {
    private final @Nullable @BrowserControlsState Integer mExpectedConstraints;
    private final Function<Supplier<@Nullable ChromeTabbedActivity>, Condition>
            mOffsetConditionFactory;

    private BrowserControlsFacility(
            String name,
            @Nullable @BrowserControlsState Integer expectedConstraints,
            Function<Supplier<@Nullable ChromeTabbedActivity>, Condition> offsetConditionFactory) {
        super(name);
        mExpectedConstraints = expectedConstraints;
        mOffsetConditionFactory = offsetConditionFactory;
    }

    /** The controls can be scrolled and are fully shown. */
    public static <T extends WebPageStation> BrowserControlsFacility<T> shown() {
        return new BrowserControlsFacility<>(
                "BrowserControlsShown",
                BrowserControlsState.BOTH,
                BrowserControlsOffsetCondition::shown);
    }

    /** The controls can be scrolled and are scrolled off. */
    public static <T extends WebPageStation> BrowserControlsFacility<T> scrolledOff() {
        return new BrowserControlsFacility<>(
                "BrowserControlsScrolledOff",
                BrowserControlsState.BOTH,
                BrowserControlsOffsetCondition::scrolledOff);
    }

    /** The controls scroll off, and |station|'s toolbar exits. */
    public static <T extends WebPageStation>
            Outcome<BrowserControlsFacility<T>> scrolledOffWithToolbar(T station) {
        return Outcome.enter(BrowserControlsFacility.<T>scrolledOff())
                .andExit(station.getToolbar());
    }

    /** The controls show again, replacing this state, and a new toolbar enters. */
    public Outcome<BrowserControlsFacility<HostStationT>> shownWithToolbar() {
        return replacedBy(BrowserControlsFacility.<HostStationT>shown()).and(new ToolbarFacility());
    }

    /**
     * The controls are fully shown and can't scroll off (min height equals height).
     *
     * <p>Constraints aren't checked: they are SHOWN in a desktop window, where AppHeaderCoordinator
     * locks the controls, and BOTH otherwise.
     */
    public static <T extends WebPageStation> BrowserControlsFacility<T> shownAndHeightSynced() {
        return new BrowserControlsFacility<>(
                "BrowserControlsShownAndHeightSynced",
                /* expectedConstraints= */ null,
                BrowserControlsOffsetCondition::shownAndHeightSynced);
    }

    @Override
    public void declareExtraElements() {
        Supplier<@Nullable ChromeTabbedActivity> activitySupplier =
                assertNonNull(mHostStation.getActivityElement());
        if (mExpectedConstraints != null) {
            declareEnterCondition(
                    new BrowserControlsStateCondition<>(
                            activitySupplier,
                            mHostStation.activityTabElement,
                            mExpectedConstraints));
        }
        declareEnterCondition(mOffsetConditionFactory.apply(activitySupplier));
    }
}
