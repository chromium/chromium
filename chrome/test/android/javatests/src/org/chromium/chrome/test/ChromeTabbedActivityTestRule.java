// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test;

import android.app.ActivityOptions;
import android.content.Intent;
import android.os.Bundle;
import android.provider.Browser;
import android.text.TextUtils;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.runner.lifecycle.Stage;

import org.junit.Assert;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.password_manager.PasswordManagerTestHelper;

/** Custom ActivityTestRule for tests using ChromeTabbedActivity */
public class ChromeTabbedActivityTestRule extends ChromeActivityTestRule<ChromeTabbedActivity> {
    private static final String TAG = "ChromeTabbedATR";

    /**
     * @deprecated use ChromeTransitTestRules instead.
     */
    @Deprecated
    public ChromeTabbedActivityTestRule() {
        super(ChromeTabbedActivity.class);
    }

    private Bundle noAnimationLaunchOptions() {
        return ActivityOptions.makeCustomAnimation(getActivity(), 0, 0).toBundle();
    }

    public void resumeMainActivityFromLauncher() throws Exception {
        Assert.assertNotNull(getActivity());
        int state = ApplicationStatus.getStateForActivity(getActivity());
        Assert.assertTrue(
                "Activity should be STOPPED or PAUSED before resuming, but state is " + state,
                state == ActivityState.STOPPED || state == ActivityState.PAUSED);

        launchMainActivityFromLauncher();
    }

    /**
     * Simulates launching the main activity from the Android launcher by firing its launch intent.
     *
     * <p>This brings the activity to the foreground and waits for it to reach the RESUMED state.
     * Because it does not assert the prior lifecycle state, it is particularly useful for scenarios
     * where the activity is already in the foreground but needs to be expanded (e.g., expanding
     * from a Picture-in-Picture window).
     */
    public void launchMainActivityFromLauncher() throws Exception {
        Assert.assertNotNull(getActivity());

        Intent launchIntent =
                getActivity()
                        .getPackageManager()
                        .getLaunchIntentForPackage(getActivity().getPackageName());
        launchIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        launchIntent.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP);
        getActivity().startActivity(launchIntent, noAnimationLaunchOptions());
        ApplicationTestUtils.waitForActivityState(getActivity(), Stage.RESUMED);
    }

    /** Simulates starting Main Activity from launcher, blocks until it is started. */
    public void startMainActivityFromLauncher() {
        startMainActivityWithURL(null);
    }

    /**
     * Starts the Main activity on the specified URL. Passing a null URL ensures the default page is
     * loaded, which is the NTP with a new profile .
     */
    public void startMainActivityWithURL(String url) {
        // Only launch Chrome.
        Intent intent =
                new Intent(TextUtils.isEmpty(url) ? Intent.ACTION_MAIN : Intent.ACTION_VIEW);
        intent.addCategory(Intent.CATEGORY_LAUNCHER);
        startMainActivityFromIntent(intent, url);
    }

    /**
     * Starts the Main activity on the specified URL. Passing a null URL ensures the default page is
     * loaded, which is the NTP with a new profile .
     */
    public void startMainActivityWithTrustedURL(String url) {
        Assert.assertFalse(TextUtils.isEmpty(url));
        // Only launch Chrome.
        Intent intent = new Intent(Intent.ACTION_VIEW);
        prepareUrlIntent(intent, url);
        IntentUtils.addTrustedIntentExtras(intent);
        startMainActivityFromIntent(intent, url);
    }

    /**
     * Starts the Main activity and open a blank page. This is faster and less flakiness-prone than
     * starting on the NTP.
     */
    public void startMainActivityOnBlankPage() {
        startMainActivityWithURL("about:blank");
    }

    /** Starts the Main activity on a blank page in incognito mode. */
    public void startMainActivityOnIncognitoBlankPage() {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.addCategory(Intent.CATEGORY_LAUNCHER);
        intent.putExtra(BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, true);
        prepareUrlIntent(intent, "about:blank");
        intent.putExtra(
                Browser.EXTRA_APPLICATION_ID,
                ApplicationProvider.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        startMainActivityFromIntent(intent, "about:blank");
    }

    /**
     * Starts the Main activity using the passed intent, and using the specified URL. This method
     * waits for DEFERRED_STARTUP to fire as well as a subsequent idle-sync of the main looper
     * thread, and the initial tab must either complete its load or it must crash before this method
     * will return.
     */
    public void startMainActivityFromIntent(Intent intent, String url) {
        // Sets up password store. This fakes the Google Play Services password store for
        // integration tests.
        PasswordManagerTestHelper.setUpGmsCoreFakeBackends();
        prepareUrlIntent(intent, url);
        startActivityCompletely(intent);
        if (!getActivity().isInOverviewMode()) {
            waitForFirstFrame();
        }
    }

    @Override
    public void waitForActivityCompletelyLoaded() {
        CriteriaHelper.pollUiThread(
                () -> getActivity().getActivityTab() != null || getActivity().isInOverviewMode(),
                "Tab never selected/initialized and no overview page is showing.");

        if (!getActivity().isInOverviewMode()) {
            super.waitForActivityCompletelyLoaded();
        } else {
            Assert.assertTrue(waitForDeferredStartup());
            ensureActivityFocused(getActivity());
        }
    }

    /**
     * Opens a new incognito window from the app menu.
     *
     * <p>This method will return when the new incognito window is opened and its tab becomes
     * active.
     *
     * @deprecated Please prefer public transit APIs when possible.
     * @return The {@link ChromeTabbedActivity} for the incognito window.
     */
    public ChromeTabbedActivity newIncognitoWindowFromMenu() {
        assert IncognitoUtils.shouldOpenIncognitoAsWindow()
                : "This method shouldn't be called when we shouldn't open incognito windows";

        // ChromeTriggers is in chrome_java_transit, which this target can't depend on.
        boolean handled =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                getActivity()
                                        .onMenuOrKeyboardAction(
                                                R.id.new_incognito_window_menu_id,
                                                /* fromMenu= */ true));
        Assert.assertTrue("Could not open a new incognito window from the menu handler.", handled);

        // Use an array of one element to capture the ChromeTabbedActivity in the lambda below.
        // This is because we need something that's effectively final.
        ChromeTabbedActivity[] chromeTabbedActivities = new ChromeTabbedActivity[1];
        CriteriaHelper.pollUiThread(
                () -> {
                    for (var activity : ApplicationStatus.getRunningActivities()) {
                        if (!(activity instanceof ChromeTabbedActivity chromeTabbedActivity)) {
                            continue;
                        }
                        if (!chromeTabbedActivity.isIncognitoWindow()) {
                            continue;
                        }

                        var tab = chromeTabbedActivity.getActivityTabProvider().get();
                        if (tab == null) {
                            continue;
                        }

                        if (tab.isActivated()) {
                            chromeTabbedActivities[0] = chromeTabbedActivity;
                            return true;
                        }
                    }

                    return false;
                });

        Log.d(TAG, "newIncognitoWindowFromMenu <<");
        return chromeTabbedActivities[0];
    }
}
