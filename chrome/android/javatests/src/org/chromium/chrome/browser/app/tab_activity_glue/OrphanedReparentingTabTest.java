// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.app.tab_activity_glue;

import android.app.Activity;
import android.content.res.Configuration;
import android.util.SparseArray;

import androidx.test.filters.MediumTest;
import androidx.test.runner.lifecycle.Stage;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ActivityStateListener;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.GracefulShutdownService;
import org.chromium.chrome.browser.app.tabmodel.AsyncTabParamsManagerSingleton;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.AsyncTabParams;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.ChromeTabbedActivityTestRule;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Tests that tabs parked in {@link AsyncTabParamsManagerSingleton} for an activity recreation are
 * destroyed when the recreation is abandoned. See crbug.com/591496936.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@DoNotBatch(reason = "Recreates and finishes activities")
@DisableIf.Device(DeviceFormFactor.AUTOMOTIVE)
public class OrphanedReparentingTabTest {
    @Rule
    public ChromeTabbedActivityTestRule mActivityTestRule = new ChromeTabbedActivityTestRule();

    private ChromeTabbedActivity mOldActivity;
    private Tab mTab;
    private final AtomicReference<Activity> mRecreatedActivity = new AtomicReference<>();
    private ActivityStateListener mFinishRecreatedActivityListener;

    @Before
    public void setUp() {
        mActivityTestRule.startMainActivityOnBlankPage();
        mOldActivity = mActivityTestRule.getActivity();
        mTab = mActivityTestRule.getActivityTab();
        // Finish the recreated activity as soon as it is created, before it can restore tabs.
        mFinishRecreatedActivityListener =
                (activity, newState) -> {
                    if (newState != ActivityState.CREATED
                            || activity == mOldActivity
                            || !(activity instanceof ChromeTabbedActivity)) {
                        return;
                    }
                    mRecreatedActivity.set(activity);
                    activity.finish();
                };
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ApplicationStatus.unregisterActivityStateListener(
                            mFinishRecreatedActivityListener);
                    // Never leak tabs into later tests, whatever the result.
                    SparseArray<AsyncTabParams> params =
                            AsyncTabParamsManagerSingleton.getInstance().getAsyncTabParams();
                    while (params.size() > 0) {
                        AsyncTabParams p = params.valueAt(0);
                        params.removeAt(0);
                        p.destroy();
                    }
                });
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.DESTROY_ORPHANED_REPARENTING_TABS)
    public void testRecreatedActivityFinishedBeforeRestore_destroysParkedTabs() {
        recreateAndFinishRecreatedActivity(/* alsoFinishOldActivity= */ false);

        Assert.assertEquals(
                "No tab should be left parked",
                List.of(),
                ThreadUtils.runOnUiThreadBlocking(this::parkedTabIds));
        Assert.assertTrue(
                "The parked tab should be destroyed",
                ThreadUtils.runOnUiThreadBlocking(mTab::isDestroyed));
    }

    @Test
    @MediumTest
    @DisableFeatures(ChromeFeatureList.DESTROY_ORPHANED_REPARENTING_TABS)
    public void testRecreatedActivityFinishedBeforeRestore_flagOff_leavesParkedTab() {
        recreateAndFinishRecreatedActivity(/* alsoFinishOldActivity= */ false);

        // Without the fix the tab stays parked. This also shows that the test does finish the
        // recreated activity before it adopts the tab, so the test above is meaningful.
        List<Integer> parked = ThreadUtils.runOnUiThreadBlocking(this::parkedTabIds);
        Assert.assertEquals(List.of(mTab.getId()), parked);
        Assert.assertFalse(ThreadUtils.runOnUiThreadBlocking(mTab::isDestroyed));
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.DESTROY_ORPHANED_REPARENTING_TABS)
    public void testOldActivityFinishedAfterParking_destroysParkedTabs() {
        recreateAndFinishRecreatedActivity(/* alsoFinishOldActivity= */ true);

        Assert.assertEquals(
                "No tab should be left parked",
                List.of(),
                ThreadUtils.runOnUiThreadBlocking(this::parkedTabIds));
        Assert.assertTrue(
                "The parked tab should be destroyed",
                ThreadUtils.runOnUiThreadBlocking(mTab::isDestroyed));
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.DESTROY_ORPHANED_REPARENTING_TABS)
    public void testOrphanedTabNeedingSlowShutdown_startsGracefulShutdown() throws Exception {
        // An unload handler makes FastShutdownIfPossible() fail, so the tab needs a slow shutdown.
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                mTab.getWebContents(), "window.addEventListener('unload', () => {});");
        // The parked tab is the only tab, and the tab models skip parked tabs, so only the status
        // of the orphaned tab can start the graceful shutdown.
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Tab.Android.GracefulShutdownStatus",
                                GracefulShutdownService.Status.LAUNCH_ATTEMPTED)
                        // The service may also record its own progress asynchronously.
                        .allowExtraRecords("Tab.Android.GracefulShutdownStatus")
                        .build();

        recreateAndFinishRecreatedActivity(/* alsoFinishOldActivity= */ false);

        watcher.assertExpected();
        Assert.assertTrue(
                "The parked tab should be destroyed",
                ThreadUtils.runOnUiThreadBlocking(mTab::isDestroyed));
    }

    /**
     * Triggers a density-change recreation of the old activity, finishes the recreated activity as
     * soon as it is created, and waits until the activities involved are destroyed.
     */
    private void recreateAndFinishRecreatedActivity(boolean alsoFinishOldActivity) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ApplicationStatus.registerStateListenerForAllActivities(
                            mFinishRecreatedActivityListener);
                    Configuration newConfig =
                            new Configuration(mOldActivity.getSavedConfigurationForTesting());
                    newConfig.densityDpi += 20;
                    mOldActivity.performOnConfigurationChanged(newConfig);
                    Assert.assertEquals(
                            "The tab should be parked for the recreation",
                            List.of(mTab.getId()),
                            parkedTabIds());
                    if (alsoFinishOldActivity) mOldActivity.finish();
                });

        ApplicationTestUtils.waitForActivityState(mOldActivity, Stage.DESTROYED);
        if (!alsoFinishOldActivity) {
            CriteriaHelper.pollUiThread(
                    () -> mRecreatedActivity.get() != null, "The activity should be recreated");
        }
        Activity recreated = mRecreatedActivity.get();
        if (recreated != null) {
            ApplicationTestUtils.waitForActivityState(recreated, Stage.DESTROYED);
        }
    }

    private List<Integer> parkedTabIds() {
        SparseArray<AsyncTabParams> params =
                AsyncTabParamsManagerSingleton.getInstance().getAsyncTabParams();
        List<Integer> ids = new ArrayList<>();
        for (int i = 0; i < params.size(); i++) {
            if (params.valueAt(i).getTabToReparent() != null) ids.add(params.keyAt(i));
        }
        return ids;
    }
}
