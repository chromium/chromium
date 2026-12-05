// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;

import androidx.annotation.Nullable;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.Assert;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Outcome;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.ChromeTabbedActivity2;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabList;
import org.chromium.chrome.test.transit.page.BasePageStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.util.MenuUtils;
import org.chromium.content_public.browser.LoadUrlParams;

import java.util.List;

/** Utilities helper class for multi-window tests. */
public class MultiWindowTestHelper {
    /**
     * Creates a new {@link ChromeTabbedActivity2} with no {@link LoadUrlParams}.
     *
     * @param activity A current running activity that will handle the intent to start another
     *     activity.
     * @return The new {@link ChromeTabbedActivity2}.
     * @see #createSecondChromeTabbedActivityWindow(Activity)
     */
    public static ChromeTabbedActivity2 createSecondChromeTabbedActivity(Activity activity) {
        return createSecondChromeTabbedActivity(activity, null);
    }

    /**
     * Creates a new {@link ChromeTabbedActivity2}.
     *
     * <p>Enters a {@link CtaPageStation} in the new window and leaves it ACTIVE.
     *
     * @param activity A current running activity that will handle the intent to start another
     *     activity.
     * @param params {@link LoadUrlParams} used to create the launch intent. May be null if no
     *     params should be used when creating the activity.
     * @return The new {@link ChromeTabbedActivity2}.
     * @see #createSecondChromeTabbedActivityWindow(Activity)
     */
    public static ChromeTabbedActivity2 createSecondChromeTabbedActivity(
            Activity activity, @Nullable LoadUrlParams params) {
        return (ChromeTabbedActivity2)
                createSecondChromeTabbedActivityWindow(activity, params).getActivity();
    }

    /** Creates a {@link ChromeTabbedActivity2} and returns its active {@link CtaPageStation}. */
    public static CtaPageStation createSecondChromeTabbedActivityWindow(Activity activity) {
        return createSecondChromeTabbedActivityWindow(activity, null);
    }

    private static CtaPageStation createSecondChromeTabbedActivityWindow(
            Activity activity, @Nullable LoadUrlParams params) {
        // TODO(twellington): after there is test support for putting an activity into multi-window
        // mode, this should be changed to use the menu item for opening a new window.

        // Get the class name to use for the second ChromeTabbedActivity. This step is important
        // for initializing things in MultiWindowUtils.java.
        Class<? extends Activity> secondActivityClass =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                MultiWindowUtils.getInstance()
                                        .getOpenInOtherWindowActivity(activity));
        Assert.assertEquals(
                "ChromeTabbedActivity2 should be used as the 'open in other window' activity.",
                ChromeTabbedActivity2.class,
                secondActivityClass);

        // Create an intent and start the second ChromeTabbedActivity.
        Intent intent;
        if (params != null) {
            intent = new Intent(Intent.ACTION_VIEW, Uri.parse(params.getUrl()));
        } else {
            intent = new Intent();
        }

        MultiWindowUtils.setOpenInOtherWindowIntentExtras(intent, activity, secondActivityClass);
        return newWindow(/* isIncognito= */ false, /* allowSubclasses= */ true)
                .after(
                        Triggers.runTo(
                                () -> {
                                    MultiInstanceManager.onMultiInstanceModeStarted();
                                    activity.startActivity(intent);
                                }));
    }

    /**
     * Waits for an instance of ChromeTabbedActivity2 with a regular tab, and then waits until it's
     * resumed and its tab state is initialized.
     *
     * <p>Enters a {@link CtaPageStation} in that window and leaves it ACTIVE.
     */
    public static ChromeTabbedActivity2 waitForSecondChromeTabbedActivity() {
        return waitForSecondChromeTabbedActivity(/* isIncognito= */ false);
    }

    /**
     * Waits for an instance of ChromeTabbedActivity2, and then waits until it's resumed and its tab
     * state is initialized.
     *
     * <p>Enters a {@link CtaPageStation} in that window and leaves it ACTIVE.
     *
     * @param isIncognito Whether the active tab in the second window is incognito.
     */
    public static ChromeTabbedActivity2 waitForSecondChromeTabbedActivity(boolean isIncognito) {
        return (ChromeTabbedActivity2)
                newWindow(isIncognito, /* allowSubclasses= */ true).await().getActivity();
    }

    private static void waitUntilActivityResumed(final Activity activity) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            ApplicationStatus.getStateForActivity(activity),
                            Matchers.is(ActivityState.RESUMED));
                });
    }

    /**
     * Moves the given activity to the foreground so it can receive user input.
     *
     * @deprecated From a Station, use {@code Station#bringWindowToFront()} instead.
     */
    @Deprecated
    public static void moveActivityToFront(final Activity activity) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Context context = ContextUtils.getApplicationContext();
                    ActivityManager activityManager =
                            (ActivityManager) context.getSystemService(Context.ACTIVITY_SERVICE);
                    for (ActivityManager.AppTask task : activityManager.getAppTasks()) {
                        if (activity.getTaskId() == task.getTaskInfo().id) {
                            task.moveToFront();
                            break;
                        }
                    }
                });
        waitUntilActivityResumed(activity);
    }

    /**
     * Moves {@code tab} from {@code sourceActivity} to {@code destActivity}, bringing the latter to
     * front.
     *
     * <p>On Android S+, uses {@link MultiInstanceOrchestrator#moveTabsToWindowByIdChecked}. Before
     * S, uses the "Move to other window" menu item of {@code sourceActivity}, which moves its
     * current tab, so {@code tab} must be the current tab.
     *
     * @return a {@link TripBuilder} with the move as its trigger. Wait with it for the tab to be in
     *     {@code destActivity}, e.g. with {@code TabInModelCondition}.
     */
    public static TripBuilder moveTabToWindowTo(
            ChromeTabbedActivity sourceActivity, ChromeTabbedActivity destActivity, Tab tab) {
        if (MultiWindowUtils.isMultiInstanceApi31Enabled()) {
            int destWindowId = destActivity.getWindowId();
            return Triggers.runOnUiThreadTo(
                    () ->
                            MultiInstanceOrchestratorFactory.getInstance()
                                    .moveTabsToWindowByIdChecked(
                                            destWindowId,
                                            List.of(tab),
                                            /* destTabIndex= */ TabList.INVALID_TAB_INDEX,
                                            /* destGroupTabId= */ Tab.INVALID_TAB_ID,
                                            /* bringToFront= */ true));
        }

        Tab currentTab =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> sourceActivity.getTabModelSelector().getCurrentTab());
        Assert.assertSame(
                "Before Android S, \"Move to other window\" moves the current tab of the source"
                        + " window",
                tab,
                currentTab);
        return Triggers.runTo(
                () ->
                        MenuUtils.invokeCustomMenuActionSync(
                                InstrumentationRegistry.getInstrumentation(),
                                sourceActivity,
                                R.id.move_to_other_window_menu_id));
    }

    /**
     * Waits until 'activity' has 'expectedTotalTabCount' total tabs, and its active tab has
     * 'expectedActiveTabId' ID. 'expectedActiveTabId' is optional and can be Tab.INVALID_TAB_ID.
     * 'tag' is an arbitrary string that is prepended to failure reasons.
     */
    public static void waitForTabs(
            final String tag,
            final ChromeTabbedActivity activity,
            final int expectedTotalTabCount,
            final int expectedActiveTabId) {
        CriteriaHelper.pollUiThread(
                () -> {
                    int actualTotalTabCount = activity.getTabModelSelector().getTotalTabCount();
                    Criteria.checkThat(actualTotalTabCount, Matchers.is(expectedTotalTabCount));
                });

        if (expectedActiveTabId == Tab.INVALID_TAB_ID) return;

        CriteriaHelper.pollUiThread(
                () -> {
                    int actualActiveTabId = activity.getActivityTab().getId();
                    Criteria.checkThat(actualActiveTabId, Matchers.is(expectedActiveTabId));
                });
    }

    /**
     * Creates a new ChromeTabbedActivity (API 31 only) for use in tests.
     *
     * <p>From a page Station on tablet or desktop, prefer {@code
     * PageAppMenuFacility#openNewWindow()} or {@code CtaPageStation#openNewWindowFast()}.
     *
     * @param context The context used to build the intent to start the new activity.
     * @return The newly created ChromeTabbedActivity after it is resumed and its tab state is
     *     initialized.
     * @see #createNewChromeTabbedActivityWindow(Context)
     */
    public static ChromeTabbedActivity createNewChromeTabbedActivity(Context context) {
        return createNewChromeTabbedActivityWindow(context).getActivity();
    }

    /**
     * Creates a new ChromeTabbedActivity (API 31 only) and enters a {@link CtaPageStation} there.
     *
     * <p>From a page Station on tablet or desktop, prefer {@code
     * PageAppMenuFacility#openNewWindow()} or {@code CtaPageStation#openNewWindowFast()}.
     *
     * @param context The context used to build the intent to start the new activity.
     * @return The ACTIVE {@link CtaPageStation} in the new window, after it is resumed and its tab
     *     state is initialized.
     */
    public static CtaPageStation createNewChromeTabbedActivityWindow(Context context) {
        return Triggers.startActivityTo(createNewWindowIntent(context))
                .reach(newWindow(/* isIncognito= */ false, /* allowSubclasses= */ false));
    }

    /**
     * Creates an Intent that opens a new ChromeTabbedActivity window (API 31 only).
     *
     * <p>From an active Station, start it with {@code startActivityTo()} and arrive at the new
     * window's Station in a new task, rather than calling {@link
     * #createNewChromeTabbedActivity(Context)} inside a Trip's Trigger, which would run a second
     * Transition into the same window.
     */
    public static Intent createNewWindowIntent(Context context) {
        return MultiWindowUtils.createNewWindowIntent(
                context,
                /* windowId= */ -1,
                /* preferNew= */ true,
                /* openAdjacently= */ false,
                NewWindowAppSource.MENU);
    }

    /**
     * Runs {@code trigger} on the UI thread and waits for a newly created {@link
     * ChromeTabbedActivity} (excluding any already-running instances) to reach {@link
     * ActivityState#RESUMED} and complete tab state initialization.
     *
     * <p>Enters a {@link CtaPageStation} in the new window and leaves it ACTIVE. The windows that
     * were already open are told apart by their active Stations.
     *
     * <p>From an active Station, prefer transitioning to the new window's Station with {@code
     * BasePageStation.Builder#inNewWindow()}.
     *
     * @param trigger Runnable that initiates creation of the new window.
     * @return The newly created {@link ChromeTabbedActivity}.
     */
    public static ChromeTabbedActivity waitForNewChromeTabbedActivity(Runnable trigger) {
        return Triggers.runOnUiThreadTo(trigger)
                .reach(newWindow(/* isIncognito= */ false, /* allowSubclasses= */ false))
                .getActivity();
    }

    /** Outcome: a {@link CtaPageStation} is entered in a new window, in a new task. */
    private static Outcome<CtaPageStation> newWindow(boolean isIncognito, boolean allowSubclasses) {
        BasePageStation.Builder<CtaPageStation> builder =
                CtaPageStation.newGenericBuilder().withIncognito(isIncognito);
        if (allowSubclasses) {
            builder.withActivitySubclassesAllowed();
        }
        return builder.inNewWindow();
    }
}
