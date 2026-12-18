// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.profiles;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.test.transit.Condition.whether;

import android.app.Activity;
import android.os.Build.VERSION_CODES;

import androidx.test.filters.LargeTest;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.TransitAsserts;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.multiwindow.MultiInstanceOrchestratorFactory;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.MultiProfileCleanupRule;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.concurrent.atomic.AtomicBoolean;

/** Public Transit test for opening a second Chrome window in a secondary profile. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@MinAndroidSdkLevel(
        value = VERSION_CODES.S,
        reason = "Multi-instance singleInstancePerTask requires API 31+")
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class MultiProfileWindowTest {
    @Rule(order = 0)
    public FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule(order = 1)
    public MultiProfileCleanupRule mMultiProfileCleanupRule = new MultiProfileCleanupRule();

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    public void testOpenSecondWindowInNewProfile() {
        openAndVerifySecondWindowInNewProfile();
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    public void testSecondaryProfileCleanedUpBetweenBatchedTests() {
        openAndVerifySecondWindowInNewProfile();
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    @DisabledTest(message = "crbug.com/598556104")
    public void testFocusExistingWindowOrCreateNewForProfile() {
        WebPageStation firstWindow = mCtaTestRule.startOnBlankPage();
        RegularNewTabPageStation secondWindow =
                firstWindow.openNewWindowInNewProfileFast("Secondary");
        TransitAsserts.assertInDifferentTasks(firstWindow, secondWindow);
        CriteriaHelper.pollUiThread(
                () ->
                        secondWindow.getActivity().getWindow().getDecorView().hasWindowFocus()
                                && !firstWindow
                                        .getActivity()
                                        .getWindow()
                                        .getDecorView()
                                        .hasWindowFocus(),
                "Window focus did not transfer from firstWindow to secondWindow");

        Profile firstProfile = firstWindow.getOriginalProfile();
        Profile secondProfile = secondWindow.getOriginalProfile();

        // Switching back to the first profile should bring its existing window to the front
        // without opening a third ChromeTabbedActivity.
        AtomicBoolean focusedExisting = new AtomicBoolean();
        secondWindow
                .runOnUiThreadTo(
                        () ->
                                focusedExisting.set(
                                        MultiInstanceOrchestratorFactory.getInstance()
                                                .focusExistingWindowOrCreateNewForProfile(
                                                        secondWindow.getActivity(),
                                                        firstProfile,
                                                        NewWindowAppSource.ACCOUNT_MENU)))
                .waitFor(
                        SimpleConditions.instrumentationThreadCondition(
                                "First profile window regained focus",
                                firstWindow.getActivityElement(),
                                activity ->
                                        whether(
                                                activity.getWindow()
                                                        .getDecorView()
                                                        .hasWindowFocus())));
        assertTrue(focusedExisting.get());
        assertEquals(2, countRunningTabbedActivities());

        // Closing the secondary profile's window and switching to it again should create a new
        // window for that profile.
        secondWindow.finishActivity();
        AtomicBoolean createdNew = new AtomicBoolean();
        CtaPageStation reopenedSecondWindow =
                firstWindow
                        .runOnUiThreadTo(
                                () ->
                                        createdNew.set(
                                                MultiInstanceOrchestratorFactory.getInstance()
                                                        .focusExistingWindowOrCreateNewForProfile(
                                                                firstWindow.getActivity(),
                                                                secondProfile,
                                                                NewWindowAppSource.ACCOUNT_MENU)))
                        .reach(CtaPageStation.newGenericBuilder().inNewWindow(secondProfile));
        assertTrue(createdNew.get());
        TransitAsserts.assertInDifferentTasks(firstWindow, reopenedSecondWindow);
        TransitAsserts.assertFinalDestinations(firstWindow, reopenedSecondWindow);
    }

    private static int countRunningTabbedActivities() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    int count = 0;
                    for (Activity activity : ApplicationStatus.getRunningActivities()) {
                        if (activity instanceof ChromeTabbedActivity) {
                            count++;
                        }
                    }
                    return count;
                });
    }

    private void openAndVerifySecondWindowInNewProfile() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (ProfileManager.isInitialized()) {
                        assertEquals(
                                ProfileManager.DEFAULT_PROFILE_BASE_NAME,
                                ProfileManager.getLastUsedProfileBaseName());
                        assertEquals(
                                1,
                                ProfileAttributesStorage.get().getAllProfilesAttributes().size());
                    }
                });
        WebPageStation firstWindow = mCtaTestRule.startOnBlankPage();
        RegularNewTabPageStation secondWindow =
                firstWindow.openNewWindowInNewProfileFast("Secondary");

        TransitAsserts.assertInDifferentTasks(firstWindow, secondWindow);
        TransitAsserts.assertFinalDestinations(firstWindow, secondWindow);

        Profile firstProfile = firstWindow.getOriginalProfile();
        Profile secondProfile = secondWindow.getOriginalProfile();
        assertNotEquals(firstProfile, secondProfile);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertTrue(firstProfile.isInitialProfile());
                    assertFalse(secondProfile.isInitialProfile());
                    assertEquals(secondProfile, secondWindow.getTab().getProfile());
                    assertEquals(
                            2, ProfileAttributesStorage.get().getAllProfilesAttributes().size());
                });
    }
}
