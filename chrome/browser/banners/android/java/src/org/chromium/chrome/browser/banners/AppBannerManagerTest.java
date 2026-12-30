// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.banners;

import static androidx.test.espresso.action.ViewActions.click;

import android.app.Activity;
import android.app.Instrumentation;
import android.app.Instrumentation.ActivityMonitor;
import android.app.Instrumentation.ActivityResult;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Bitmap;
import android.net.Uri;
import android.view.View;
import android.widget.TextView;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.uiautomator.UiDevice;
import androidx.test.uiautomator.UiObject;
import androidx.test.uiautomator.UiSelector;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.ShortcutHelper;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.browserservices.InstalledWebappBroadcastReceiver;
import org.chromium.chrome.browser.browserservices.InstalledWebappDataRegister;
import org.chromium.chrome.browser.customtabs.CustomTabActivityTestRule;
import org.chromium.chrome.browser.customtabs.CustomTabsIntentTestUtils;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider.AppInstallState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.test.ChromeActivityTestRule;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.util.browser.TabLoadObserver;
import org.chromium.chrome.test.util.browser.TabTitleObserver;
import org.chromium.chrome.test.util.browser.webapps.WebappTestPage;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.modaldialog.TabModalPresenter;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.webapps.AppBannerManager;
import org.chromium.components.webapps.AppData;
import org.chromium.components.webapps.AppDetailsDelegate;
import org.chromium.components.webapps.bottomsheet.PwaInstallBottomSheetView;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.content_public.common.ContentUrlConstants;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modaldialog.ModalDialogProperties.ButtonType;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.widget.ButtonCompat;

/** Tests the app banners. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
// TODO(http://crbug.com/495529795): Enable side panel and fix this test
@DisableFeatures({ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL})
public class AppBannerManagerTest {
    @Rule
    public FreshCtaTransitTestRule mTabbedActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule
    public CustomTabActivityTestRule mCustomTabActivityTestRule = new CustomTabActivityTestRule();

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private static final String NATIVE_APP_MANIFEST_WITH_ID =
            "/chrome/test/data/banners/play_app_manifest.json";

    private static final String NATIVE_APP_MANIFEST_WITH_URL =
            "/chrome/test/data/banners/play_app_url_manifest.json";

    private static final String WEB_APP_MANIFEST_WITH_UNSUPPORTED_PLATFORM =
            "/chrome/test/data/banners/manifest_prefer_related_chrome_app.json";

    private static final String WEB_APP_MANIFEST_WITH_RELATED_APP_LIST =
            "/chrome/test/data/banners/manifest_listing_related_android_app.json";

    private static final String WEB_APP_MANIFEST_FOR_BOTTOM_SHEET_INSTALL =
            "/chrome/test/data/banners/manifest_with_screenshots.json";

    private static final String NATIVE_ICON_PATH = "/chrome/test/data/banners/launcher-icon-4x.png";

    private static final String BAD_NATIVE_ICON_PATH = "/chrome/test/data/banners/bad_icon.png";

    private static final String WEB_APP_MANIFEST = "/chrome/test/data/banners/manifest.json";

    private static final String NATIVE_APP_TITLE = "Mock app title";

    private static final String NATIVE_APP_INSTALL_TEXT = "Install this";

    private static final String NATIVE_APP_REFERRER = "chrome_inline&playinline=chrome_inline";

    private static final String NATIVE_APP_BLANK_REFERRER = "playinline=chrome_inline";

    private static final String NATIVE_APP_PACKAGE_NAME = "com.example.app";

    private static final String INSTALL_ACTION = "INSTALL_ACTION";

    private static final String INSTALL_PATH_HISTOGRAM_NAME = "WebApk.Install.PathToInstall";

    private static final String EXPECTED_DIALOG_TITLE = "Install app";
    private CtaPageStation mPage;

    private class MockAppDetailsDelegate extends AppDetailsDelegate {
        private Observer mObserver;
        private AppData mAppData;
        private int mNumRetrieved;
        private Intent mInstallIntent;
        private String mReferrer;
        private String mIconPath = NATIVE_ICON_PATH;

        @Override
        public void getAppDetailsAsynchronously(
                Observer observer, String url, String packageName, String referrer, int iconSize) {
            mNumRetrieved += 1;
            mObserver = observer;
            mReferrer = referrer;
            mInstallIntent = new Intent(INSTALL_ACTION);

            mAppData = new AppData(url, packageName);
            mAppData.setPackageInfo(
                    NATIVE_APP_TITLE,
                    mTestServer.getURL(mIconPath),
                    4.5f,
                    NATIVE_APP_INSTALL_TEXT,
                    null,
                    mInstallIntent);
            PostTask.runOrPostTask(
                    TaskTraits.UI_DEFAULT, () -> mObserver.onAppDetailsRetrieved(mAppData));
        }

        @Override
        public void destroy() {}
    }

    private MockAppDetailsDelegate mDetailsDelegate;
    private EmbeddedTestServer mTestServer;
    private UiDevice mUiDevice;
    private BottomSheetController mBottomSheetController;

    @Before
    public void setUp() throws Exception {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        AppBannerManager.setIsSupported(true);
        ShortcutHelper.setDelegateForTests(
                new ShortcutHelper.Delegate() {
                    @Override
                    public void addShortcutToHomescreen(
                            String id,
                            String title,
                            Bitmap icon,
                            boolean iconAdaptive,
                            Intent shortcutIntent) {
                        // Ignore to prevent adding homescreen shortcuts.
                    }
                });

        mPage = mTabbedActivityTestRule.startOnBlankPage();
        // Must be set after native has loaded.
        mDetailsDelegate = new MockAppDetailsDelegate();

        ThreadUtils.runOnUiThreadBlocking(
                () -> AppBannerManager.setAppDetailsDelegate(mDetailsDelegate));

        AppBannerManager.ignoreChromeChannelForTesting();
        AppBannerManager.setOverrideSegmentationResultForTesting(true);
        mTestServer =
                EmbeddedTestServer.createAndStartServer(
                        ApplicationProvider.getApplicationContext());
        mUiDevice = UiDevice.getInstance(InstrumentationRegistry.getInstrumentation());

        mBottomSheetController =
                mTabbedActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getBottomSheetController();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    AppBannerManager.setAppDetailsDelegate(null);
                    AppBannerManager.setIsRelatedNonWebAppInstalledForTesting(null);
                    InstalledWebappDataRegister.removePackage(NATIVE_APP_PACKAGE_NAME);
                });
        mDetailsDelegate = null;
    }

    private AppBannerManager getAppBannerManager(WebContents webContents) {
        return AppBannerManager.forWebContents(webContents);
    }

    private void waitForBannerManager(Tab tab) {
        CriteriaHelper.pollUiThread(
                () -> !getAppBannerManager(tab.getWebContents()).isRunningForTesting());
    }

    private void waitForAppBannerPipelineStatus(Tab tab, int expectedValue) {
        CriteriaHelper.pollUiThread(
                () ->
                        getAppBannerManager(tab.getWebContents()).getPipelineStatusForTesting()
                                == expectedValue);
    }

    private void navigateToUrlAndWaitForBannerManager(
            ChromeActivityTestRule<? extends ChromeActivity> rule, String url) throws Exception {
        Tab tab = rule.getActivityTab();
        new TabLoadObserver(tab).fullyLoadUrl(url);
        waitForBannerManager(tab);
    }

    private void waitUntilAppDetailsRetrieved(
            ChromeActivityTestRule<? extends ChromeActivity> rule, final int numExpected) {
        CriteriaHelper.pollUiThread(
                () -> {
                    AppBannerManager manager =
                            getAppBannerManager(rule.getActivityTab().getWebContents());
                    Criteria.checkThat(mDetailsDelegate.mNumRetrieved, Matchers.is(numExpected));
                    Criteria.checkThat(manager.isRunningForTesting(), Matchers.is(false));
                });
    }

    private void checkPromotabilityStatus(
            ChromeActivityTestRule<? extends ChromeActivity> rule,
            final boolean isProbablyPromotable) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        Assert.assertEquals(
                                AppBannerManager.isProbablyPromotable(
                                        rule.getActivity().getActivityTab().getWebContents()),
                                isProbablyPromotable));
    }

    private void waitUntilPromotableStatus(
            ChromeActivityTestRule<? extends ChromeActivity> rule,
            final boolean isProbablyPromotable) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            AppBannerManager.isProbablyPromotable(
                                    rule.getActivity().getActivityTab().getWebContents()),
                            Matchers.is(isProbablyPromotable));
                });
    }

    private void waitUntilBottomSheetStatus(@BottomSheetController.SheetState int status) {
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                mBottomSheetController.getSheetState(), Matchers.is(status)));
    }

    private void waitUntilNoDialogsShowing(ChromeActivity activity) {
        mUiDevice
                .findObject(new UiSelector().text(EXPECTED_DIALOG_TITLE))
                .waitUntilGone(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL);
        CriteriaHelper.pollUiThread(
                () -> {
                    ModalDialogManager manager = activity.getModalDialogManager();
                    Criteria.checkThat(manager.getCurrentDialogForTest(), Matchers.nullValue());
                    if (manager.getPresenterForTest(ModalDialogType.TAB)
                            instanceof TabModalPresenter presenter) {
                        View container = presenter.getDialogContainerForTest();
                        Criteria.checkThat(
                                container == null ? View.GONE : container.getVisibility(),
                                Matchers.is(View.GONE));
                    }
                });
    }

    private void tapAndWaitForModalBanner(final Tab tab) throws Exception {
        TouchCommon.singleClickView(tab.getView());

        UiObject dialogUiObject =
                mUiDevice.findObject(new UiSelector().text(EXPECTED_DIALOG_TITLE));
        Assert.assertTrue(dialogUiObject.waitForExists(CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL));
    }

    private void triggerModalWebAppBanner(
            ChromeActivityTestRule<? extends ChromeActivity> rule, String url, boolean installApp)
            throws Exception {
        rule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        navigateToUrlAndWaitForBannerManager(rule, url);

        Tab tab = rule.getActivityTab();
        tapAndWaitForModalBanner(tab);

        if (!installApp) return;

        // Click the button to trigger the adding of the shortcut.
        clickButton(rule.getActivity(), ButtonType.POSITIVE);
    }

    private void triggerModalNativeAppBanner(
            ChromeActivityTestRule<? extends ChromeActivity> rule,
            String url,
            String expectedReferrer,
            boolean installApp)
            throws Exception {
        rule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        navigateToUrlAndWaitForBannerManager(rule, url);
        waitUntilAppDetailsRetrieved(rule, 1);
        Assert.assertEquals(expectedReferrer, mDetailsDelegate.mReferrer);

        final ChromeActivity activity = rule.getActivity();
        tapAndWaitForModalBanner(rule.getActivityTab());
        if (!installApp) return;

        // Click the button to trigger the installation.
        final ActivityMonitor activityMonitor =
                new ActivityMonitor(
                        new IntentFilter(INSTALL_ACTION),
                        new ActivityResult(Activity.RESULT_OK, null),
                        true);
        Instrumentation instrumentation = InstrumentationRegistry.getInstrumentation();
        instrumentation.addMonitor(activityMonitor);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    String buttonText =
                            activity.getModalDialogManager()
                                    .getCurrentDialogForTest()
                                    .get(ModalDialogProperties.POSITIVE_BUTTON_TEXT);
                    Assert.assertEquals(NATIVE_APP_INSTALL_TEXT, buttonText);
                });

        clickButton(activity, ButtonType.POSITIVE);

        // Wait until the installation triggers.
        instrumentation.waitForMonitorWithTimeout(
                activityMonitor, CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL);
    }

    private void triggerModalBannerMultipleTimes(
            ChromeActivityTestRule<? extends ChromeActivity> rule,
            String url,
            boolean isForNativeApp)
            throws Exception {
        rule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        navigateToUrlAndWaitForBannerManager(rule, url);
        if (isForNativeApp) {
            waitUntilAppDetailsRetrieved(rule, 1);
        }

        ChromeActivity activity = rule.getActivity();
        Tab tab = rule.getActivityTab();
        tapAndWaitForModalBanner(tab);

        // Explicitly dismiss the banner. We should be able to show the banner after dismissing.
        for (int i = 0; i < 2; i++) {
            clickButton(activity, ButtonType.NEGATIVE);
            waitUntilNoDialogsShowing(activity);
            waitForBannerManager(tab);
            tapAndWaitForModalBanner(tab);
        }

        clickButton(activity, ButtonType.NEGATIVE);
        waitUntilNoDialogsShowing(activity);
    }

    private void triggerBottomSheet(
            ChromeActivityTestRule<? extends ChromeActivity> rule, String url, boolean click)
            throws Exception {
        rule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        navigateToUrlAndWaitForBannerManager(rule, url);

        if (click) {
            TouchCommon.singleClickView(rule.getActivityTab().getView());
            waitUntilBottomSheetStatus(BottomSheetController.SheetState.FULL);
            return;
        }

        waitUntilBottomSheetStatus(BottomSheetController.SheetState.PEEK);
    }

    private void clickButton(final ChromeActivity activity, @ButtonType final int buttonType) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PropertyModel model =
                            activity.getModalDialogManager().getCurrentDialogForTest();
                    model.get(ModalDialogProperties.CONTROLLER).onClick(model, buttonType);
                });
    }

    private void clickBottomSheetHandlebar() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View handlebar =
                            mTabbedActivityTestRule
                                    .getActivity()
                                    .findViewById(
                                            org.chromium.components.browser_ui.bottomsheet.R.id
                                                    .handlebar);
                    Assert.assertNotNull(
                            "Expected bottom sheet handlebar view to exist.", handlebar);
                    TouchCommon.singleClickView(handlebar);
                });
    }

    /**
     * Loads a page with a Play app manifest, then changes the manifest link of the same page to a
     * web app manifest. This restarts the banner pipeline on the loaded page. The web app run must
     * not use the native app data of the first run (b/586955348).
     */
    private void changeManifestFromNativeAppToWebApp(int expectedNativeRunState) throws Exception {
        ChromeActivityTestRule<? extends ChromeActivity> rule =
                mTabbedActivityTestRule.getActivityTestRule();
        rule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        navigateToUrlAndWaitForBannerManager(
                rule,
                WebappTestPage.getTestUrlWithManifest(mTestServer, NATIVE_APP_MANIFEST_WITH_ID));
        waitUntilAppDetailsRetrieved(rule, 1);
        Tab tab = rule.getActivityTab();
        waitForAppBannerPipelineStatus(tab, expectedNativeRunState);
        checkPromotabilityStatus(rule, false);

        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                tab.getWebContents(), "changeManifestUrl('" + WEB_APP_MANIFEST + "')");

        // Wait until the web app run gets the reply to beforeinstallprompt. The reply makes the
        // ambient badge params, which crashed when stale native app data was used.
        CriteriaHelper.pollUiThread(
                () -> {
                    AppBannerManager manager = getAppBannerManager(tab.getWebContents());
                    Criteria.checkThat(
                            AppBannerManager.isProbablyPromotable(tab.getWebContents()),
                            Matchers.is(true));
                    Criteria.checkThat(
                            manager.getPipelineStatusForTesting(),
                            Matchers.is(AppBannerManagerState.PENDING_PROMPT));
                    Criteria.checkThat(manager.isRunningForTesting(), Matchers.is(false));
                });
        // The reply made a new ambient badge manager, so `MaybeShowAmbientBadge()` ran.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        Assert.assertNotEquals(
                                AmbientBadgeState.INACTIVE,
                                getAppBannerManager(tab.getWebContents())
                                        .getBadgeStatusForTesting()));
        Assert.assertEquals(1, mDetailsDelegate.mNumRetrieved);
    }

    @Test
    @SmallTest
    @Feature({"AppBanners"})
    public void testAppInstalledEventModalWebAppBannerBrowserTab() throws Exception {
        triggerModalWebAppBanner(
                mTabbedActivityTestRule.getActivityTestRule(),
                WebappTestPage.getTestUrlWithAction(
                        mTestServer, "call_stashed_prompt_on_click_verify_appinstalled"),
                true);

        // The appinstalled event should fire (and cause the title to change).
        new TabTitleObserver(
                        mTabbedActivityTestRule.getActivityTab(),
                        "Got appinstalled: listener, attr")
                .waitForTitleUpdate(3);

        // In most test environments, the install action will fail and a shortcut
        // will be added instead. This does not affect the promotability status since
        // a new APK was not installed.
        checkPromotabilityStatus(mTabbedActivityTestRule.getActivityTestRule(), true);
        ThreadUtils.runOnUiThread(
                () -> {
                    Assert.assertEquals(
                            1,
                            RecordHistogram.getHistogramValueCountForTesting(
                                    "Webapp.Install.InstallEvent",
                                    /* sample= */ 4)); // API_BROWSER_TAB

                    Assert.assertEquals(
                            1,
                            RecordHistogram.getHistogramValueCountForTesting(
                                    INSTALL_PATH_HISTOGRAM_NAME, /* sample= */ 3));
                });
    }

    @Test
    @SmallTest
    @Feature({"AppBanners"})
    public void testAppInstalledEventModalWebAppBannerCustomTab() throws Exception {
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        ApplicationProvider.getApplicationContext(),
                        ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL));
        triggerModalWebAppBanner(
                mCustomTabActivityTestRule,
                WebappTestPage.getTestUrlWithAction(
                        mTestServer, "call_stashed_prompt_on_click_verify_appinstalled"),
                true);

        // The appinstalled event should fire (and cause the title to change).
        new TabTitleObserver(
                        mCustomTabActivityTestRule.getActivityTab(),
                        "Got appinstalled: listener, attr")
                .waitForTitleUpdate(3);

        checkPromotabilityStatus(mCustomTabActivityTestRule, true);
        ThreadUtils.runOnUiThread(
                () -> {
                    Assert.assertEquals(
                            1,
                            RecordHistogram.getHistogramValueCountForTesting(
                                    "Webapp.Install.InstallEvent",
                                    /* sample= */ 5)); // API_CUSTOM_TAB

                    Assert.assertEquals(
                            1,
                            RecordHistogram.getHistogramValueCountForTesting(
                                    INSTALL_PATH_HISTOGRAM_NAME, /* sample= */ 3));
                });
    }

    @Test
    @SmallTest
    @Feature({"AppBanners"})
    public void testAppInstalledModalNativeAppBannerBrowserTab() throws Exception {
        triggerModalNativeAppBanner(
                mTabbedActivityTestRule.getActivityTestRule(),
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer,
                        NATIVE_APP_MANIFEST_WITH_ID,
                        "call_stashed_prompt_on_click_verify_appinstalled"),
                NATIVE_APP_BLANK_REFERRER,
                true);

        // The userChoice promise should resolve (and cause the title to change). appinstalled is
        // not fired for native apps
        new TabTitleObserver(mTabbedActivityTestRule.getActivityTab(), "Got userChoice: accepted")
                .waitForTitleUpdate(3);

        checkPromotabilityStatus(mTabbedActivityTestRule.getActivityTestRule(), false);
        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @SmallTest
    @Feature({"AppBanners"})
    public void testAppInstalledModalNativeAppBannerBrowserTabWithUrl() throws Exception {
        triggerModalNativeAppBanner(
                mTabbedActivityTestRule.getActivityTestRule(),
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer,
                        NATIVE_APP_MANIFEST_WITH_URL,
                        "call_stashed_prompt_on_click_verify_appinstalled"),
                NATIVE_APP_REFERRER,
                true);

        // The userChoice promise should resolve (and cause the title to change). appinstalled is
        // not fired for native apps
        new TabTitleObserver(mTabbedActivityTestRule.getActivityTab(), "Got userChoice: accepted")
                .waitForTitleUpdate(3);

        checkPromotabilityStatus(mTabbedActivityTestRule.getActivityTestRule(), false);
        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @SmallTest
    @Feature({"AppBanners"})
    public void testAppInstalledModalNativeAppBannerCustomTab() throws Exception {
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        ApplicationProvider.getApplicationContext(),
                        ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL));

        triggerModalNativeAppBanner(
                mCustomTabActivityTestRule,
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer,
                        NATIVE_APP_MANIFEST_WITH_ID,
                        "call_stashed_prompt_on_click_verify_appinstalled"),
                NATIVE_APP_BLANK_REFERRER,
                true);

        // The appinstalled event should fire (and cause the title to change).
        new TabTitleObserver(
                        mCustomTabActivityTestRule.getActivityTab(), "Got userChoice: accepted")
                .waitForTitleUpdate(3);

        checkPromotabilityStatus(mCustomTabActivityTestRule, false);
        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testBlockedModalWebAppBannerResolvesUserChoice() throws Exception {
        triggerModalWebAppBanner(
                mTabbedActivityTestRule.getActivityTestRule(),
                WebappTestPage.getTestUrlWithAction(mTestServer, "call_stashed_prompt_on_click"),
                false);

        // Explicitly dismiss the banner.
        final ChromeActivity activity = mTabbedActivityTestRule.getActivity();
        clickButton(activity, ButtonType.NEGATIVE);

        // Ensure userChoice is resolved.
        new TabTitleObserver(mTabbedActivityTestRule.getActivityTab(), "Got userChoice: dismissed")
                .waitForTitleUpdate(3);

        checkPromotabilityStatus(mTabbedActivityTestRule.getActivityTestRule(), true);
        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testBlockedModalNativeAppBannerResolveUserChoice() throws Exception {
        triggerModalNativeAppBanner(
                mTabbedActivityTestRule.getActivityTestRule(),
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer, NATIVE_APP_MANIFEST_WITH_ID, "call_stashed_prompt_on_click"),
                NATIVE_APP_BLANK_REFERRER,
                false);

        // Explicitly dismiss the banner.
        final ChromeActivity activity = mTabbedActivityTestRule.getActivity();
        clickButton(activity, ButtonType.NEGATIVE);

        // Ensure userChoice is resolved.
        new TabTitleObserver(mTabbedActivityTestRule.getActivityTab(), "Got userChoice: dismissed")
                .waitForTitleUpdate(3);

        checkPromotabilityStatus(mTabbedActivityTestRule.getActivityTestRule(), false);
        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testModalNativeAppBannerCanBeTriggeredMultipleTimesBrowserTab() throws Exception {
        triggerModalBannerMultipleTimes(
                mTabbedActivityTestRule.getActivityTestRule(),
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer, NATIVE_APP_MANIFEST_WITH_ID, "call_stashed_prompt_on_click"),
                true);

        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testModalNativeAppBannerCanBeTriggeredMultipleTimesCustomTab() throws Exception {
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        ApplicationProvider.getApplicationContext(),
                        ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL));

        triggerModalBannerMultipleTimes(
                mCustomTabActivityTestRule,
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer, NATIVE_APP_MANIFEST_WITH_ID, "call_stashed_prompt_on_click"),
                true);

        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testModalWebAppBannerCanBeTriggeredMultipleTimesBrowserTab() throws Exception {
        triggerModalBannerMultipleTimes(
                mTabbedActivityTestRule.getActivityTestRule(),
                WebappTestPage.getTestUrlWithAction(mTestServer, "call_stashed_prompt_on_click"),
                false);

        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @SmallTest
    @Feature({"AppBanners"})
    public void testModalWebAppBannerCanBeTriggeredMultipleTimesCustomTab() throws Exception {
        mCustomTabActivityTestRule.startCustomTabActivityWithIntent(
                CustomTabsIntentTestUtils.createMinimalCustomTabIntent(
                        ApplicationProvider.getApplicationContext(),
                        ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL));

        triggerModalBannerMultipleTimes(
                mCustomTabActivityTestRule,
                WebappTestPage.getTestUrlWithAction(mTestServer, "call_stashed_prompt_on_click"),
                false);

        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @SmallTest
    @Feature({"AppBanners"})
    public void testModalWebAppBannerTriggeredWithUnsupportedNativeApp() throws Exception {
        // The web app banner should show if preferred_related_applications is true but there is no
        // supported application platform specified in the related applications list.
        triggerModalWebAppBanner(
                mTabbedActivityTestRule.getActivityTestRule(),
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer,
                        WEB_APP_MANIFEST_WITH_UNSUPPORTED_PLATFORM,
                        "call_stashed_prompt_on_click"),
                false);

        // Explicitly dismiss the banner before test completion.
        clickButton(mTabbedActivityTestRule.getActivity(), ButtonType.NEGATIVE);
        waitUntilNoDialogsShowing(mTabbedActivityTestRule.getActivity());

        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testManifestChangeFromNativeAppToWebApp() throws Exception {
        changeManifestFromNativeAppToWebApp(AppBannerManagerState.PENDING_PROMPT);
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testManifestChangeFromNativeAppWithBadIconToWebApp() throws Exception {
        // The native app check fails because the Play app icon is not valid.
        mDetailsDelegate.mIconPath = BAD_NATIVE_ICON_PATH;
        changeManifestFromNativeAppToWebApp(AppBannerManagerState.COMPLETE);
    }

    /**
     * Loads a page with a web app manifest, then changes the manifest link of the same page to a
     * Play app manifest. The web app must not stay promotable after the native app check passes
     * (b/586955348).
     */
    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testManifestChangeFromWebAppToNativeApp() throws Exception {
        ChromeActivityTestRule<? extends ChromeActivity> rule =
                mTabbedActivityTestRule.getActivityTestRule();
        rule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        navigateToUrlAndWaitForBannerManager(
                rule, WebappTestPage.getTestUrlWithManifest(mTestServer, WEB_APP_MANIFEST));
        Tab tab = rule.getActivityTab();
        waitForAppBannerPipelineStatus(tab, AppBannerManagerState.PENDING_PROMPT);
        waitUntilPromotableStatus(rule, true);
        Assert.assertEquals(0, mDetailsDelegate.mNumRetrieved);

        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                tab.getWebContents(), "changeManifestUrl('" + NATIVE_APP_MANIFEST_WITH_ID + "')");

        waitUntilAppDetailsRetrieved(rule, 1);
        waitForAppBannerPipelineStatus(tab, AppBannerManagerState.PENDING_PROMPT);
        waitUntilPromotableStatus(rule, false);
    }

    @Test
    @SmallTest
    @Feature({"AppBanners"})
    public void testBottomSheet() throws Exception {
        triggerBottomSheet(
                mTabbedActivityTestRule.getActivityTestRule(),
                WebappTestPage.getTestUrlWithManifest(
                        mTestServer, WEB_APP_MANIFEST_FOR_BOTTOM_SHEET_INSTALL),
                /* click= */ false);

        View content = mBottomSheetController.getCurrentSheetContent().getContentView();

        // Expand the bottom sheet via drag handle.
        clickBottomSheetHandlebar();

        waitUntilBottomSheetStatus(BottomSheetController.SheetState.FULL);

        TextView appName =
                content.findViewById(PwaInstallBottomSheetView.getAppNameViewIdForTesting());
        TextView appOrigin =
                content.findViewById(PwaInstallBottomSheetView.getAppOriginViewIdForTesting());
        TextView description =
                content.findViewById(PwaInstallBottomSheetView.getDescViewIdForTesting());

        Assert.assertEquals("PWA Bottom Sheet", appName.getText());
        Assert.assertTrue(appOrigin.getText().toString().startsWith("http://127.0.0.1:"));
        Assert.assertEquals(
                "Lorem ipsum dolor sit amet, consectetur adipiscing elit, "
                        + "sed do eiusmod tempor incididunt ut labore et dolore magna aliqua",
                description.getText());

        // Collapse the bottom sheet.
        clickBottomSheetHandlebar();

        waitUntilBottomSheetStatus(BottomSheetController.SheetState.PEEK);

        // Dismiss the bottom sheet.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mBottomSheetController.hideContent(
                                mBottomSheetController.getCurrentSheetContent(), false));

        waitUntilBottomSheetStatus(BottomSheetController.SheetState.HIDDEN);

        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testAppInstalledEventBottomSheet() throws Exception {
        triggerBottomSheet(
                mTabbedActivityTestRule.getActivityTestRule(),
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer,
                        WEB_APP_MANIFEST_FOR_BOTTOM_SHEET_INSTALL,
                        "call_stashed_prompt_on_click_verify_appinstalled"),
                /* click= */ true);

        View content = mBottomSheetController.getCurrentSheetContent().getContentView();

        // Install app from the bottom sheet.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ButtonCompat buttonInstall =
                            content.findViewById(
                                    PwaInstallBottomSheetView.getButtonInstallViewIdForTesting());
                    TouchCommon.singleClickView(buttonInstall);
                });

        waitUntilBottomSheetStatus(BottomSheetController.SheetState.HIDDEN);

        // The appinstalled event should fire (and cause the title to change).
        new TabTitleObserver(
                        mTabbedActivityTestRule.getActivityTab(),
                        "Got appinstalled: listener, attr")
                .waitForTitleUpdate(3);

        ThreadUtils.runOnUiThread(
                () -> {
                    Assert.assertEquals(
                            1,
                            RecordHistogram.getHistogramValueCountForTesting(
                                    "Webapp.Install.InstallEvent",
                                    /* sample= */ 4)); // API_BROWSER_TAB

                    Assert.assertEquals(
                            1,
                            RecordHistogram.getHistogramValueCountForTesting(
                                    INSTALL_PATH_HISTOGRAM_NAME, /* sample= */ 6));
                });
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testDismissBottomSheetResolvesUserChoice() throws Exception {
        triggerBottomSheet(
                mTabbedActivityTestRule.getActivityTestRule(),
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer,
                        WEB_APP_MANIFEST_FOR_BOTTOM_SHEET_INSTALL,
                        "call_stashed_prompt_on_click"),
                /* click= */ true);

        // Dismiss the bottom sheet.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mBottomSheetController.hideContent(
                                mBottomSheetController.getCurrentSheetContent(), false));

        waitUntilBottomSheetStatus(BottomSheetController.SheetState.HIDDEN);

        // Ensure userChoice is resolved.
        new TabTitleObserver(mTabbedActivityTestRule.getActivityTab(), "Got userChoice: dismissed")
                .waitForTitleUpdate(3);

        Assert.assertEquals(
                0, RecordHistogram.getHistogramTotalCountForTesting(INSTALL_PATH_HISTOGRAM_NAME));
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testBlockedBottomSheetDoesNotAppearAgainForMonths() throws Exception {
        String url =
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer,
                        WEB_APP_MANIFEST_FOR_BOTTOM_SHEET_INSTALL,
                        "call_stashed_prompt_on_click");
        triggerBottomSheet(mTabbedActivityTestRule.getActivityTestRule(), url, /* click= */ true);

        // Dismiss the bottom sheet after expanding it.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mBottomSheetController.hideContent(
                                mBottomSheetController.getCurrentSheetContent(), false));
        waitUntilBottomSheetStatus(BottomSheetController.SheetState.HIDDEN);

        // Waiting two months shouldn't be long enough.
        AppBannerManager.setTimeDeltaForTesting(61);
        navigateToUrlAndWaitForBannerManager(mTabbedActivityTestRule.getActivityTestRule(), url);
        waitUntilBottomSheetStatus(BottomSheetController.SheetState.HIDDEN);

        AppBannerManager.setTimeDeltaForTesting(62);
        navigateToUrlAndWaitForBannerManager(mTabbedActivityTestRule.getActivityTestRule(), url);
        waitUntilBottomSheetStatus(BottomSheetController.SheetState.HIDDEN);

        // Waiting three months should allow the bottom sheet to reappear.
        AppBannerManager.setTimeDeltaForTesting(91);
        navigateToUrlAndWaitForBannerManager(mTabbedActivityTestRule.getActivityTestRule(), url);
        waitUntilBottomSheetStatus(BottomSheetController.SheetState.PEEK);
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testBottomSheetSkipsHiddenWebContents() throws Exception {
        String url =
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer,
                        WEB_APP_MANIFEST_FOR_BOTTOM_SHEET_INSTALL,
                        "call_stashed_prompt_on_click");

        // Create an extra tab so that the starting about:blank tab is in the background.
        Tab backgroundTab = mPage.getTab();
        mPage = mPage.openNewTabFast();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    backgroundTab.loadUrl(new LoadUrlParams(url));
                });

        waitForAppBannerPipelineStatus(backgroundTab, AppBannerManagerState.PENDING_PROMPT);

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        Assert.assertEquals(
                                BottomSheetController.SheetState.HIDDEN,
                                mBottomSheetController.getSheetState()));
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511289039
    public void testAppBannerDismissedAfterNavigation() throws Exception {
        String url =
                WebappTestPage.getTestUrlWithAction(mTestServer, "call_stashed_prompt_on_click");

        mTabbedActivityTestRule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        navigateToUrlAndWaitForBannerManager(mTabbedActivityTestRule.getActivityTestRule(), url);

        Tab tab = mTabbedActivityTestRule.getActivityTab();
        tapAndWaitForModalBanner(tab);

        // Navigate and check that the dialog was dismissed.
        mTabbedActivityTestRule.loadUrl(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        waitUntilNoDialogsShowing(mTabbedActivityTestRule.getActivity());
    }

    @Test
    @SmallTest
    @Feature({"AppBanners"})
    // Only run the test on Android desktop because the omnibox button shows up only on the
    // desktop form factor.
    @Restriction(DeviceFormFactor.DESKTOP)
    public void testInstallButtonSuppressedWhenAppInstalled() throws Exception {
        ChromeActivityTestRule<? extends ChromeActivity> rule =
                mTabbedActivityTestRule.getActivityTestRule();

        // 1. Verify button is shown when app is NOT installed.
        String url =
                WebappTestPage.getTestUrlWithManifest(
                        mTestServer, WEB_APP_MANIFEST_FOR_BOTTOM_SHEET_INSTALL);
        rule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        navigateToUrlAndWaitForBannerManager(rule, url);

        // Verify that the install button is visible.
        CriteriaHelper.pollUiThread(
                () -> {
                    View installButton =
                            rule.getActivity()
                                    .findViewById(org.chromium.chrome.R.id.install_button);
                    Criteria.checkThat(installButton, Matchers.notNullValue());
                    Criteria.checkThat(installButton.getVisibility(), Matchers.is(View.VISIBLE));
                });

        // 2. Set the delegate to return that the app is installed.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    rule.getActivity()
                            .getToolbarManager()
                            .getLocationBarModelForTesting()
                            .setAppInstalledDelegate((tab) -> AppInstallState.INSTALLED);
                });

        // Navigate again to trigger the check with the new delegate.
        rule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        navigateToUrlAndWaitForBannerManager(rule, url);

        // Verify that the install button is now GONE.
        CriteriaHelper.pollUiThread(
                () -> {
                    View installButton =
                            rule.getActivity()
                                    .findViewById(org.chromium.chrome.R.id.install_button);
                    Criteria.checkThat(installButton, Matchers.notNullValue());
                    Criteria.checkThat(installButton.getVisibility(), Matchers.is(View.GONE));
                });
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testInstallIconReappearsAfterUninstall() throws Exception {
        // 1. Simulate app is installed.
        AppBannerManager.setIsRelatedNonWebAppInstalledForTesting(true);

        String url =
                WebappTestPage.getTestUrlWithManifestAndAction(
                        mTestServer,
                        WEB_APP_MANIFEST_WITH_RELATED_APP_LIST,
                        "call_stashed_prompt_on_click");

        // 2. Load page. Since the related app is "installed", the banner should NOT trigger.
        mTabbedActivityTestRule.loadUrlInNewTab(ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        navigateToUrlAndWaitForBannerManager(mTabbedActivityTestRule.getActivityTestRule(), url);

        Tab tab = mTabbedActivityTestRule.getActivityTab();

        // Verify the page is not promotable because related app is installed.
        checkPromotabilityStatus(mTabbedActivityTestRule.getActivityTestRule(), false);

        // Register the origin for TWA uninstall simulation.
        String testOrigin = mTestServer.getURL("/");
        // Normalize origin string (remove trailing slash)
        testOrigin = testOrigin.substring(0, testOrigin.length() - 1);

        final String finalTestOrigin = testOrigin;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    InstalledWebappDataRegister.registerPackageForOrigin(
                            "TWA Name",
                            NATIVE_APP_PACKAGE_NAME,
                            "127.0.0.1",
                            Origin.create(finalTestOrigin));
                });

        // 3. Simulate uninstall.
        AppBannerManager.setIsRelatedNonWebAppInstalledForTesting(false);

        // 4. Call receiver directly.
        Intent uninstallIntent = new Intent(Intent.ACTION_PACKAGE_FULLY_REMOVED);
        uninstallIntent.setData(Uri.parse("package:" + NATIVE_APP_PACKAGE_NAME));
        uninstallIntent.putExtra(Intent.EXTRA_UID, 123);

        Context context = ApplicationProvider.getApplicationContext();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    InstalledWebappBroadcastReceiver.ClearDataStrategy noOpStrategy =
                            new InstalledWebappBroadcastReceiver.ClearDataStrategy() {
                                @Override
                                public void execute(
                                        Context context, String packageName, boolean uninstalled) {
                                    // Do nothing to avoid showing ClearDataDialogActivity
                                }
                            };
                    new InstalledWebappBroadcastReceiver(noOpStrategy)
                            .onReceive(context, uninstallIntent);
                });

        // 5. Verify the banner pipeline re-runs and the page becomes promotable.
        waitUntilPromotableStatus(mTabbedActivityTestRule.getActivityTestRule(), true);

        // Tap the page to trigger the modal banner prompt.
        tapAndWaitForModalBanner(tab);

        // Explicitly dismiss the banner before test completion.
        final ChromeActivity activity = mTabbedActivityTestRule.getActivity();
        clickButton(activity, ButtonType.NEGATIVE);

        // Ensure userChoice is resolved and dialog is gone.
        new TabTitleObserver(tab, "Got userChoice: dismissed").waitForTitleUpdate(3);
        waitUntilNoDialogsShowing(activity);
    }

    @Test
    @MediumTest
    @Feature({"AppBanners"})
    public void testForWebContentsIdentityAndTeardown() {
        int baselineObjectCount =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            AppBannerManager.forWebContents(
                                    mTabbedActivityTestRule.getActivityTab().getWebContents());
                            return AppBannerManager.getObjectCountForTesting();
                        });

        Tab tab =
                mTabbedActivityTestRule.loadUrlInNewTab(
                        ContentUrlConstants.ABOUT_BLANK_DISPLAY_URL);
        WebContents webContents = ThreadUtils.runOnUiThreadBlocking(tab::getWebContents);
        Assert.assertNotNull(webContents);

        AppBannerManager first =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Assert.assertEquals(
                                    baselineObjectCount,
                                    AppBannerManager.getObjectCountForTesting());
                            AppBannerManager manager = AppBannerManager.forWebContents(webContents);
                            Assert.assertNotNull(manager);
                            Assert.assertSame(
                                    manager, AppBannerManager.forWebContents(webContents));
                            Assert.assertEquals(
                                    baselineObjectCount + 1,
                                    AppBannerManager.getObjectCountForTesting());
                            mTabbedActivityTestRule
                                    .getActivity()
                                    .getTabModelSelector()
                                    .getModel(false)
                                    .getTabRemover()
                                    .closeTabs(
                                            TabClosureParams.closeTab(tab).allowUndo(false).build(),
                                            /* allowDialog= */ false);
                            return manager;
                        });
        CriteriaHelper.pollUiThread(webContents::isDestroyed);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertNull(AppBannerManager.forWebContents(webContents));
                    Assert.assertEquals(
                            baselineObjectCount, AppBannerManager.getObjectCountForTesting());
                    // Safe no-op after native teardown cleared the object's native pointer.
                    first.recheckInstallability();
                });
    }
}
