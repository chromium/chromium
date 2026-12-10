// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit;

import android.app.Activity;

import androidx.test.runner.lifecycle.Stage;

import org.junit.rules.ExternalResource;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.TrafficControl;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;

import java.util.ArrayList;
import java.util.List;

/**
 * Closes non-Default-profile Activities and schedules all secondary profiles for deletion after
 * each test, allowing multiprofile tests (e.g. using {@code openNewWindowInNewProfileFast}) to run
 * with {@code @Batch(Batch.PER_CLASS)}. Assumes the batch starts on the initial ("Default") profile
 * (not {@code --profile-directory=<non-Default>}).
 *
 * <p>Android does not unload regular {@code Profile}s before process exit, so deleted profiles
 * remain in memory (and in {@link ProfileManager#getLoadedProfiles()}) until the batch ends, and
 * their directories remain on disk until app data is cleared. Each subsequent {@code
 * createMultiProfileAsync} call still gets a fresh directory.
 *
 * <p>Works standalone or alongside activity test rules (leaving initial-profile {@link
 * ChromeTabbedActivity} instances open and closing all other Activities). When paired with an
 * activity test rule, give this rule a higher {@code @Rule(order = ...)} so cleanup runs before the
 * activity rule's teardown.
 */
@NullMarked
public class MultiProfileCleanupRule extends ExternalResource {
    @Override
    protected void after() {
        // DeleteProfileHelper does not close Android windows yet (crbug.com/586893824), so close
        // everything except ChromeTabbedActivities bound to the initial profile first. For
        // already-finishing ChromeTabbedActivities, skip cleanup (their window ID may already have
        // been reassigned to a kept window) and just wait for destruction.
        List<Activity> activitiesToClose = new ArrayList<>();
        List<Activity> finishingActivities = new ArrayList<>();
        boolean shouldCleanUp =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            if (!ProfileManager.isInitialized()
                                    || !ChromeFeatureList.isEnabled(
                                            ChromeFeatureList.ANDROID_MULTIPROFILE)) {
                                return false;
                            }
                            for (Activity activity : ApplicationStatus.getRunningActivities()) {
                                if (activity instanceof ChromeTabbedActivity cta
                                        && cta.isActivityFinishingOrDestroyed()) {
                                    finishingActivities.add(cta);
                                } else if (!isInitialProfileTabbedActivity(activity)) {
                                    activitiesToClose.add(activity);
                                }
                            }
                            return true;
                        });
        if (!shouldCleanUp) return;

        TrafficControl.hopOffActivities(activitiesToClose);
        TrafficControl.hopOffActivities(finishingActivities);
        BaseCtaTransitTestRule.finishActivitiesWithCleanup(activitiesToClose);
        for (Activity activity : finishingActivities) {
            ApplicationTestUtils.waitForActivityState(activity, Stage.DESTROYED);
        }
        CriteriaHelper.pollUiThread(
                ProfileManager::deleteSecondaryProfilesForTesting,
                "Timed out waiting for secondary profiles to be deleted",
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    private static boolean isInitialProfileTabbedActivity(Activity activity) {
        if (!(activity instanceof ChromeTabbedActivity cta)) {
            return false;
        }
        ProfileProvider provider = cta.getProfileProviderSupplier().get();
        return provider != null && provider.getOriginalProfile().isInitialProfile();
    }
}
