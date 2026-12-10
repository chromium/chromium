// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test;

import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.test.transit.Condition.whether;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Intent;
import android.net.Uri;
import android.os.IBinder;
import android.view.View;
import android.view.Window;
import android.view.inspector.WindowInspector;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.runner.Description;
import org.junit.runners.model.Statement;

import org.chromium.base.ActivityState;
import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.Holder;
import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TriState;
import org.chromium.base.TriStateUtils;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.transit.Outcome;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.ScalableTimeout;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.DeferredStartupHandler;
import org.chromium.chrome.browser.WarmupManager;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.init.ChromeBrowserInitializer;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.ntp.IncognitoNewTabPage;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.prefetch.settings.PreloadPagesSettingsBridge;
import org.chromium.chrome.browser.prefetch.settings.PreloadPagesState;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.ProfileProvider;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.Tab.LoadUrlResult;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.ui.appmenu.AppMenuCoordinator;
import org.chromium.chrome.browser.url_constants.UrlOverrideUtils;
import org.chromium.chrome.test.transit.page.NativePageCondition;
import org.chromium.chrome.test.transit.page.PageHitTestDataCondition;
import org.chromium.chrome.test.transit.page.PageInteractableOrHiddenCondition;
import org.chromium.chrome.test.transit.page.PageLoadStoppedCondition;
import org.chromium.chrome.test.transit.page.PageLoadedCondition;
import org.chromium.chrome.test.transit.page.PageUrlCondition;
import org.chromium.chrome.test.util.ChromeApplicationTestUtils;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.components.browser_ui.widget.highlight.PulseDrawable;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.components.feature_engagement.TestTracker;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.Coordinates;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.net.test.EmbeddedTestServerRule;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;

import java.util.Arrays;
import java.util.concurrent.Callable;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Supplier;

/**
 * Custom {@link BaseActivityTestRule} for test using {@link ChromeActivity}.
 *
 * <p>Relevant adaptations:
 *
 * <ul>
 *   <li>Sets up an {@link EmbeddedTestServer}.
 *   <li>Disables the offline indicator.
 *   <li>Disables IPH (In-Product Help).
 *   <li>Disables startup promos, unless the test method is annotated with
 *       {@code @CommandLineFlags.Remove(ChromeSwitches.DISABLE_STARTUP_PROMOS)}.
 *   <li>Slows down PulseDrawable animations.
 * </ul>
 *
 * @param <T> The {@link Activity} class under test.
 */
public class ChromeActivityTestRule<T extends ChromeActivity> extends BaseActivityTestRule<T> {
    // The number of ms to wait for the rendering activity to be started.
    private static final int ACTIVITY_START_TIMEOUT_MS = 1000;
    // Matches BasePageStation#loadUrlTo().
    private static final long TAB_LOAD_TIMEOUT_SECONDS = 10L;
    private static final long TAB_LOAD_TIMEOUT_MS =
            TimeUnit.SECONDS.toMillis(TAB_LOAD_TIMEOUT_SECONDS);
    private static final long DEFERRED_STARTUP_TIMEOUT_MS = 20000L;
    private static final String TAG = "TestRule";
    private static final Tracker sDisabledTracker = new TestTracker();

    private final EmbeddedTestServerRule mTestServerRule = new EmbeddedTestServerRule();

    // Whether the test method opted out of disabling startup promos.
    private boolean mKeepStartupPromosEnabled;
    // Whether this rule appended DISABLE_STARTUP_PROMOS and needs to remove it in after().
    private boolean mAddedDisableStartupPromosSwitch;

    protected ChromeActivityTestRule(Class<T> activityClass) {
        super(activityClass);
    }

    @Override
    public Statement apply(final Statement base, Description description) {
        // Besides cancelling annotation-added flags, @CommandLineFlags.Remove of
        // DISABLE_STARTUP_PROMOS on the test method opts out of the default added by this rule.
        // @CommandLineFlags.Remove only applies to methods, so this has no effect when the rule is
        // used as a @ClassRule.
        CommandLineFlags.Remove removeFlags =
                description.getAnnotation(CommandLineFlags.Remove.class);
        mKeepStartupPromosEnabled =
                removeFlags != null
                        && Arrays.asList(removeFlags.value())
                                .contains(ChromeSwitches.DISABLE_STARTUP_PROMOS);
        Statement testServerStatement = mTestServerRule.apply(base, description);
        return super.apply(testServerStatement, description);
    }

    @Override
    protected void before() throws Throwable {
        super.before();

        disableOfflineIndicator();
        disableIph();
        disableStartupPromos();
        slowDownPulseDrawableAnimations();
    }

    private void disableOfflineIndicator() {
        // Tests are run on bots that are offline by default. This might cause
        // offline UI to show and cause flakiness or failures in tests. Using this
        // switch will prevent that.
        // TODO(crbug.com/591388858): Move to ChromeJUnit4ClassRunner.getDefaultCommandLineFlags().
        CommandLine.getInstance()
                .appendSwitch(ContentSwitches.FORCE_ONLINE_CONNECTION_STATE_FOR_INDICATOR);
    }

    private void disableIph() {
        // Disable IPH to prevent it from interfering with the tests.
        Log.w(
                TAG,
                "A fake Tracker is set in ChromeActivityTestRule. This will"
                        + " prevent any IPH from showing. See crbug.com/342240475.");
        TrackerFactory.setTrackerForTests(sDisabledTracker);
    }

    private void disableStartupPromos() {
        // Startup promos (e.g. sign-in, default browser, Glic, enterprise disclaimer) can show on
        // top of the UI under test and cause flakiness. Tests that need them can opt out with
        // @CommandLineFlags.Remove(ChromeSwitches.DISABLE_STARTUP_PROMOS).
        //
        // When the Activity is reused across batched tests, the switch is absent between after()
        // and the next before(), so promos evaluated in that window are not suppressed.
        // TODO(crbug.com/591388858): Move to ChromeJUnit4ClassRunner.getDefaultCommandLineFlags().
        if (mKeepStartupPromosEnabled) return;
        CommandLine commandLine = CommandLine.getInstance();
        if (commandLine.hasSwitch(ChromeSwitches.DISABLE_STARTUP_PROMOS)) return;
        commandLine.appendSwitch(ChromeSwitches.DISABLE_STARTUP_PROMOS);
        mAddedDisableStartupPromosSwitch = true;
    }

    private void slowDownPulseDrawableAnimations() {
        // Reduce PulseDrawable frame rate to keep UI Thread MessageQueue from being busy most of
        // the time, which causes Espresso's ViewInteraction#check() and #perform() to fail with
        // AppNotIdleException since they wait for the UI Thread to be clear.
        PulseDrawable.setFrameRateForTesting(2);
    }

    /**
     * Enables default behavior of IPH again for one test case.
     *
     * <p>Tests can also use {@code TrackerFactory.setTrackerForTests(mMockTracker)} to have more
     * predictable IPH behavior.
     */
    public void reenableIph() {
        TrackerFactory.setTrackerForTests(null);
    }

    @Override
    protected void after() {
        try {
            hideBottomSheets();
            super.after();
            // Activity is finish()'ed in super.after(), and CCT activities sometimes trigger
            // creation of spare tabs in their onDestroy() (https://crrev.com/c/5597549).
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        WarmupManager.getInstance().destroySpareTab();
                    });
        } finally {
            // Switches appended directly (not via annotations) are not reset by CommandLineFlags
            // between tests, so remove it here to not leak into later tests in the same process.
            if (mAddedDisableStartupPromosSwitch) {
                CommandLine.getInstance().removeSwitch(ChromeSwitches.DISABLE_STARTUP_PROMOS);
                mAddedDisableStartupPromosSwitch = false;
            }
        }
    }

    private void hideBottomSheets() {
        // Hide any open bottom sheet (and clear queued ones) so their observers fire and tear
        // down attached mediators (e.g. AccountPickerBottomSheetCoordinator). Otherwise those
        // observers stay registered with process-wide singletons (e.g. AccountManagerFacade) and
        // leak the destroyed Activity. This must run before super.after() finishes the Activity.
        T activity = getActivity();
        if (activity != null) {
            WindowAndroid windowAndroid = activity.getWindowAndroid();
            if (windowAndroid != null) {
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            BottomSheetController controller =
                                    BottomSheetControllerProvider.from(windowAndroid);
                            if (controller instanceof ManagedBottomSheetController managed) {
                                managed.clearRequestsAndHide();
                            }
                        });
            }
        }
    }

    /** Return the timeout limit for Chrome activty start in tests */
    public static int getActivityStartTimeoutMs() {
        return ACTIVITY_START_TIMEOUT_MS;
    }

    // This has to be here or getActivity will return a T that extends Activity, not a T that
    // extends ChromeActivity.
    @Override
    @SuppressWarnings("RedundantOverride")
    public T getActivity() {
        return super.getActivity();
    }

    /**
     * @return The {@link AppMenuCoordinator} for the activity.
     */
    public AppMenuCoordinator getAppMenuCoordinator() {
        if (getActivity().getRootUiCoordinatorForTesting() == null) return null;
        return getActivity().getRootUiCoordinatorForTesting().getAppMenuCoordinatorForTesting();
    }

    /**
     * Matches testString against baseString.
     * Returns 0 if there is no match, 1 if an exact match and 2 if a fuzzy match.
     */
    public static int matchUrl(String baseString, String testString) {
        if (baseString.equals(testString)) {
            return 1;
        }
        if (baseString.contains(testString)) {
            return 2;
        }
        return 0;
    }

    /**
     * Waits for the activity to fully finish its native initialization.
     * @param activity The {@link ChromeActivity} to wait for.
     */
    public static void waitForActivityNativeInitializationComplete(ChromeActivity activity) {
        CriteriaHelper.pollUiThread(
                () -> ChromeBrowserInitializer.getInstance().isFullBrowserInitialized(),
                "Native initialization never finished",
                20 * CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);

        CriteriaHelper.pollUiThread(
                () -> activity.didFinishNativeInitialization(),
                "Native initialization (of Activity) never finished");
    }

    /** Waits for the activity to fully finish its native initialization. */
    public void waitForActivityNativeInitializationComplete() {
        waitForActivityNativeInitializationComplete(getActivity());
    }

    /** Similar to #launchActivity(Intent), but waits for the Activity tab to be initialized. */
    public void startActivityCompletely(Intent intent) {
        launchActivity(intent);
        waitForActivityNativeInitializationComplete();
        waitForActivityCompletelyLoaded();
    }

    /** Wait until the activity is completely loaded, and a tab is shown. */
    public void waitForActivityCompletelyLoaded() {
        waitForActivityCompletelyLoaded(getActivity());
    }

    public static void waitForActivityCompletelyLoaded(ChromeActivity activity) {
        PageLoadedCondition pageLoaded =
                new PageLoadedCondition(activity::getActivityTab, TriState.NOT_SET);
        Triggers.noopTo().withTimeout(TAB_LOAD_TIMEOUT_MS).waitFor(pageLoaded);
        Tab tab = pageLoaded.get();
        assertNotNull(tab);

        if (UrlUtilities.isNtpUrl(ChromeTabUtils.getUrlStringOnUiThread(tab))
                && !activity.isInOverviewMode()) {
            waitForNtpLoaded(tab);
        }

        assertTrue("Deferred startup never completed", waitForDeferredStartup(activity));

        assertNotNull(tab.getView());
        ensureActivityFocused(activity);
    }

    // TODO(crbug.com/586569481): Remove once legacy tests that start on the NTP use a Public
    // Transit entry point.
    private static void waitForNtpLoaded(Tab tab) {
        if (tab.isOffTheRecord()) {
            NativePageCondition<IncognitoNewTabPage> nativePage =
                    new NativePageCondition<>(IncognitoNewTabPage.class, () -> tab);
            Triggers.noopTo()
                    .waitFor(
                            nativePage,
                            SimpleConditions.uiThreadCondition(
                                    "Incognito NTP is loaded",
                                    nativePage,
                                    ntp -> whether(ntp.isLoadedForTests())));
        } else if (UrlOverrideUtils.isWebUiNtpOverrideEnabled()) {
            Triggers.noopTo()
                    .waitFor(
                            SimpleConditions.uiThreadCondition(
                                    "WebUI NTP renderer is ready",
                                    () -> whether(ChromeTabUtils.isRendererReady(tab))));
        } else {
            NativePageCondition<NewTabPage> nativePage =
                    new NativePageCondition<>(NewTabPage.class, () -> tab);
            Triggers.noopTo()
                    .waitFor(
                            nativePage,
                            SimpleConditions.uiThreadCondition(
                                    "Regular NTP is loaded",
                                    nativePage,
                                    ntp -> whether(ntp.isLoadedForTests())));
        }
    }

    public boolean waitForDeferredStartup() {
        return waitForDeferredStartup(getActivity());
    }

    /**
     * On desktop and in multi-window, another task can be on top of or hold focus over the test
     * activity (e.g. the ChromeLauncherActivity trampoline transition aborting and returning focus
     * to the launcher). Moves {@code activity}'s task to the front if it is not {@link
     * ActivityState#RESUMED}, or if {@code requireWindowFocus} is true and neither {@code activity}
     * nor one of its owned subwindows holds window focus.
     *
     * @return true if the requested state is satisfied (or recovery does not apply), false
     *     otherwise.
     */
    private static boolean checkAndMoveTaskToFrontOnUiThread(
            @Nullable ChromeActivity activity, boolean requireWindowFocus) {
        ThreadUtils.assertOnUiThread();
        if (activity == null
                || activity.isInPictureInPictureMode()
                || (!DeviceInfo.isDesktop() // nocheck
                        && !MultiWindowUtils.getInstance().isInMultiWindowMode(activity))) {
            return true;
        }
        if (activity.isFinishing() || activity.isDestroyed()) return false;
        boolean isSatisfied =
                ApplicationStatus.getStateForActivity(activity) == ActivityState.RESUMED
                        && (!requireWindowFocus
                                || isActivityOrSubwindowFocusedOnUiThread(activity));
        if (!isSatisfied) {
            ApiCompatibilityUtils.moveTaskToFront(activity, activity.getTaskId(), /* flags= */ 0);
            return false;
        }
        return true;
    }

    private static boolean isActivityOrSubwindowFocusedOnUiThread(ChromeActivity activity) {
        ThreadUtils.assertOnUiThread();
        if (ApplicationStatus.getStateForActivity(activity) != ActivityState.RESUMED) {
            return false;
        }
        if (activity.hasWindowFocus()) {
            return true;
        }
        Window window = activity.getWindow();
        View decorView = window != null ? window.getDecorView() : null;
        IBinder activityToken = decorView != null ? decorView.getWindowToken() : null;
        for (View rootView : WindowInspector.getGlobalWindowViews()) {
            if (rootView.hasWindowFocus()
                    && (ContextUtils.isSameActivity(rootView.getContext(), activity)
                            || (activityToken != null
                                    && rootView.getApplicationWindowToken() == activityToken))) {
                return true;
            }
        }
        return false;
    }

    /**
     * Moves {@code activity}'s task to the front if neither it nor an owned subwindow has window
     * focus, then polls briefly for focus. Logs instead of throwing on timeout, since an OS
     * permission dialog may legitimately hold focus.
     *
     * @return whether the activity or an owned subwindow has window focus (or recovery does not
     *     apply).
     */
    public static boolean ensureActivityFocused(@Nullable ChromeActivity activity) {
        ThreadUtils.assertOnBackgroundThread();
        if (activity == null) return false;

        if (ThreadUtils.runOnUiThreadBlocking(
                () ->
                        checkAndMoveTaskToFrontOnUiThread(
                                activity, /* requireWindowFocus= */ true))) {
            return true;
        }

        AtomicBoolean isFocused = new AtomicBoolean();
        try {
            CriteriaHelper.pollUiThread(
                    () -> {
                        if (activity.isFinishing() || activity.isDestroyed()) return true;
                        if (activity.isInPictureInPictureMode()
                                || isActivityOrSubwindowFocusedOnUiThread(activity)) {
                            isFocused.set(true);
                            return true;
                        }
                        return false;
                    },
                    CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        } catch (CriteriaHelper.TimeoutException e) {
            Log.w(TAG, "Timed out waiting for activity to regain window focus.", e);
        }
        return isFocused.get();
    }

    public static boolean waitForDeferredStartup(ChromeActivity activity) {
        CriteriaHelper.pollUiThread(
                () ->
                        checkAndMoveTaskToFrontOnUiThread(activity, /* requireWindowFocus= */ false)
                                && activity.deferredStartupPostedForTesting(),
                DEFERRED_STARTUP_TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        // CriteriaHelper scales timeouts internally; waitForDeferredStartupCompleteForTesting does
        // not.
        return DeferredStartupHandler.waitForDeferredStartupCompleteForTesting(
                ScalableTimeout.scaleTimeout(DEFERRED_STARTUP_TIMEOUT_MS));
    }

    @Override
    public T launchActivity(Intent startIntent) {
        // Avoid relying on explicit intents, bypassing LaunchIntentDispatcher, created by null
        // startIntent launch behavior.
        assertNotNull(startIntent);
        return super.launchActivity(startIntent);
    }

    /**
     * Enables or disables network predictions, i.e. prerendering, prefetching, DNS preresolution,
     * etc. Network predictions are enabled by default.
     */
    public void setNetworkPredictionEnabled(final boolean enabled) {
        InstrumentationRegistry.getInstrumentation()
                .runOnMainSync(
                        () -> {
                            Profile profile = ProfileManager.getLastUsedRegularProfile();
                            if (enabled) {
                                PreloadPagesSettingsBridge.setState(
                                        profile, PreloadPagesState.STANDARD_PRELOADING);
                            } else {
                                PreloadPagesSettingsBridge.setState(
                                        profile, PreloadPagesState.NO_PRELOADING);
                            }
                        });
    }

    /**
     * Navigates to a URL directly without going through the UrlBar. This bypasses the page
     * preloading mechanism of the UrlBar.
     *
     * @param url The URL to load in the current tab.
     * @param secondsToWait The number of seconds to wait for the page to be loaded.
     * @return {@link LoadUrlResult} from Tab#loadUrl.
     */
    public LoadUrlResult loadUrl(String url, long secondsToWait) throws IllegalArgumentException {
        Tab tab = getActivityTab();
        return loadUrlInTab(
                url, PageTransition.TYPED | PageTransition.FROM_ADDRESS_BAR, tab, secondsToWait);
    }

    /**
     * Navigates to a URL directly without going through the UrlBar. This bypasses the page
     * preloading mechanism of the UrlBar.
     *
     * @param url The URL to load in the current tab.
     * @return {@link LoadUrlResult} from Tab#loadUrl.
     */
    public LoadUrlResult loadUrl(String url) throws IllegalArgumentException {
        Tab tab = getActivityTab();
        return loadUrlInTab(url, PageTransition.TYPED | PageTransition.FROM_ADDRESS_BAR, tab);
    }

    /** {@link #loadUrl(String) */
    public LoadUrlResult loadUrl(GURL url) throws IllegalArgumentException {
        return loadUrl(url.getSpec());
    }

    public LoadUrlResult loadUrlNoWaiting(String url) throws IllegalArgumentException {
        Tab tab = getActivityTab();
        LoadUrlResult result =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            return tab.loadUrl(
                                    new LoadUrlParams(
                                            url,
                                            PageTransition.TYPED
                                                    | PageTransition.FROM_ADDRESS_BAR));
                        });
        return result;
    }

    /**
     * @param url The URL of the page to load.
     * @param pageTransition The type of transition. see {@link org.chromium.ui.base.PageTransition}
     *     for valid values.
     * @param tab The tab to load the URL into.
     * @param secondsToWait The number of seconds to wait for the page to be loaded.
     * @return {@link LoadUrlResult} from Tab#loadUrl.
     */
    public LoadUrlResult loadUrlInTab(String url, int pageTransition, Tab tab, long secondsToWait) {
        assertNotNull("Cannot load the URL in a null tab", tab);
        AtomicReference<LoadUrlResult> result = new AtomicReference<>();
        Triggers.runOnUiThreadTo(
                        () -> result.set(tab.loadUrl(new LoadUrlParams(url, pageTransition))))
                .withTimeout(TimeUnit.SECONDS.toMillis(secondsToWait))
                .reach(
                        pageLoaded(() -> tab, TriState.NOT_SET, url)
                                .andWaitFor(new PageLoadStoppedCondition(tab, url)));
        waitForInteractableOrHidden(tab);
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        return result.get();
    }

    /**
     * @param url The URL of the page to load.
     * @param pageTransition The type of transition. see {@link org.chromium.ui.base.PageTransition}
     *     for valid values.
     * @param tab The tab to load the URL into.
     * @return PAGE_LOAD_FAILED if the URL could not be loaded, otherwise DEFAULT_PAGE_LOAD.
     */
    public LoadUrlResult loadUrlInTab(String url, int pageTransition, Tab tab) {
        return loadUrlInTab(url, pageTransition, tab, TAB_LOAD_TIMEOUT_SECONDS);
    }

    /**
     * Load a URL in a new tab. The {@link Tab} will pretend to be created from a link.
     * @param url The URL of the page to load.
     */
    public Tab loadUrlInNewTab(String url) {
        return loadUrlInNewTab(url, false);
    }

    /**
     * Load a URL in a new tab. The {@link Tab} will pretend to be created from a link.
     * @param url The URL of the page to load.
     * @param incognito Whether the new tab should be incognito.
     */
    public Tab loadUrlInNewTab(final String url, final boolean incognito) {
        return loadUrlInNewTab(url, incognito, TabLaunchType.FROM_LINK);
    }

    /**
     * Load a URL in a new tab, with the given transition type.
     * @param url The URL of the page to load.
     * @param incognito Whether the new tab should be incognito.
     * @param launchType The type of Tab Launch.
     */
    public Tab loadUrlInNewTab(
            final String url, final boolean incognito, final @TabLaunchType int launchType) {
        AtomicReference<Tab> createdTab = new AtomicReference<>();
        Tab tab =
                Triggers.runOnUiThreadTo(
                                () ->
                                        createdTab.set(
                                                getActivity()
                                                        .getTabCreator(incognito)
                                                        .launchUrl(url, launchType)))
                        .withTimeout(TAB_LOAD_TIMEOUT_MS)
                        .reach(pageLoaded(createdTab::get, TriStateUtils.from(incognito), url));
        waitForInteractableOrHidden(tab);
        InstrumentationRegistry.getInstrumentation().waitForIdleSync();
        return tab;
    }

    /** Outcome: the tab has finished loading {@code url} (if non-null). */
    private static Outcome<Tab> pageLoaded(
            Supplier<Tab> tabSupplier, @TriState int expectedIncognito, @Nullable String url) {
        PageLoadedCondition pageLoaded = new PageLoadedCondition(tabSupplier, expectedIncognito);
        Outcome<Tab> outcome = Outcome.waitFor(pageLoaded).returning(pageLoaded);
        if (url != null) {
            outcome = outcome.andWaitFor(new PageUrlCondition(Matchers.is(url), pageLoaded));
        }
        return outcome;
    }

    /**
     * Waits in a separate Trip so tabs closed after load by URL interception (e.g.
     * DataSharingNavigationThrottle) can fulfill the hidden check without failing load/URL checks.
     */
    private static void waitForInteractableOrHidden(Tab tab) {
        Triggers.noopTo()
                .withTimeout(TAB_LOAD_TIMEOUT_MS)
                .waitFor(
                        new PageInteractableOrHiddenCondition(() -> tab),
                        new PageHitTestDataCondition(() -> tab));
    }

    /**
     * Prepares a URL intent to start the activity.
     * @param intent the intent to be modified
     * @param url the URL to be used (may be null)
     */
    public Intent prepareUrlIntent(Intent intent, String url) {
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        if (intent.getComponent() == null) {
            intent.setComponent(
                    new ComponentName(
                            ApplicationProvider.getApplicationContext(),
                            ChromeLauncherActivity.class));
        }

        if (url != null) {
            intent.setData(Uri.parse(url));
        }
        return intent;
    }

    public Profile getProfile(boolean incognito) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    return ProfileProvider.getOrCreateProfile(
                            getActivity().getProfileProviderSupplier().get(), incognito);
                });
    }

    /**
     * @return The number of tabs currently open.
     */
    public int tabsCount(boolean incognito) {
        return ThreadUtils.runOnUiThreadBlocking(
                new Callable<>() {
                    @Override
                    public Integer call() {
                        return getActivity().getTabModelSelector().getModel(incognito).getCount();
                    }
                });
    }

    /**
     * Executes the given snippet of JavaScript code within the current tab. Returns the result of
     * its execution in JSON format.
     */
    public String runJavaScriptCodeInCurrentTab(String code) throws TimeoutException {
        WebContents webContents = getWebContents();
        return JavaScriptUtils.executeJavaScriptAndWaitForResult(webContents, code);
    }

    /**
     * Executes the given snippet of JavaScript code within the current tab, acting as if a user
     * gesture has been made. Returns the result of its execution in JSON format.
     */
    public String runJavaScriptCodeWithUserGestureInCurrentTab(String code)
            throws TimeoutException {
        WebContents webContents = getWebContents();
        return JavaScriptUtils.executeJavaScriptWithUserGestureAndWaitForResult(webContents, code);
    }

    /**
     * Waits till the WebContents receives the expected page scale factor
     * from the compositor and asserts that this happens.
     */
    public void assertWaitForPageScaleFactorMatch(float expectedScale) {
        ChromeApplicationTestUtils.assertWaitForPageScaleFactorMatch(getActivity(), expectedScale);
    }

    /** Gets the ChromeActivityTestRule's EmbeddedTestServer instance if it has one. */
    public EmbeddedTestServer getTestServer() {
        return mTestServerRule.getServer();
    }

    /** Gets the underlying EmbeddedTestServerRule for getTestServer(). */
    public EmbeddedTestServerRule getEmbeddedTestServerRule() {
        return mTestServerRule;
    }

    /** Returns the active {@link Tab} of the activity. */
    public Tab getActivityTab() {
        return ThreadUtils.runOnUiThreadBlocking(() -> getActivity().getActivityTab());
    }

    /** Returns the {@link WebContents} of the active tab of the activity. */
    public WebContents getWebContents() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> getActivity().getActivityTab().getWebContents());
    }

    /**
     * @return {@link KeyboardVisibilityDelegate} for the activity.
     */
    public KeyboardVisibilityDelegate getKeyboardDelegate() {
        if (getActivity().getWindowAndroid() == null) {
            return KeyboardVisibilityDelegate.getInstance();
        }
        return getActivity().getWindowAndroid().getKeyboardDelegate();
    }

    /**
     * Waits for an Activity of the given class to be started.
     * @return The Activity.
     */
    @SuppressWarnings("unchecked")
    public static <T extends ChromeActivity> T waitFor(final Class<T> expectedClass) {
        return waitFor(expectedClass, CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL);
    }

    /**
     * Waits for an Activity of the given class to be started.
     *
     * @param expectedClass The class of the Activity being waited on.
     * @param maxTimeToPoll Maximum time in milliseconds to poll.
     * @return The Activity.
     */
    @SuppressWarnings("unchecked")
    public static <T extends ChromeActivity> T waitFor(
            final Class<T> expectedClass, long maxTimeToPoll) {
        final Holder<@Nullable Activity> holder = new Holder<>(null);
        CriteriaHelper.pollUiThread(
                () -> {
                    holder.value = ApplicationStatus.getLastTrackedFocusedActivity();
                    Criteria.checkThat(holder.value, Matchers.notNullValue());
                    Criteria.checkThat(
                            holder.value.getClass(), Matchers.typeCompatibleWith(expectedClass));
                    Criteria.checkThat(
                            ((ChromeActivity) holder.value).getActivityTab(),
                            Matchers.notNullValue());
                },
                maxTimeToPoll,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        return (T) holder.value;
    }

    /**
     * Waits for the first frame so that the page scale factor is set. Skipping this causes
     * flakiness when clicking DOM objects since the page scale factor might not have been set yet,
     * and coordinates can be wrong.
     */
    protected void waitForFirstFrame() {
        final Coordinates coord = Coordinates.createFor(getWebContents());
        CriteriaHelper.pollUiThread(
                () -> {
                    if (!checkAndMoveTaskToFrontOnUiThread(
                            getActivity(), /* requireWindowFocus= */ false)) {
                        return false;
                    }
                    return coord.frameInfoUpdated();
                },
                "FrameInfo has not been updated in time.",
                10000L,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }
}
