// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.browser_window;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.ui.browser_window.TopActivityFocusAndTopResumedMonitorCollection.FOCUS_AND_TOP_RESUMED_SPLIT_DURATION_HISTOGRAM;
import static org.chromium.chrome.browser.ui.browser_window.TopActivityFocusAndTopResumedMonitorCollection.FOCUS_AND_TOP_RESUMED_SPLIT_STARTED_HISTOGRAM;

import android.app.Activity;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.tabmodel.SupportedProfileType;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.ui.browser_window.ChromeAndroidTask.ActivityScopedObjects;
import org.chromium.chrome.browser.ui.browser_window.TopActivityFocusAndTopResumedMonitorCollection.Monitor;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.display.DisplayAndroid;

import java.lang.ref.WeakReference;

/** Unit tests for {@link TopActivityFocusAndTopResumedMonitorCollection}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE)
public class TopActivityFocusAndTopResumedMonitorCollectionUnitTest {
    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    private static TopActivityFocusAndTopResumedMonitorCollection getCollection() {
        return TopActivityFocusAndTopResumedMonitorCollection.getInstance();
    }

    /**
     * Starts monitoring a top Activity on the given display that initially has neither focus nor
     * top-resumed.
     */
    private static Monitor startMonitoring(int displayId) {
        Activity activity = Robolectric.buildActivity(Activity.class).get();
        var display = mock(DisplayAndroid.class);
        when(display.getDisplayId()).thenReturn(displayId);
        var activityWindowAndroid = mock(ActivityWindowAndroid.class);
        when(activityWindowAndroid.getDisplay()).thenReturn(display);
        when(activityWindowAndroid.getActivity()).thenReturn(new WeakReference<>(activity));
        var lifecycleDispatcher = mock(ActivityLifecycleDispatcher.class);
        var activityScopedObjects =
                new ActivityScopedObjects(
                        activityWindowAndroid,
                        mock(TabModelSelector.class),
                        BrowserWindowType.NORMAL,
                        SupportedProfileType.REGULAR,
                        /* desktopWindowStateManager= */ null);

        getCollection().startMonitoring(activityScopedObjects, lifecycleDispatcher);

        var monitorCaptor = ArgumentCaptor.forClass(Monitor.class);
        verify(lifecycleDispatcher).register(monitorCaptor.capture());
        return monitorCaptor.getValue();
    }

    private static Monitor startMonitoring() {
        return startMonitoring(/* displayId= */ 0);
    }

    /** Starts monitoring a top Activity that is focused and top-resumed. */
    private Monitor startMonitoringFocusedAndTopResumed() {
        Monitor monitor = startMonitoring();
        monitor.onWindowFocusChanged(true);
        monitor.onTopResumedActivityChanged(true);
        mFakeTimeTestRule.advanceMillis(1);
        return monitor;
    }

    private static HistogramWatcher expectFocusAndTopResumedSplitDuration(int durationMs) {
        return HistogramWatcher.newBuilder()
                .expectBooleanRecord(FOCUS_AND_TOP_RESUMED_SPLIT_STARTED_HISTOGRAM, true)
                .expectIntRecord(FOCUS_AND_TOP_RESUMED_SPLIT_DURATION_HISTOGRAM, durationMs)
                .build();
    }

    /** The order observed on a normal window switch: top-resumed moves first, then focus. */
    @Test
    public void topResumedMovesBeforeFocus_recordsShortSplit() {
        Monitor a = startMonitoringFocusedAndTopResumed();
        Monitor b = startMonitoring();

        var watcher = expectFocusAndTopResumedSplitDuration(/* durationMs= */ 20);
        a.onTopResumedActivityChanged(false);
        b.onTopResumedActivityChanged(true);
        // B is top-resumed while A still has focus.
        assertTrue(getCollection().hasFocusAndTopResumedSplitForTesting());
        mFakeTimeTestRule.advanceMillis(20);
        a.onWindowFocusChanged(false);
        b.onWindowFocusChanged(true);

        watcher.assertExpected();
        assertFalse(getCollection().hasFocusAndTopResumedSplitForTesting());
    }

    @Test
    public void focusMovesBeforeTopResumed_recordsShortSplit() {
        Monitor a = startMonitoringFocusedAndTopResumed();
        Monitor b = startMonitoring();

        var watcher = expectFocusAndTopResumedSplitDuration(/* durationMs= */ 20);
        a.onWindowFocusChanged(false);
        b.onWindowFocusChanged(true);
        // B has focus while A is still top-resumed.
        assertTrue(getCollection().hasFocusAndTopResumedSplitForTesting());
        mFakeTimeTestRule.advanceMillis(20);
        a.onTopResumedActivityChanged(false);
        b.onTopResumedActivityChanged(true);

        watcher.assertExpected();
        assertFalse(getCollection().hasFocusAndTopResumedSplitForTesting());
    }

    /**
     * Mirrors the event sequence in the Chrome repro of crbug.com/585677760: A loses focus and
     * top-resumed when B is launched, B gets focus, and then A regains top-resumed. The split lasts
     * until B is no longer monitored.
     */
    @Test
    public void topResumedReturnsToUnfocusedActivity_recordsUntilStopMonitoring() {
        Monitor a = startMonitoringFocusedAndTopResumed();
        Monitor b = startMonitoring();

        var watcher = expectFocusAndTopResumedSplitDuration(/* durationMs= */ 30_000);
        a.onWindowFocusChanged(false);
        a.onTopResumedActivityChanged(false);
        // In the repro, A briefly regains focus and loses it again before B gets focus, hence the
        // back-to-back calls. Replay this focus flicker to check that it doesn't start a split:
        // no top Activity is top-resumed at this point.
        a.onWindowFocusChanged(true);
        a.onWindowFocusChanged(false);
        b.onWindowFocusChanged(true);
        assertFalse(getCollection().hasFocusAndTopResumedSplitForTesting());
        a.onTopResumedActivityChanged(true);
        assertTrue(getCollection().hasFocusAndTopResumedSplitForTesting());

        mFakeTimeTestRule.advanceMillis(30_000);
        getCollection().stopMonitoring(b.mActivityWindowAndroid);

        watcher.assertExpected();
        assertFalse(getCollection().hasFocusAndTopResumedSplitForTesting());
    }

    /** Same sequence as the repro, but with B on another display. */
    @Test
    public void topResumedReturnsToUnfocusedActivity_differentDisplays_doesNotRecord() {
        Monitor a = startMonitoringFocusedAndTopResumed();
        Monitor b = startMonitoring(/* displayId= */ 1);

        var watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(FOCUS_AND_TOP_RESUMED_SPLIT_STARTED_HISTOGRAM)
                        .expectNoRecords(FOCUS_AND_TOP_RESUMED_SPLIT_DURATION_HISTOGRAM)
                        .build();
        a.onWindowFocusChanged(false);
        a.onTopResumedActivityChanged(false);
        // The same focus flicker on A as in the repro; see
        // topResumedReturnsToUnfocusedActivity_recordsUntilStopMonitoring.
        a.onWindowFocusChanged(true);
        a.onWindowFocusChanged(false);
        b.onWindowFocusChanged(true);
        a.onTopResumedActivityChanged(true);

        watcher.assertExpected();
        assertFalse(getCollection().hasFocusAndTopResumedSplitForTesting());
    }

    @Test
    public void stopMonitoring_unregistersFromLifecycleDispatcher() {
        Monitor a = startMonitoring();

        getCollection().stopMonitoring(a.mActivityWindowAndroid);

        verify(a.mLifecycleDispatcher).unregister(a);
    }
}
