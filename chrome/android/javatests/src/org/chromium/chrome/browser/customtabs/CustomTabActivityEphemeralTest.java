// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_ENABLE_EPHEMERAL_BROWSING;
import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.allOf;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import static org.chromium.chrome.browser.customtabs.CustomTabsIntentTestUtils.createMinimalCustomTabIntent;

import android.app.NotificationManager;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.net.Uri;

import androidx.browser.customtabs.CustomTabsIntent;
import androidx.browser.customtabs.CustomTabsSessionToken;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.MediumTest;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.CallbackController;
import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.supplier.OneshotSupplier;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.app.tab_activity_glue.PopupCreatorImpl;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.content.WebContentsFactory;
import org.chromium.chrome.browser.customtabs.features.toolbar.CustomTabToolbar;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.flags.CustomTabProfileType;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthController;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthManager;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthSettingUtils;
import org.chromium.chrome.browser.lifecycle.StartStopWithNativeObserver;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.toolbar.ToolbarDataProvider;
import org.chromium.chrome.browser.ui.appmenu.AppMenuCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler;
import org.chromium.chrome.browser.ui.appmenu.AppMenuTestSupport;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.OverrideContextWrapperTestRule;
import org.chromium.chrome.test.transit.CctTransitTestRule;
import org.chromium.chrome.test.transit.page.CctPageStation;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.transit.HtmlElement;
import org.chromium.content_public.browser.test.transit.WebPage;
import org.chromium.net.test.EmbeddedTestServerRule;

import java.util.concurrent.TimeoutException;

/** Instrumentation tests for {@link CustomTabActivity} launched in ephemeral mode. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@Batch(Batch.PER_CLASS)
public class CustomTabActivityEphemeralTest {
    private static final String HISTOGRAM_NAME = "CustomTabs.IncognitoCctCallerId";

    private static final String TEST_PAGE = "/chrome/test/data/android/google.html";
    private String mTestPage;

    @Rule public CctTransitTestRule mCustomTabActivityTestRule = new CctTransitTestRule();

    @Rule public EmbeddedTestServerRule mEmbeddedTestServerRule = new EmbeddedTestServerRule();

    @Rule
    public OverrideContextWrapperTestRule mAutomotiveRule = new OverrideContextWrapperTestRule();

    private static class PopupOnClickPage extends WebPage {
        public final HtmlElement linkWithBounds = declareHtmlElement("#link_with_bounds");
    }

    @Before
    public void setUp() throws TimeoutException {
        ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(true));
        mAutomotiveRule.setIsAutomotive(false);
        mTestPage = mEmbeddedTestServerRule.getServer().getURL(TEST_PAGE);
        LibraryLoader.getInstance().ensureInitialized();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(false));

        // finish() is called on a non-UI thread by the testing harness. Must hide the menu
        // first, otherwise the UI is manipulated on a non-UI thread.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mCustomTabActivityTestRule.getActivity() == null) return;
                    AppMenuCoordinator coordinator =
                            mCustomTabActivityTestRule.getAppMenuCoordinator();
                    // CCT doesn't always have a menu (ex. in the media viewer).
                    if (coordinator == null) return;
                    AppMenuHandler handler = coordinator.getAppMenuHandler();
                    if (handler != null) handler.hideAppMenu();
                });

        CustomTabsTestUtils.cleanupSessions();
    }

    private Intent createEphemeralCustomTabIntent() {
        return createMinimalCustomTabIntent(ApplicationProvider.getApplicationContext(), mTestPage)
                .putExtra(EXTRA_ENABLE_EPHEMERAL_BROWSING, true);
    }

    private static int getThemeColor(CustomTabActivity activity) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> ChromeColors.getDefaultThemeColor(activity, /* isIncognito= */ false));
    }

    private static int getToolbarColor(CustomTabActivity activity) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    CustomTabToolbar toolbar = activity.findViewById(R.id.toolbar);
                    return toolbar.getBackground().getColor();
                });
    }

    private void setCanUseHiddenTabForSession(SessionHolder token, boolean useHiddenTab) {
        // Save the connection. In case the hidden tab is not consumed by the test, ensure that it
        // is properly cleaned up after the test.
        CustomTabsConnection.getInstance().mClientManager.setHideDomainForSession(token, true);
        CustomTabsConnection.getInstance().setCanUseHiddenTabForSession(token, useHiddenTab);
    }

    private CustomTabActivity launchEphemeralCustomTabActivity() {
        Intent intent = createEphemeralCustomTabIntent();
        return launchCustomTabActivity(intent);
    }

    private CustomTabActivity launchCustomTabActivity(Intent intent) {
        mCustomTabActivityTestRule
                .getActivityTestRule()
                .startCustomTabActivityWithIntentNotWaitingForFirstFrame(intent);
        return mCustomTabActivityTestRule.getActivity();
    }

    private void launchMenuItem(CustomTabActivity activity) {
        CustomTabsTestUtils.openAppMenuAndAssertMenuShown(activity);
    }

    private void launchAndTestMenuItemIsNotVisible(
            CustomTabActivity activity, int itemId, String failureMessage) {
        launchMenuItem(activity);
        assertNull(
                failureMessage,
                AppMenuTestSupport.getMenuItemPropertyModel(
                        mCustomTabActivityTestRule.getAppMenuCoordinator(), itemId));
    }

    private void launchAndTestMenuItemIsVisible(
            CustomTabActivity activity, int itemId, String failureMessage) {
        launchMenuItem(activity);
        assertNotNull(
                failureMessage,
                AppMenuTestSupport.getMenuItemPropertyModel(
                        mCustomTabActivityTestRule.getAppMenuCoordinator(), itemId));
    }

    @Test
    @MediumTest
    public void testEphemeralTabLaunchesInOtrProfileWhenEnabled() {
        CustomTabActivity activity = launchEphemeralCustomTabActivity();
        Profile profile = activity.getActivityTab().getProfile();
        assertTrue(profile.isOffTheRecord());
        assertFalse(profile.isIncognitoBranded());
        assertFalse(profile.isPrimaryOtrProfile());
    }

    @Test
    @MediumTest
    public void testToolbarDoesNotHaveIncognitoLogo() {
        launchEphemeralCustomTabActivity();
        onView(allOf(withId(R.id.incognito_cct_logo_image_view), isDisplayed()))
                .check(doesNotExist());
    }

    @Test
    @MediumTest
    public void testToolbarHasOffTheRecordProfile() {
        CustomTabActivity activity = launchEphemeralCustomTabActivity();

        CustomTabToolbar customTabToolbar = activity.findViewById(R.id.toolbar);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ToolbarDataProvider toolbarDataProvider =
                            customTabToolbar.getToolbarDataProvider();
                    assertTrue(toolbarDataProvider.isOffTheRecord());
                    assertFalse(toolbarDataProvider.isIncognitoBranded());
                });
    }

    @Test
    @MediumTest
    public void testToolbarHasDefaultThemeColor() {
        Intent intent = createEphemeralCustomTabIntent();
        CustomTabActivity activity = launchCustomTabActivity(intent);
        assertEquals(getThemeColor(activity), getToolbarColor(activity));
    }

    @Test
    @MediumTest
    public void testCanCustomizeToolbarColor() {
        Intent intent = createEphemeralCustomTabIntent();
        intent.putExtra(CustomTabsIntent.EXTRA_TOOLBAR_COLOR, Color.RED);
        CustomTabActivity activity = launchCustomTabActivity(intent);
        assertEquals(Color.RED, getToolbarColor(activity));
    }

    @Test
    @MediumTest
    public void testCloseAllIncognitoNotificationIsNotDisplayed() {
        // It may happen that some previous incognito notification from tabbed activity may be
        // already be lying around. So, we test the delta instead to be 0.
        Context context = ContextUtils.getApplicationContext();
        NotificationManager notificationManager =
                (NotificationManager) context.getSystemService(Context.NOTIFICATION_SERVICE);
        int startCount = notificationManager.getActiveNotifications().length;

        // Launch Ephemeral CCT
        launchEphemeralCustomTabActivity();

        int endCount = notificationManager.getActiveNotifications().length;
        assertEquals(0, endCount - startCount);
    }

    @Test
    @MediumTest
    public void testHiddenTabCreationIsBlocked() throws Exception {
        // mayLaunchUrl should be blocked for ephemeral mode since it runs with always regular
        // profile. Need to update the test if the mayLaunchUrl is ever
        // allowed in OTR profiles. (crbug.com/40706528)
        Intent intent = createEphemeralCustomTabIntent();
        final CustomTabsConnection connection = CustomTabsTestUtils.warmUpAndWait();
        final var sessionHolder =
                SessionHolder.of(CustomTabsSessionToken.getSessionTokenFromIntent(intent));
        final var token = sessionHolder.getToken();
        Assert.assertTrue(connection.newSession(token));
        // Passes the launch intent to the connection.
        setCanUseHiddenTabForSession(sessionHolder, true);
        Assert.assertFalse(
                connection.mayLaunchUrl(token, Uri.parse(mTestPage), intent.getExtras(), null));
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            "Hidden tab was created",
                            connection.getHiddenTabForTesting(),
                            Matchers.nullValue());
                });
        launchCustomTabActivity(intent);
    }

    @Test
    @MediumTest
    @EnableFeatures(ChromeFeatureList.APP_SPECIFIC_HISTORY)
    public void testHistoryMenuItemIsHidden() {
        Intent intent = createEphemeralCustomTabIntent();
        intent.putExtra(IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE, "com.foo.bar");
        CustomTabActivity activity = launchCustomTabActivity(intent);

        launchAndTestMenuItemIsNotVisible(
                activity, R.id.open_history_menu_id, "History item is visible");
    }

    @Test
    @MediumTest
    public void testDownloadTopIconIsHidden() {
        CustomTabActivity activity = launchEphemeralCustomTabActivity();

        launchAndTestMenuItemIsNotVisible(
                activity, R.id.offline_page_id, "Download icon is visible");
    }

    @Test
    @MediumTest
    public void testOpenInChromeIncognitoMenuItemIsVisible() {
        CustomTabActivity activity = launchEphemeralCustomTabActivity();

        launchAndTestMenuItemIsVisible(
                activity, R.id.open_in_browser_id, "Open in browser not visible");
        onView(withText(R.string.menu_open_in_incognito_chrome)).check(matches(isDisplayed()));
    }

    @Test
    @MediumTest
    public void testIncognitoReauthPageNotShown() throws Exception {
        IncognitoReauthManager.setIsIncognitoReauthFeatureAvailableForTesting(true);
        IncognitoReauthSettingUtils.setIsDeviceScreenLockEnabledForTesting(true);

        Intent intent = createEphemeralCustomTabIntent();
        CustomTabActivity customTabActivity = launchCustomTabActivity(intent);
        CallbackHelper callbackHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    OneshotSupplier<IncognitoReauthController>
                            incognitoReauthControllerOneshotSupplier =
                                    customTabActivity
                                            .getRootUiCoordinatorForTesting()
                                            .getIncognitoReauthControllerSupplier();
                    CallbackController callbackController = new CallbackController();
                    incognitoReauthControllerOneshotSupplier.onAvailable(
                            callbackController.makeCancelable(
                                    incognitoReauthController -> {
                                        assertNotNull(incognitoReauthController);
                                        callbackHelper.notifyCalled();
                                    }));
                });
        callbackHelper.waitForCallback(0);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    UserPrefs.get(
                                    mCustomTabActivityTestRule
                                            .getActivityTestRule()
                                            .getProfile(/* incognito= */ false))
                            .setBoolean(Pref.INCOGNITO_REAUTHENTICATION_FOR_ANDROID, true);
                    IncognitoReauthController incognitoReauthController =
                            customTabActivity
                                    .getRootUiCoordinatorForTesting()
                                    .getIncognitoReauthControllerSupplier()
                                    .get();

                    // Fake Chrome going background and coming back to foreground.
                    ApplicationStatus.TaskVisibilityListener visibilityListener =
                            (ApplicationStatus.TaskVisibilityListener) incognitoReauthController;
                    visibilityListener.onTaskVisibilityChanged(
                            customTabActivity.getTaskId(), false);

                    StartStopWithNativeObserver observer =
                            (StartStopWithNativeObserver) incognitoReauthController;
                    observer.onStartWithNative();

                    assertFalse(
                            "Re-auth screen should not be shown.",
                            incognitoReauthController.isReauthPageShowing());

                    UserPrefs.get(
                                    mCustomTabActivityTestRule
                                            .getActivityTestRule()
                                            .getProfile(/* incognito= */ false))
                            .setBoolean(Pref.INCOGNITO_REAUTHENTICATION_FOR_ANDROID, false);
                });

        IncognitoReauthSettingUtils.setIsDeviceScreenLockEnabledForTesting(false);
        IncognitoReauthManager.setIsIncognitoReauthFeatureAvailableForTesting(false);
    }

    @Test
    @MediumTest
    public void recordsHistogramEphemeral() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        HISTOGRAM_NAME,
                        BrowserServicesIntentDataProvider.IncognitoCctCallerId.EPHEMERAL_TAB);
        launchEphemeralCustomTabActivity();
        histogramWatcher.assertExpected();
    }

    @Test
    @MediumTest
    public void testPopupCreationBlockedAndDoesNotCrashOnClose() {
        PopupCreatorImpl.setSetMovableTaskRequiredForPopupsForTesting(false);
        String popupPageUrl =
                mEmbeddedTestServerRule
                        .getServer()
                        .getURL("/chrome/test/data/android/popup_on_click.html");
        Intent intent =
                createMinimalCustomTabIntent(
                                ApplicationProvider.getApplicationContext(), popupPageUrl)
                        .putExtra(EXTRA_ENABLE_EPHEMERAL_BROWSING, true);
        PopupOnClickPage popupPage = new PopupOnClickPage();
        CctPageStation cctPage =
                mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                        intent,
                        CctPageStation.newBuilder().withIncognito(true).withState(popupPage));
        CustomTabActivity activity = cctPage.getActivity();
        Profile ephemeralProfile =
                ThreadUtils.runOnUiThreadBlocking(() -> cctPage.getTab().getProfile());
        assertTrue(ephemeralProfile.isOffTheRecord());
        assertFalse(ephemeralProfile.isPrimaryOtrProfile());

        HistogramWatcher popupHistogram =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.MultiWindowMode.PopupOpensInNewWindow", false);

        CctPageStation newCctPage =
                popupPage
                        .linkWithBounds
                        .clickTo()
                        .arriveAt(
                                CctPageStation.newBuilder()
                                        .initFrom(cctPage)
                                        .initOpeningNewTab()
                                        .build());
        popupHistogram.assertExpected();

        Profile newTabProfile =
                ThreadUtils.runOnUiThreadBlocking(() -> newCctPage.getTab().getProfile());
        assertEquals(ephemeralProfile, newTabProfile);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebContents webContents =
                            WebContentsFactory.createWebContents(
                                    ephemeralProfile,
                                    /* initiallyHidden= */ false,
                                    /* initializeRenderer= */ true);
                    assertFalse(
                            new PopupCreatorImpl()
                                    .createNewPopupFromWebContents(
                                            activity, ephemeralProfile, webContents, null, null));
                    assertTrue(webContents.isDestroyed());
                });

        newCctPage.finishActivity();
    }

    @Test
    @MediumTest
    public void testActivityRecreation() {
        CustomTabActivity activity = launchEphemeralCustomTabActivity();
        int initialTabId = activity.getActivityTab().getId();
        Profile initialProfile =
                ThreadUtils.runOnUiThreadBlocking(() -> activity.getActivityTab().getProfile());

        mCustomTabActivityTestRule.recreateActivity();
        mCustomTabActivityTestRule.waitForActivityCompletelyLoaded();

        CustomTabActivity recreatedActivity = mCustomTabActivityTestRule.getActivity();
        BrowserServicesIntentDataProvider dataProvider = recreatedActivity.getIntentDataProvider();
        assertNotNull(dataProvider);
        assertEquals(ActivityType.CUSTOM_TAB, dataProvider.getActivityType());
        assertEquals(CustomTabProfileType.EPHEMERAL, dataProvider.getCustomTabMode());
        assertTrue(dataProvider.isOffTheRecord());
        assertFalse(dataProvider.shouldShowDownloadButton());
        assertEquals(initialTabId, recreatedActivity.getActivityTab().getId());
        assertEquals(
                mTestPage,
                ChromeTabUtils.getUrlStringOnUiThread(recreatedActivity.getActivityTab()));
        assertEquals(getThemeColor(recreatedActivity), getToolbarColor(recreatedActivity));

        Profile profile =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> recreatedActivity.getActivityTab().getProfile());
        assertEquals(initialProfile, profile);
        assertTrue(profile.isOffTheRecord());
        assertFalse(profile.isIncognitoBranded());
        assertFalse(profile.isPrimaryOtrProfile());

        onView(allOf(withId(R.id.incognito_cct_logo_image_view), isDisplayed()))
                .check(doesNotExist());

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    CustomTabToolbar customTabToolbar =
                            recreatedActivity.findViewById(R.id.toolbar);
                    ToolbarDataProvider toolbarDataProvider =
                            customTabToolbar.getToolbarDataProvider();
                    assertTrue(toolbarDataProvider.isOffTheRecord());
                    assertFalse(toolbarDataProvider.isIncognitoBranded());
                });
    }
}
