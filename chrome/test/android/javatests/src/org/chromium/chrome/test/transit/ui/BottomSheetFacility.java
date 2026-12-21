// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.ui;

import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParent;

import static org.chromium.base.test.transit.ViewSpec.viewSpec;
import static org.chromium.build.NullUtil.assertNonNull;

import android.view.View;

import org.hamcrest.Matcher;

import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.ConditionWithResult;
import org.chromium.base.test.transit.Element;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.Station;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;

import java.util.Arrays;

/**
 * Facility for a Bottom Sheet hosted in a {@link ChromeActivity}.
 *
 * <p>Waits for {@code R.id.sheet_container} and {@code R.id.bottom_sheet} to be displayed and for
 * {@link BottomSheetController} to settle in one of the expected {@link SheetState}s on entry, and
 * to settle in {@link SheetState#HIDDEN} on exit unless replaced by another {@link
 * BottomSheetFacility}.
 *
 * <p>When replacing one {@link BottomSheetFacility} with another via {@code replaceFacility()}, the
 * destination should differ in expected {@link SheetState} or declare content-specific views or
 * conditions; otherwise all enter conditions are already fulfilled during pre-check.
 *
 * @param <HostStationT> the type of station this is scoped to.
 */
@NullMarked
public class BottomSheetFacility<HostStationT extends Station<? extends ChromeActivity>>
        extends Facility<HostStationT> {
    private static final String BOTTOM_SHEET_CONTROLLER_ELEMENT_ID = "BSC/BottomSheetController";

    /** Container view ({@code R.id.sheet_container}) hosting the bottom sheet. */
    public final ViewElement<View> bottomSheetElement;

    /** The bottom sheet view itself ({@code R.id.bottom_sheet}), requiring at least 1% visible. */
    public final ViewElement<View> bottomSheetViewElement;

    public final Element<BottomSheetController> bottomSheetControllerElement;

    private final @SheetState int[] mExpectedStates;

    /**
     * Expects the bottom sheet to settle in {@link SheetState#HALF} or {@link SheetState#FULL}.
     *
     * <p>Prefer this default unless specifically asserting {@link SheetState#PEEK} or {@link
     * SheetState#FULL}, because sheets with {@code WRAP_CONTENT} or short/desktop viewports promote
     * {@link SheetState#HALF} to {@link SheetState#FULL}.
     */
    public BottomSheetFacility() {
        this(SheetState.HALF, SheetState.FULL);
    }

    /**
     * Expects the bottom sheet to settle in one of the given visible states ({@link
     * SheetState#PEEK}, {@link SheetState#HALF}, or {@link SheetState#FULL}).
     *
     * @param firstExpectedState First expected visible {@link SheetState}.
     * @param otherExpectedStates Additional expected visible {@link SheetState}s (no duplicates).
     */
    public BottomSheetFacility(
            @SheetState int firstExpectedState, @SheetState int... otherExpectedStates) {
        mExpectedStates =
                BottomSheetStateCondition.validateVisibleStates(
                        firstExpectedState, otherExpectedStates);
        bottomSheetElement = declareView(withId(R.id.sheet_container));
        bottomSheetViewElement =
                declareView(
                        viewSpec(
                                withId(R.id.bottom_sheet),
                                withParent(withId(R.id.sheet_container))),
                        ViewElement.displayingAtLeastOption(1));
        bottomSheetControllerElement = declareElement(new BottomSheetControllerElement());
    }

    /** Declares a {@link ViewElement} that is a descendant of {@link #bottomSheetElement}. */
    @SafeVarargs
    public final ViewElement<View> declareDescendantView(Matcher<View>... viewMatchers) {
        return declareView(bottomSheetElement.descendant(viewMatchers));
    }

    /** Declares a typed {@link ViewElement} that is a descendant of {@link #bottomSheetElement}. */
    @SafeVarargs
    public final <ViewT extends View> ViewElement<ViewT> declareDescendantView(
            Class<ViewT> viewClass, Matcher<View>... viewMatchers) {
        return declareView(bottomSheetElement.descendant(viewClass, viewMatchers));
    }

    /**
     * Press the system back button to dismiss a back-dismissible bottom sheet to {@link
     * SheetState#HIDDEN}.
     *
     * <p>Only use this for sheets where system back dismisses the sheet completely (not {@link
     * SheetState#PEEK} sheets, sheets where back collapses to {@link SheetState#PEEK}, or sheets
     * where back navigates internally). In multi-window environments with more than one resumed
     * Activity, {@link #pressBackTo()} targets whichever window currently has focus.
     */
    public void dismiss() {
        for (@SheetState int state : mExpectedStates) {
            if (state == SheetState.PEEK) {
                throw new IllegalStateException(
                        "dismiss() via system back does not dismiss a SheetState.PEEK bottom"
                                + " sheet");
            }
        }
        pressBackTo().exitFacility();
    }

    private class BottomSheetControllerElement extends Element<BottomSheetController> {
        private BottomSheetControllerElement() {
            super(BOTTOM_SHEET_CONTROLLER_ELEMENT_ID);
        }

        private @Nullable ChromeActivity getHostActivity() {
            assert mHostStation != null : "BottomSheetFacility must be bound to a host Station";
            return assertNonNull(mHostStation.getActivityElement()).get();
        }

        @Override
        public ConditionWithResult<BottomSheetController> createEnterCondition() {
            return BottomSheetStateCondition.forStates(
                    this::getHostActivity,
                    mExpectedStates[0],
                    Arrays.copyOfRange(mExpectedStates, 1, mExpectedStates.length));
        }

        @Override
        public Condition createExitCondition() {
            return BottomSheetStateCondition.forHidden(this::getHostActivity);
        }
    }
}
