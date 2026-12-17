// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;

import android.os.Build;

import androidx.test.filters.MediumTest;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.test.transit.ConditionalState.Phase;
import org.chromium.base.test.transit.TrafficControl;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.multiwindow.MultiWindowTestHelper;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;

import java.util.List;

/** Instrumentation tests for Activity recreation in Public Transit. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@NullMarked
public class ActivityRecreationPublicTransitTest {
    @Rule
    public FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Test
    @MediumTest
    public void testRecreate_viaActivityRecreate() {
        WebPageStation page = mCtaTestRule.startOnBlankPage();
        ChromeTabbedActivity originalActivity = page.getActivity();

        WebPageStation recreatedPage =
                page.recreateActivityTo().reach(WebPageStation.newBuilder().inRecreatedActivity());
        ChromeTabbedActivity recreatedActivity = recreatedPage.getActivity();

        assertNotSame(originalActivity, recreatedActivity);
        assertEquals(
                ActivityState.DESTROYED, ApplicationStatus.getStateForActivity(originalActivity));
        assertEquals(originalActivity.getTaskId(), recreatedActivity.getTaskId());
        assertSame(recreatedActivity, mCtaTestRule.getActivity());
        assertEquals(List.of(recreatedPage), TrafficControl.getActiveStations());

        // Verify the returned Station can be used for further Public Transit transitions.
        RegularNewTabPageStation ntp = recreatedPage.openNewTabFast();
        assertSame(recreatedActivity, ntp.getActivity());
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.S)
    public void testRecreate_multiWindow_preservesOtherWindowAndOrder() {
        WebPageStation window1 = mCtaTestRule.startOnBlankPage();
        ChromeTabbedActivity activity1 = window1.getActivity();

        CtaPageStation window2 =
                MultiWindowTestHelper.createNewChromeTabbedActivityWindow(activity1);
        ChromeTabbedActivity activity2 = window2.getActivity();
        assertNotSame(activity1, activity2);
        assertEquals(List.of(window1, window2), TrafficControl.getActiveStations());

        // Recreate Window 2 (foreground): Window 1 stays ACTIVE and order is preserved.
        CtaPageStation recreatedWindow2 =
                window2.recreateActivityTo()
                        .reach(CtaPageStation.newGenericBuilder().inRecreatedActivity());
        ChromeTabbedActivity recreatedActivity2 = recreatedWindow2.getActivity();

        assertNotSame(activity2, recreatedActivity2);
        assertEquals(ActivityState.DESTROYED, ApplicationStatus.getStateForActivity(activity2));
        assertEquals(Phase.ACTIVE, window1.getPhase());
        assertEquals(List.of(window1, recreatedWindow2), TrafficControl.getActiveStations());
        assertSame(activity1, mCtaTestRule.getActivity());

        // Bring Window 1 to front and recreate it: Window 2 stays ACTIVE and Window 1 keeps
        // index 0 in TrafficControl.
        window1.bringWindowToFront();
        WebPageStation recreatedWindow1 =
                window1.recreateActivityTo()
                        .reach(WebPageStation.newBuilder().inRecreatedActivity());
        ChromeTabbedActivity recreatedActivity1 = recreatedWindow1.getActivity();

        assertNotSame(activity1, recreatedActivity1);
        assertEquals(ActivityState.DESTROYED, ApplicationStatus.getStateForActivity(activity1));
        assertEquals(Phase.ACTIVE, recreatedWindow2.getPhase());
        assertEquals(
                List.of(recreatedWindow1, recreatedWindow2), TrafficControl.getActiveStations());
        assertSame(recreatedActivity1, mCtaTestRule.getActivity());

        // Verify the untouched Window 2 Station is still usable.
        recreatedWindow2.bringWindowToFront();
        RegularNewTabPageStation window2Ntp = recreatedWindow2.openNewTabFast();
        assertSame(recreatedActivity2, window2Ntp.getActivity());
    }
}
