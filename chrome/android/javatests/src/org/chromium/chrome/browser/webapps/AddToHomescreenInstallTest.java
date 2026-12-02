// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.os.Handler;
import android.text.TextUtils;

import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;

import org.hamcrest.Matchers;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.Restriction;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.chrome.browser.ShortcutHelper;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.banners.AppBannerManagerState;
import org.chromium.chrome.browser.banners.AppMenuVerbiage;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.browser.TabLoadObserver;
import org.chromium.chrome.test.util.browser.TabTitleObserver;
import org.chromium.chrome.test.util.browser.webapps.WebappTestPage;
import org.chromium.components.webapps.AddToHomescreenCoordinator;
import org.chromium.components.webapps.AddToHomescreenDialogView;
import org.chromium.components.webapps.AddToHomescreenProperties;
import org.chromium.components.webapps.AddToHomescreenViewDelegate;
import org.chromium.components.webapps.AppBannerManager;
import org.chromium.components.webapps.AppType;
import org.chromium.components.webapps.TwaInstaller;
import org.chromium.components.webapps.WebappsFeatureMap;
import org.chromium.components.webapps.WebappsUtils;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.browser.test.util.TouchCommon;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.concurrent.atomic.AtomicReference;

/**
 * Tests org.chromium.chrome.browser.webapps.addtohomescreen.AddToHomescreenManager and its C++
 * counterpart.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
public class AddToHomescreenInstallTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private static final String MANIFEST_TEST_PAGE_PATH =
            "/chrome/test/data/banners/manifest_test_page.html";
    private static final String NO_MANIFEST_TEST_PAGE_PATH =
            "/chrome/test/data/banners/no_manifest_test_page.html";
    private static final String MANIFEST_TEST_PAGE_TITLE = "Web app banner test page";

    private static final String INSTALL_PATH_HISTOGRAM_NAME = "WebApk.Install.PathToInstall";

    // From components/webapps/browser/banners/app_banner_metrics.h.
    private static final int DISMISS_EVENT_ERROR = 41;
    // From components/webapps/browser/installable/installable_logging.h.
    private static final int FAILED_TO_CREATE_BANNER = 26;

    private EmbeddedTestServer mServer;
    private WebPageStation mPage;

    /**
     * Test TestAddToHomescreenCoordinator subclass which mocks showing the add-to-homescreen view
     * and adds the shortcut to the home screen once it is ready.
     */
    private static class TestAddToHomescreenCoordinator extends AddToHomescreenCoordinator {
        private String mTitle;

        // The type of of dialog expected to show (at the time of submission).
        private final @AppType int mExpectedDialogType;

        TestAddToHomescreenCoordinator(
                WebContents webContents,
                Context context,
                WindowAndroid windowAndroid,
                ModalDialogManager modalDialogManager,
                String title,
                @AppType int expectedDialogType) {
            super(webContents, context, windowAndroid, modalDialogManager);
            mTitle = title;
            mExpectedDialogType = expectedDialogType;
        }

        @Override
        protected AddToHomescreenDialogView initView(AddToHomescreenViewDelegate delegate) {
            return new AddToHomescreenDialogView(
                    getContextForTests(), getModalDialogManagerForTests(), delegate) {
                @Override
                protected void setTitle(String title) {
                    if (TextUtils.isEmpty(mTitle)) {
                        mTitle = title;
                    }
                }

                @Override
                protected void setCanSubmit(boolean canSubmit) {
                    Assert.assertEquals(
                            mExpectedDialogType,
                            getPropertyModelForTesting().get(AddToHomescreenProperties.TYPE));

                    // Submit the dialog.
                    new Handler().post(() -> mDelegate.onAddToHomescreen(mTitle));
                }
            };
        }
    }

    private ChromeActivity mActivity;
    private Tab mTab;
    private final CallbackHelper mAddShortcutCallback = new CallbackHelper();
    private String mAddedShortcutTitle;

    @Before
    public void setUp() throws Exception {
        mServer = mActivityTestRule.getTestServer();
        mPage = mActivityTestRule.startOnBlankPage();
        mActivity = mActivityTestRule.getActivity();
        mTab = mActivityTestRule.getActivityTab();
        // Don't ask the launcher to pin a shortcut. It would show a confirmation dialog in its own
        // task that nothing dismisses, so it would outlive the test and affect later tests.
        ShortcutHelper.setDelegateForTests(
                new ShortcutHelper.Delegate() {
                    @Override
                    public void addShortcutToHomescreen(
                            String id,
                            String title,
                            Bitmap icon,
                            boolean isIconAdaptive,
                            Intent shortcutIntent) {
                        mAddedShortcutTitle = title;
                        mAddShortcutCallback.notifyCalled();
                    }
                });
    }

    private void loadUrl(String url, String expectedPageTitle) throws Exception {
        new TabLoadObserver(mTab, expectedPageTitle, null).fullyLoadUrl(url);
    }

    private void installApp(
            Tab tab, String title, boolean expectAdded, @AppType int expectedDialogType) {
        HistogramWatcher installHistogramsWatcher =
                HistogramWatcher.newSingleRecordWatcher("Webapp.Install.InstallEvent", 0);
        // Install the webapp.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    boolean started =
                            new TestAddToHomescreenCoordinator(
                                            tab.getWebContents(),
                                            mActivity,
                                            mActivity.getWindowAndroid(),
                                            mActivity.getModalDialogManager(),
                                            title,
                                            expectedDialogType)
                                    .showForAppMenu(AppMenuVerbiage.APP_MENU_OPTION_INSTALL);
                    Assert.assertEquals(expectAdded, started);
                });

        // Make sure that the webapp was installed.
        if (expectAdded) {
            installHistogramsWatcher.pollInstrumentationThreadUntilSatisfied();
        }
    }

    private void startAppMenuTwaInstall(Tab tab) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    boolean started =
                            new AddToHomescreenCoordinator(
                                            tab.getWebContents(),
                                            mActivity,
                                            mActivity.getWindowAndroid(),
                                            mActivity.getModalDialogManager())
                                    .showForAppMenu(AppMenuVerbiage.APP_MENU_OPTION_INSTALL);
                    Assert.assertTrue(started);
                });
    }

    private void triggerAppBannerTwaPrompt(
            String action,
            TwaInstaller.InstallDelegateForTesting delegate,
            CallbackHelper delegateCalled)
            throws Exception {
        WebappsUtils.setIsWebAppServiceEnabledForTesting(true);
        TwaInstaller.setInstallDelegateForTesting(delegate);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // These process-wide test flags lack ResettersForTesting, which is safe here
                    // because this batched class only tests non-auto install flows.
                    AppBannerManager.setIsSupported(true);
                    AppBannerManager.setOverrideSegmentationResultForTesting(false);
                });

        loadUrl(WebappTestPage.getTestUrlWithAction(mServer, action), WebappTestPage.PAGE_TITLE);
        CriteriaHelper.pollUiThread(
                () -> {
                    AppBannerManager manager =
                            AppBannerManager.forWebContents(mTab.getWebContents());
                    Criteria.checkThat(manager, Matchers.notNullValue());
                    Criteria.checkThat(
                            manager.getPipelineStatusForTesting(),
                            Matchers.is(AppBannerManagerState.PENDING_PROMPT));
                    Criteria.checkThat(manager.isRunningForTesting(), Matchers.is(false));
                });

        TouchCommon.singleClickView(mTab.getView());
        delegateCalled.waitForOnly();
    }

    @Test
    @SmallTest
    @Feature("{Webapp}")
    public void testInstallWebApk() throws Exception {
        HistogramWatcher histogram =
                HistogramWatcher.newSingleRecordWatcher(INSTALL_PATH_HISTOGRAM_NAME, 2);

        // Test the baseline of no adaptive icon.
        loadUrl(mServer.getURL(MANIFEST_TEST_PAGE_PATH), MANIFEST_TEST_PAGE_TITLE);
        installApp(mTab, "", /* expectAdded= */ true, /* expectedDialogType= */ AppType.WEBAPK);

        histogram.assertExpected();
    }

    @Test
    @SmallTest
    @Feature("{Webapp}")
    @EnableFeatures({WebappsFeatureMap.ANDROID_INSTALL_ANY_PAGE_AS_DIY_APP_STOPGAP})
    public void testInstallDiyWebApk() throws Exception {
        HistogramWatcher histogram =
                HistogramWatcher.newSingleRecordWatcher(INSTALL_PATH_HISTOGRAM_NAME, 2);

        // A sub-path page with no manifest and no icon link: installs as a DIY
        // WebAPK with a generated icon.
        loadUrl(mServer.getURL(NO_MANIFEST_TEST_PAGE_PATH), MANIFEST_TEST_PAGE_TITLE);
        installApp(mTab, "", /* expectAdded= */ true, /* expectedDialogType= */ AppType.WEBAPK_DIY);

        histogram.assertExpected();
        mAddShortcutCallback.waitForOnly();
        Assert.assertEquals(MANIFEST_TEST_PAGE_TITLE, mAddedShortcutTitle);
    }

    @Test
    @MediumTest
    @Feature("{Webapp}")
    @EnableFeatures({ChromeFeatureList.ANDROID_AUTO_MINTED_TWA})
    public void testInstallAutoMintedTwaRecordsInstallAndFiresAppInstalled() throws Exception {
        WebappsUtils.setIsWebAppServiceEnabledForTesting(true);
        CallbackHelper delegateCalled = new CallbackHelper();
        AtomicReference<String> installedTitle = new AtomicReference<>();
        AtomicReference<String> installedManifestUrl = new AtomicReference<>();
        AtomicReference<Runnable> succeedCallback = new AtomicReference<>();
        TwaInstaller.setInstallDelegateForTesting(
                (title,
                        manifestUrl,
                        installSucceededCallback,
                        installFailedCallback,
                        installCancelledCallback) -> {
                    installedTitle.set(title);
                    installedManifestUrl.set(manifestUrl);
                    succeedCallback.set(installSucceededCallback);
                    delegateCalled.notifyCalled();
                    return true;
                });

        loadUrl(
                WebappTestPage.getTestUrlWithAction(mServer, "verify_appinstalled"),
                WebappTestPage.PAGE_TITLE);
        startAppMenuTwaInstall(mTab);
        delegateCalled.waitForOnly();

        Assert.assertFalse(TextUtils.isEmpty(installedTitle.get()));
        Assert.assertEquals(
                mServer.getURL("/chrome/test/data/banners/manifest.json"),
                installedManifestUrl.get());

        HistogramWatcher displayModeWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Webapp.Install.DisplayMode2", DisplayMode.STANDALONE);
        ThreadUtils.runOnUiThreadBlocking(() -> succeedCallback.get().run());

        new TabTitleObserver(mTab, "Got appinstalled: listener, attr").waitForTitleUpdate(3);
        displayModeWatcher.pollInstrumentationThreadUntilSatisfied();
    }

    @Test
    @MediumTest
    @Feature("{Webapp}")
    @EnableFeatures({ChromeFeatureList.ANDROID_AUTO_MINTED_TWA})
    public void testInstallAutoMintedTwaAfterTabClosedDoesNotCrashOrRecord() throws Exception {
        WebappsUtils.setIsWebAppServiceEnabledForTesting(true);
        CallbackHelper delegateCalled = new CallbackHelper();
        AtomicReference<Runnable> succeedCallback = new AtomicReference<>();
        TwaInstaller.setInstallDelegateForTesting(
                (title,
                        manifestUrl,
                        installSucceededCallback,
                        installFailedCallback,
                        installCancelledCallback) -> {
                    succeedCallback.set(installSucceededCallback);
                    delegateCalled.notifyCalled();
                    return true;
                });

        Tab secondTab = mActivityTestRule.loadUrlInNewTab(WebappTestPage.getTestUrl(mServer));
        WebContents secondWebContents =
                ThreadUtils.runOnUiThreadBlocking(secondTab::getWebContents);
        Assert.assertNotNull(secondWebContents);

        startAppMenuTwaInstall(secondTab);
        delegateCalled.waitForOnly();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabModel tabModel = mActivity.getTabModelSelector().getModel(false);
                    tabModel.getTabRemover()
                            .closeTabs(
                                    TabClosureParams.closeTab(secondTab).allowUndo(false).build(),
                                    /* allowDialog= */ false);
                });
        CriteriaHelper.pollUiThread(() -> secondWebContents.isDestroyed());

        HistogramWatcher displayModeWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Webapp.Install.DisplayMode2")
                        .build();
        ThreadUtils.runOnUiThreadBlocking(() -> succeedCallback.get().run());
        displayModeWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Feature("{Webapp}")
    @EnableFeatures({ChromeFeatureList.ANDROID_AUTO_MINTED_TWA})
    public void testInstallAutoMintedTwaAfterNavigationDoesNotFireAppInstalled() throws Exception {
        WebappsUtils.setIsWebAppServiceEnabledForTesting(true);
        CallbackHelper delegateCalled = new CallbackHelper();
        AtomicReference<Runnable> succeedCallback = new AtomicReference<>();
        TwaInstaller.setInstallDelegateForTesting(
                (title,
                        manifestUrl,
                        installSucceededCallback,
                        installFailedCallback,
                        installCancelledCallback) -> {
                    succeedCallback.set(installSucceededCallback);
                    delegateCalled.notifyCalled();
                    return true;
                });

        loadUrl(
                WebappTestPage.getTestUrlWithAction(mServer, "verify_appinstalled"),
                WebappTestPage.PAGE_TITLE);
        startAppMenuTwaInstall(mTab);
        delegateCalled.waitForOnly();

        loadUrl(
                mServer.getURL(NO_MANIFEST_TEST_PAGE_PATH + "?action=verify_appinstalled"),
                WebappTestPage.PAGE_TITLE);

        HistogramWatcher displayModeWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Webapp.Install.DisplayMode2")
                        .build();
        ThreadUtils.runOnUiThreadBlocking(() -> succeedCallback.get().run());

        String title =
                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                        mTab.getWebContents(), "document.title");
        Assert.assertEquals("\"" + WebappTestPage.PAGE_TITLE + "\"", title);
        displayModeWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Feature("{Webapp}")
    @EnableFeatures({ChromeFeatureList.ANDROID_AUTO_MINTED_TWA})
    public void testInstallAutoMintedTwaViaAppBannerAccept() throws Exception {
        CallbackHelper delegateCalled = new CallbackHelper();
        AtomicReference<Runnable> succeedCallback = new AtomicReference<>();
        HistogramWatcher displayModeWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Webapp.Install.DisplayMode2", DisplayMode.STANDALONE);

        triggerAppBannerTwaPrompt(
                "call_stashed_prompt_on_click",
                (title,
                        manifestUrl,
                        installSucceededCallback,
                        installFailedCallback,
                        installCancelledCallback) -> {
                    succeedCallback.set(installSucceededCallback);
                    delegateCalled.notifyCalled();
                    return true;
                },
                delegateCalled);

        ThreadUtils.runOnUiThreadBlocking(() -> succeedCallback.get().run());

        new TabTitleObserver(mTab, "Got userChoice: accepted").waitForTitleUpdate(3);
        displayModeWatcher.pollInstrumentationThreadUntilSatisfied();
    }

    @Test
    @MediumTest
    @Feature("{Webapp}")
    @EnableFeatures({ChromeFeatureList.ANDROID_AUTO_MINTED_TWA})
    public void testInstallAutoMintedTwaViaAppBannerCancel() throws Exception {
        CallbackHelper delegateCalled = new CallbackHelper();
        AtomicReference<Runnable> cancelCallback = new AtomicReference<>();
        HistogramWatcher displayModeWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Webapp.Install.DisplayMode2")
                        .build();

        triggerAppBannerTwaPrompt(
                "call_stashed_prompt_on_click",
                (title,
                        manifestUrl,
                        installSucceededCallback,
                        installFailedCallback,
                        installCancelledCallback) -> {
                    cancelCallback.set(installCancelledCallback);
                    delegateCalled.notifyCalled();
                    return true;
                },
                delegateCalled);

        ThreadUtils.runOnUiThreadBlocking(() -> cancelCallback.get().run());

        new TabTitleObserver(mTab, "Got userChoice: dismissed").waitForTitleUpdate(3);
        displayModeWatcher.assertExpected();
    }

    @Test
    @MediumTest
    @Feature("{Webapp}")
    @EnableFeatures({ChromeFeatureList.ANDROID_AUTO_MINTED_TWA})
    public void testInstallAutoMintedTwaViaAppBannerLaunchFailure() throws Exception {
        CallbackHelper delegateCalled = new CallbackHelper();
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("AppBanners.DismissEvent", DISMISS_EVENT_ERROR)
                        .expectIntRecord(
                                "AppBanners.InstallableStatusCode", FAILED_TO_CREATE_BANNER)
                        .expectNoRecords("Webapp.Install.DisplayMode2")
                        .build();

        triggerAppBannerTwaPrompt(
                "call_stashed_prompt_on_click",
                (title,
                        manifestUrl,
                        installSucceededCallback,
                        installFailedCallback,
                        installCancelledCallback) -> {
                    delegateCalled.notifyCalled();
                    return false;
                },
                delegateCalled);

        histogramWatcher.pollInstrumentationThreadUntilSatisfied();
    }
}
