// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.settings.search;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.view.View;

import androidx.annotation.Nullable;
import androidx.test.filters.SmallTest;
import androidx.test.runner.lifecycle.ActivityLifecycleMonitorRegistry;
import androidx.test.runner.lifecycle.Stage;

import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.settings.ChromeBaseSettingsFragment;
import org.chromium.chrome.browser.settings.MultiColumnSettings;
import org.chromium.chrome.browser.settings.SettingsActivityInterface;
import org.chromium.chrome.browser.settings.SettingsTestRule;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;

import java.util.concurrent.atomic.AtomicReference;

/** Tests for the Search in Settings. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class SettingsSearchCoordinatorTest {
    @Rule public SettingsTestRule<?> mSettingsTestRule = new SettingsTestRule<>(null);

    @After
    public void tearDown() {
        // Get the activity's profile before finishing it, then clear the recent searches it saved.
        Profile profile = ThreadUtils.runOnUiThreadBlocking(this::getActivityProfile);
        mSettingsTestRule.finishActivity();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (profile != null) {
                        RecentSearchQueue.deleteDiskData(profile);
                    }
                    RecentSearchQueue.resetForTesting();
                });
    }

    private @Nullable Profile getActivityProfile() {
        if (!(mSettingsTestRule.getActivity() instanceof SettingsActivityInterface activity)) {
            return null;
        }
        return activity.getMainFragment() instanceof ChromeBaseSettingsFragment fragment
                ? fragment.getProfile()
                : null;
    }

    private @Nullable SettingsActivityInterface getSettingsActivity() {
        for (Activity a :
                ActivityLifecycleMonitorRegistry.getInstance()
                        .getActivitiesInStage(Stage.RESUMED)) {
            if (a instanceof SettingsActivityInterface settingsActivity) {
                if (!a.isDestroyed() && !a.isFinishing()) {
                    return settingsActivity;
                }
            }
        }
        return null;
    }

    private @Nullable SettingsSearchCoordinator getSearchCoordinator() {
        SettingsActivityInterface settingsActivity = getSettingsActivity();
        if (settingsActivity == null) return null;
        return (SettingsSearchCoordinator) settingsActivity.getSearchCoordinator();
    }

    private SettingsActivityInterface waitForSettingsActivity() {
        final AtomicReference<SettingsActivityInterface> activityRef = new AtomicReference<>();
        CriteriaHelper.pollUiThread(
                () -> {
                    SettingsActivityInterface activity = getSettingsActivity();
                    if (activity == null) return false;
                    activityRef.set(activity);
                    return true;
                });
        return activityRef.get();
    }

    private void performSearch(String query) throws Exception {
        var resultDisplayHelper = new CallbackHelper();
        int callCount = resultDisplayHelper.getCallCount();
        CriteriaHelper.pollUiThread(
                () -> {
                    try {
                        SettingsSearchCoordinator searchCoordinator = getSearchCoordinator();
                        if (searchCoordinator == null
                                || searchCoordinator.findViewById(R.id.search_box) == null) {
                            return false;
                        }

                        searchCoordinator.enterSearchState(/* isRestored= */ false);
                        searchCoordinator.performSearch(
                                query,
                                (results) -> {
                                    searchCoordinator.displayResultsFragment(results);
                                    resultDisplayHelper.notifyCalled();
                                });
                        return true;
                    } catch (IllegalStateException e) {
                        return false; // FragmentManager destroyed during enterSearchState
                    }
                });

        resultDisplayHelper.waitForCallback(callCount);

        // In single-column mode, SlidingPaneLayout intercepts taps on the detail pane until it has
        // fully slid open, which would swallow clicks on the search results.
        CriteriaHelper.pollUiThread(
                () -> {
                    MultiColumnSettings multiColumnSettings =
                            (MultiColumnSettings) getSettingsActivity().getMultiColumnSettings();
                    return multiColumnSettings.isLayoutOpen();
                });
    }

    @Test
    @SmallTest
    public void testBasicSearch() throws Exception {
        mSettingsTestRule.startSettingsActivity();

        CallbackHelper callbackHelper = new CallbackHelper();
        CriteriaHelper.pollUiThread(
                () -> {
                    SettingsSearchCoordinator searchCoordinator = getSearchCoordinator();
                    if (searchCoordinator == null
                            || searchCoordinator.findViewById(R.id.search_box) == null) {
                        return false;
                    }

                    try {
                        searchCoordinator.enterSearchState(/* isRestored= */ false);
                        searchCoordinator.performSearch(
                                "a",
                                (results) -> {
                                    assertFalse(results.getItems().isEmpty());
                                    callbackHelper.notifyCalled();
                                });
                        return true;
                    } catch (IllegalStateException e) {
                        return false; // FragmentManager destroyed during enterSearchState
                    }
                });

        callbackHelper.waitForCallback(0);
    }

    @Test
    @SmallTest
    public void testRecentSearchIsRestored() throws Throwable {
        mSettingsTestRule.startSettingsActivity();
        SettingsActivityInterface activity = waitForSettingsActivity();
        SettingsSearchCoordinator searchCoordinator =
                (SettingsSearchCoordinator) activity.getSearchCoordinator();
        assertFalse(
                ThreadUtils.runOnUiThreadBlocking(
                        searchCoordinator::hasRecentSearchEntriesForTesting));

        // Search for 'Privacy Guide'.
        int titleId = R.string.privacy_guide_pref_title;
        String query = activity.getString(titleId);
        performSearch(query);
        onView(withText(titleId)).perform(click());
        assertTrue(
                ThreadUtils.runOnUiThreadBlocking(
                        searchCoordinator::hasRecentSearchEntriesForTesting));

        mSettingsTestRule.getActivity().finish();
        ApplicationTestUtils.waitForActivityState(mSettingsTestRule.getActivity(), Stage.DESTROYED);

        // Verify that recent search is restored from disk after restarting the settings.
        mSettingsTestRule.startSettingsActivity();
        SettingsActivityInterface activity2 = waitForSettingsActivity();
        SettingsSearchCoordinator searchCoordinator2 =
                (SettingsSearchCoordinator) activity2.getSearchCoordinator();
        CriteriaHelper.pollUiThread(searchCoordinator2::hasRecentSearchEntriesForTesting);
    }

    @Test
    @SmallTest
    public void testHistograms_clickedResult() throws Exception {
        mSettingsTestRule.startSettingsActivity();
        SettingsActivityInterface activity = waitForSettingsActivity();
        var histograms =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return HistogramWatcher.newSingleRecordWatcher(
                                    "Settings.Search.ExitReason",
                                    SettingsSearchCoordinator.ExitReason.CLICKED_RESULT);
                        });

        // Search for 'Privacy Guide' and click the result -> emit "clicked-result"
        int titleId = R.string.privacy_guide_pref_title;
        String query = activity.getString(titleId);
        performSearch(query);
        onView(withText(titleId)).perform(click());
        histograms.pollInstrumentationThreadUntilSatisfied();

        // Invoke OS back to get back to search UI, and perform a new search. But exit search
        // without cliking the results -> emit "abandoned-results"
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SettingsSearchCoordinator searchCoordinator = getSearchCoordinator();
                    searchCoordinator.handleBackAction();
                });
        performSearch("address");
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var histograms2 =
                            HistogramWatcher.newSingleRecordWatcher(
                                    "Settings.Search.ExitReason",
                                    SettingsSearchCoordinator.ExitReason.ABANDONED_RESULTS);
                    getSearchCoordinator().exitSearchState();
                    histograms2.assertExpected();
                });
    }

    @Test
    @SmallTest
    public void testHistograms_abandonedResults() throws Exception {
        mSettingsTestRule.startSettingsActivity();
        SettingsActivityInterface activity = waitForSettingsActivity();

        var histograms =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return HistogramWatcher.newSingleRecordWatcher(
                                    "Settings.Search.ExitReason",
                                    SettingsSearchCoordinator.ExitReason.ABANDONED_RESULTS);
                        });

        // Search for 'Privacy Guide'.
        int titleId = R.string.privacy_guide_pref_title;
        String query = activity.getString(titleId);
        performSearch(query);

        // Do not click on search results but just exit -> emit "abandoned-results"
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    getSearchCoordinator().exitSearchState();
                    histograms.assertExpected();
                });
    }

    @Test
    @SmallTest
    public void testHistograms_abandonedNoResults() throws Exception {
        mSettingsTestRule.startSettingsActivity();
        SettingsActivityInterface activity = waitForSettingsActivity();

        var histograms =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return HistogramWatcher.newSingleRecordWatcher(
                                    "Settings.Search.ExitReason",
                                    SettingsSearchCoordinator.ExitReason.ABANDONED_NORESULTS);
                        });
        performSearch("xzvfl"); // search returns no results for this gibberish

        // Just exit when there's no result -> emit "abandoned-no-results"
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    getSearchCoordinator().exitSearchState();
                    histograms.assertExpected();
                });
    }

    @Test
    @SmallTest
    public void testFindViewById() {
        mSettingsTestRule.startSettingsActivity();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    SettingsSearchCoordinator searchCoordinator = getSearchCoordinator();
                    assertNotNull(searchCoordinator);
                    assertNotNull(searchCoordinator.findViewById(R.id.action_bar));
                    assertNotNull(searchCoordinator.findViewById(R.id.app_bar_layout));
                    assertNull(searchCoordinator.findViewById(View.NO_ID));
                });
    }

    @Test
    @SmallTest
    public void testEnterSearchStateDoesNotCrash() {
        mSettingsTestRule.startSettingsActivity();
        SettingsActivityInterface activity = waitForSettingsActivity();
        SettingsSearchCoordinator searchCoordinator =
                (SettingsSearchCoordinator) activity.getSearchCoordinator();
        assertNotNull(searchCoordinator);

        // Search UI creation is asynchronous, so wait for the search box to be inflated.
        CriteriaHelper.pollUiThread(() -> searchCoordinator.findViewById(R.id.search_box) != null);

        // Verify enterSearchState completes without throwing IllegalStateException.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    searchCoordinator.enterSearchState(/* isRestored= */ false);
                });
    }
}
