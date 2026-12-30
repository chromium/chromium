// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static org.junit.Assert.assertEquals;

import android.app.Instrumentation.ActivityMonitor;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.util.Base64;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowManager;

import androidx.core.view.WindowInsetsCompat;
import androidx.test.filters.LargeTest;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;

import org.chromium.base.ApiCompatibilityUtils;
import org.chromium.base.CommandLine;
import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.customtabs.CustomTabsTestUtils;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.fullscreen.BrowserControlsManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabBrowserControlsConstraintsHelper;
import org.chromium.chrome.browser.test.MockCertVerifierRuleAndroid;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.WebappTransitTestRule;
import org.chromium.chrome.test.transit.page.PageLoadStoppedCondition;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.page.WebappPageStation;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.chrome.test.util.browser.contextmenu.ContextMenuUtils;
import org.chromium.chrome.test.util.browser.webapps.WebappTestPage;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.permissions.PermissionDialogController;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.browser.test.util.WebContentsUtils;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeoutException;
import java.util.function.Supplier;

/** Tests web navigations originating from a WebappActivity. */
@RunWith(ChromeJUnit4ClassRunner.class)
@DoNotBatch(reason = "tests run on startup.")
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@DisableIf.Device(DeviceFormFactor.TABLET_OR_DESKTOP) // crbug.com/463649037
public class WebappNavigationTest {
    /** Opts standalone webapps into the short-edges cutout mode, which is off by default. */
    private static final String SHORT_EDGES_CUTOUT_MODE_STANDALONE =
            ChromeFeatureList.WEB_APP_SHORT_EDGES_CUTOUT_MODE + ":enable_standalone/true";

    public final WebappTransitTestRule mActivityTestRule = new WebappTransitTestRule();

    public MockCertVerifierRuleAndroid mCertVerifierRule =
            new MockCertVerifierRuleAndroid(0 /* net::OK */);

    @Rule
    public RuleChain mRuleChain =
            RuleChain.emptyRuleChain().around(mActivityTestRule).around(mCertVerifierRule);

    private static class TestContext extends ContextWrapper {
        public TestContext(Context baseContext) {
            super(baseContext);
        }

        @Override
        public PackageManager getPackageManager() {
            return CustomTabsTestUtils.getDefaultBrowserOverridingPackageManager(
                    getPackageName(), super.getPackageManager());
        }
    }

    @Before
    public void setUp() {
        NativeLibraryTestUtils.loadNativeLibraryNoBrowserProcess();

        TestContext testContext = new TestContext(ContextUtils.getApplicationContext());
        ContextUtils.initApplicationContextForTests(testContext);

        mActivityTestRule.getEmbeddedTestServerRule().setServerUsesHttps(true);
        Uri mapToUri =
                Uri.parse(mActivityTestRule.getEmbeddedTestServerRule().getServer().getURL("/"));
        CommandLine.getInstance()
                .appendSwitchWithValue(
                        ContentSwitches.HOST_RESOLVER_RULES, "MAP * " + mapToUri.getAuthority());
    }

    /**
     * Test that navigating a webapp whose launch intent does not specify a theme colour outside of
     * the webapp scope by tapping a regular link: - Shows a CCT-like webapp toolbar. - Uses the
     * default theme colour as the toolbar colour.
     */
    @Test
    @SmallTest
    @Feature({"Webapps"})
    @Restriction(DeviceFormFactor.PHONE)
    public void testRegularLinkOffOriginNoWebappThemeColor() throws Exception {
        WebappPageStation page = runWebappActivityAndWaitForIdle(mActivityTestRule.createIntent());
        assertEquals(
                BrowserControlsState.HIDDEN,
                WebappActivityTestRule.getToolbarShowState(page.getActivity()));

        page =
                addAnchorAndClickTo(page, offOriginUrl(), "_self")
                        .arriveAt(WebappPageStation.at(offOriginUrl()).initFrom(page).build());
        WebappActivityTestRule.assertToolbarShownMaybeHideable(page.getActivity());
        assertEquals(
                getDefaultPrimaryColor(), page.getActivity().getToolbarManager().getPrimaryColor());
    }

    /**
     * Test that navigating a webapp whose launch intent specifies a theme colour outside of the
     * webapp scope by tapping a regular link: - Shows a CCT-like webapp toolbar. - Uses the webapp
     * theme colour as the toolbar colour.
     */
    @Test
    @SmallTest
    @Feature({"Webapps"})
    @Restriction(DeviceFormFactor.PHONE)
    public void testRegularLinkOffOriginThemeColor() throws Exception {
        WebappPageStation page =
                runWebappActivityAndWaitForIdle(
                        mActivityTestRule
                                .createIntent()
                                .putExtra(WebappConstants.EXTRA_THEME_COLOR, (long) Color.CYAN));
        assertEquals(
                BrowserControlsState.HIDDEN,
                WebappActivityTestRule.getToolbarShowState(page.getActivity()));

        page =
                addAnchorAndClickTo(page, offOriginUrl(), "_self")
                        .arriveAt(WebappPageStation.at(offOriginUrl()).initFrom(page).build());
        WebappActivityTestRule.assertToolbarShownMaybeHideable(page.getActivity());
        assertEquals(Color.CYAN, page.getActivity().getToolbarManager().getPrimaryColor());
    }

    /**
     * Test that navigating a TWA outside of the TWA scope by tapping a regular link: - Expects the
     * Minimal UI toolbar to be shown. - Uses the TWA theme colour in the Minimal UI toolbar.
     */
    @Test
    @SmallTest
    @Feature({"Webapps"})
    @Restriction(DeviceFormFactor.PHONE)
    public void testRegularLinkOffOriginTwa() throws Exception {
        Intent launchIntent =
                mActivityTestRule
                        .createIntent()
                        .putExtra(WebappConstants.EXTRA_THEME_COLOR, (long) Color.CYAN);
        mActivityTestRule.addTwaExtrasToIntent(launchIntent);
        String url = WebappTestPage.getTestUrl(mActivityTestRule.getTestServer());
        CommandLine.getInstance()
                .appendSwitchWithValue(ChromeSwitches.DISABLE_DIGITAL_ASSET_LINK_VERIFICATION, url);
        WebappPageStation page = runWebappActivityAndWaitForIdleWithUrl(launchIntent, url);
        assertEquals(
                BrowserControlsState.HIDDEN,
                WebappActivityTestRule.getToolbarShowState(page.getActivity()));
        page =
                addAnchorAndClickTo(page, offOriginUrl(), "_self")
                        .arriveAt(WebappPageStation.at(offOriginUrl()).initFrom(page).build());
        WebappActivityTestRule.assertToolbarShownMaybeHideable(page.getActivity());
        assertEquals(Color.CYAN, page.getActivity().getToolbarManager().getPrimaryColor());
    }

    @Test
    @SmallTest
    @Feature({"Webapps"})
    @Restriction(DeviceFormFactor.PHONE)
    // The coordinated cutout path requires edge-to-edge everywhere, unsupported pre-R.
    @MinAndroidSdkLevel(Build.VERSION_CODES.R)
    @EnableFeatures(ChromeFeatureList.WEB_APP_SHORT_EDGES_CUTOUT_MODE)
    public void testRegularLinkOffOriginFullscreenShortEdgesCutoutMode() throws Exception {
        runOffOriginShortEdgesCutoutModeTest(DisplayMode.FULLSCREEN);
    }

    private void runOffOriginShortEdgesCutoutModeTest(@DisplayMode.EnumType int displayMode)
            throws Exception {
        Intent intent =
                mActivityTestRule
                        .createIntent()
                        .putExtra(WebappConstants.EXTRA_DISPLAY_MODE, displayMode);
        WebappPageStation page = runWebappActivityAndWaitForIdle(intent);
        WebappActivity activity = page.getActivity();
        assertEquals(
                BrowserControlsState.HIDDEN, WebappActivityTestRule.getToolbarShowState(activity));

        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                page.webContentsElement.value(),
                "var meta = document.createElement('meta');"
                        + "meta.setAttribute('name', 'viewport');"
                        + "meta.setAttribute('content', 'viewport-fit=cover');"
                        + "document.head.appendChild(meta);");
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            activity.getWindow().getAttributes().layoutInDisplayCutoutMode,
                            Matchers.is(
                                    WindowManager.LayoutParams
                                            .LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES));
                });

        // Navigate off-origin via JS; clicking an anchor is unreliable while the page draws
        // edge-to-edge because the click coordinates are offset.
        page.runJsTo(String.format("location.assign('%s');", offOriginUrl()))
                .arriveAt(WebappPageStation.at(offOriginUrl()).initFrom(page).build());
        WebappActivityTestRule.assertToolbarShownMaybeHideable(activity);

        // The new page never declared viewport-fit=cover; the cutout mode should be restored.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            activity.getWindow().getAttributes().layoutInDisplayCutoutMode,
                            Matchers.is(
                                    WindowManager.LayoutParams
                                            .LAYOUT_IN_DISPLAY_CUTOUT_MODE_DEFAULT));
                });

        // The page-driven edge-to-edge state should be released and the toolbar laid out normally.
        CriteriaHelper.pollUiThread(
                () -> {
                    View controlContainer = activity.findViewById(R.id.control_container);
                    Criteria.checkThat(controlContainer, Matchers.notNullValue());
                    Criteria.checkThat(controlContainer.getVisibility(), Matchers.is(View.VISIBLE));
                    Criteria.checkThat(controlContainer.getHeight(), Matchers.greaterThan(0));

                    WindowInsets rootInsets =
                            activity.getWindow().getDecorView().getRootWindowInsets();
                    Criteria.checkThat(rootInsets, Matchers.notNullValue());
                    int statusBarInset =
                            WindowInsetsCompat.toWindowInsetsCompat(rootInsets)
                                    .getInsets(WindowInsetsCompat.Type.statusBars())
                                    .top;
                    Criteria.checkThat(statusBarInset, Matchers.greaterThan(0));

                    int[] location = new int[2];
                    controlContainer.getLocationOnScreen(location);
                    Criteria.checkThat(location[1], Matchers.greaterThanOrEqualTo(statusBarInset));
                });
    }

    @Test
    @SmallTest
    @Feature({"Webapps"})
    @Restriction(DeviceFormFactor.PHONE)
    @MinAndroidSdkLevel(Build.VERSION_CODES.VANILLA_ICE_CREAM)
    @EnableFeatures({SHORT_EDGES_CUTOUT_MODE_STANDALONE})
    public void testRegularLinkOffOriginShortEdgesCutoutMode() throws Exception {
        WebappPageStation page = runWebappActivityAndWaitForIdle(mActivityTestRule.createIntent());
        WebappActivity activity = page.getActivity();
        assertEquals(
                BrowserControlsState.HIDDEN, WebappActivityTestRule.getToolbarShowState(activity));

        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                page.webContentsElement.value(),
                "var meta = document.createElement('meta');"
                        + "meta.setAttribute('name', 'viewport');"
                        + "meta.setAttribute('content', 'viewport-fit=cover');"
                        + "document.head.appendChild(meta);");
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            activity.getWindow().getAttributes().layoutInDisplayCutoutMode,
                            Matchers.is(
                                    WindowManager.LayoutParams
                                            .LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES));
                });

        // Navigate off-origin via JS; clicking an anchor is unreliable while the page draws
        // edge-to-edge because the click coordinates are offset.
        page.runJsTo(String.format("location.assign('%s');", offOriginUrl()))
                .arriveAt(WebappPageStation.at(offOriginUrl()).initFrom(page).build());
        WebappActivityTestRule.assertToolbarShownMaybeHideable(activity);

        // The new page never declared viewport-fit=cover; the cutout mode should be restored.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            activity.getWindow().getAttributes().layoutInDisplayCutoutMode,
                            Matchers.is(
                                    WindowManager.LayoutParams
                                            .LAYOUT_IN_DISPLAY_CUTOUT_MODE_DEFAULT));
                });

        // The page-driven edge-to-edge state should be released and the toolbar laid out normally.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            activity.getEdgeToEdgeManager().shouldContentFitsWindowInsets(),
                            Matchers.is(false));

                    View controlContainer = activity.findViewById(R.id.control_container);
                    Criteria.checkThat(controlContainer, Matchers.notNullValue());
                    Criteria.checkThat(controlContainer.getVisibility(), Matchers.is(View.VISIBLE));
                    Criteria.checkThat(controlContainer.getHeight(), Matchers.greaterThan(0));
                });
    }

    /**
     * Test that navigating outside of the webapp scope as a result of submitting a form with method
     * "POST": - Shows a CCT-like webapp toolbar. - Preserves the theme color specified in the
     * launch intent.
     */
    @Test
    @SmallTest
    @Feature({"Webapps"})
    @Restriction(DeviceFormFactor.PHONE)
    public void testFormSubmitOffOrigin() throws Exception {
        Intent launchIntent =
                mActivityTestRule
                        .createIntent()
                        .putExtra(WebappConstants.EXTRA_THEME_COLOR, (long) Color.CYAN);
        mActivityTestRule.addTwaExtrasToIntent(launchIntent);
        WebappPageStation page =
                runWebappActivityAndWaitForIdleWithUrl(
                        launchIntent,
                        mActivityTestRule
                                .getTestServer()
                                .getURL("/chrome/test/data/android/form.html"));

        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                page.webContentsElement.value(),
                String.format(
                        "document.getElementById('form').setAttribute('action', '%s')",
                        offOriginUrl()));
        WebappPageStation offOriginPage =
                page.runTo(() -> clickNodeWithId(page.webContentsElement.value(), "post_button"))
                        .waitForAnd(
                                new PageLoadStoppedCondition(
                                        page.getTab(), /* expectedUrl= */ null))
                        .arriveAt(WebappPageStation.at(offOriginUrl()).initFrom(page).build());
        assertEquals(Color.CYAN, offOriginPage.getActivity().getToolbarManager().getPrimaryColor());
    }

    /**
     * Test that navigating outside of the webapp scope by tapping a link with target="_blank": -
     * Opens a new tab. - Causes the toolbar to be shown.
     */
    @Test
    @SmallTest
    @Feature({"Webapps"})
    public void testOffScopeNewTabLinkShowsToolbar() throws Exception {
        WebappPageStation page = runWebappActivityAndWaitForIdle(mActivityTestRule.createIntent());
        page =
                addAnchorAndClickTo(page, offOriginUrl(), "_blank")
                        .arriveAt(WebappPageStation.at(offOriginUrl()).initOpeningNewTab().build());

        WebappActivityTestRule.assertToolbarShownMaybeHideable(page.getActivity());
    }

    /**
     * Test that navigating within the webapp scope by tapping a link with target="_blank": -
     * Launches a new tab. - Causes the toolbar to be shown.
     */
    @Test
    @SmallTest
    @Feature({"Webapps"})
    public void testInScopeNewTabLinkShowsToolbar() throws Exception {
        String inScopeUrl = WebappTestPage.getTestUrl(mActivityTestRule.getTestServer());
        WebappPageStation page = runWebappActivityAndWaitForIdle(mActivityTestRule.createIntent());
        page =
                addAnchorAndClickTo(page, inScopeUrl, "_blank")
                        .arriveAt(WebappPageStation.at(inScopeUrl).initOpeningNewTab().build());

        WebappActivityTestRule.assertToolbarShownMaybeHideable(page.getActivity());
    }

    /**
     * Test that navigating a webapp within the webapp scope by tapping a regular link shows a
     * CCT-like webapp toolbar.
     */
    @Test
    @SmallTest
    @Feature({"Webapps"})
    @Restriction(DeviceFormFactor.PHONE)
    public void testInScopeNavigationStaysInWebapp() throws Exception {
        WebappPageStation page = runWebappActivityAndWaitForIdle(mActivityTestRule.createIntent());
        String otherPageUrl = WebappTestPage.getTestUrl(mActivityTestRule.getTestServer());
        page =
                addAnchorAndClickTo(page, otherPageUrl, "_self")
                        .waitForAnd(
                                new PageLoadStoppedCondition(
                                        page.getTab(), /* expectedUrl= */ null))
                        .arriveAt(WebappPageStation.at(otherPageUrl).initFrom(page).build());

        assertEquals(
                BrowserControlsState.HIDDEN,
                WebappActivityTestRule.getToolbarShowState(page.getActivity()));
    }

    @Test
    @SmallTest
    @Feature({"Webapps"})
    public void testOpenInChromeFromContextMenuTabbedChrome() throws Exception {
        // Needed to get full context menu.
        FirstRunStatus.setFirstRunFlowComplete(true);
        WebappPageStation page = runWebappActivityAndWaitForIdle(mActivityTestRule.createIntent());

        WebContents webContents = page.webContentsElement.value();
        addAnchor(webContents, "myTestAnchorId", offOriginUrl(), "_self");
        DOMUtils.waitForNonZeroNodeBounds(webContents, "myTestAnchorId");
        WebContentsUtils.waitForCopyableViewInWebContents(webContents);

        IntentFilter filter = new IntentFilter(Intent.ACTION_VIEW);
        filter.addDataScheme("https");
        final ActivityMonitor monitor =
                InstrumentationRegistry.getInstrumentation().addMonitor(filter, null, true);

        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                null /* activity to check for focus after click */,
                page.getTab(),
                "myTestAnchorId",
                R.id.contextmenu_open_in_chrome);

        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    return InstrumentationRegistry.getInstrumentation().checkMonitorHit(monitor, 1);
                });
    }

    @Test
    @SmallTest
    @Feature({"Webapps"})
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO) // Flaky, see crbug.com/393521531
    public void testOpenInChromeFromCustomMenuTabbedChrome() {
        WebappPageStation page =
                runWebappActivityAndWaitForIdle(
                        mActivityTestRule
                                .createIntent()
                                .putExtra(
                                        WebappConstants.EXTRA_DISPLAY_MODE,
                                        DisplayMode.MINIMAL_UI));

        String expectedUrl = WebappTestPage.getTestUrl(mActivityTestRule.getTestServer());
        page.runOnUiThreadTo(
                        () ->
                                page.getActivity()
                                        .getCustomTabActivityNavigationController()
                                        .openCurrentUrlInBrowser())
                .reach(WebPageStation.at(expectedUrl).inNewWindow());
    }

    @Test
    @LargeTest
    @Feature({"Webapps"})
    public void testCloseButtonReturnsToMostRecentInScopeUrl() throws Exception {
        WebappPageStation page = runWebappActivityAndWaitForIdle(mActivityTestRule.createIntent());
        WebappActivity activity = page.getActivity();
        Tab tab = page.getTab();

        String otherInScopeUrl = WebappTestPage.getTestUrl(mActivityTestRule.getTestServer());
        page = loadLinkInPage(page, otherInScopeUrl);
        assertEquals(otherInScopeUrl, ChromeTabUtils.getUrlStringOnUiThread(tab));

        page = loadLinkInPage(page, offOriginUrl());
        String mozillaUrl =
                mActivityTestRule
                        .getTestServer()
                        .getURLWithHostName("mozilla.org", "/defaultresponse");
        page = loadLinkInPage(page, mozillaUrl);

        // Toolbar with the close button should be visible.
        WebappActivityTestRule.assertToolbarShownMaybeHideable(activity);

        // Navigate back to in-scope through a close button. We should end up on most recent
        // in-scope URL.
        page.runOnUiThreadTo(
                        () ->
                                activity.getToolbarManager()
                                        .getToolbarLayoutForTesting()
                                        .findViewById(R.id.close_button)
                                        .callOnClick())
                .arriveAt(WebappPageStation.at(otherInScopeUrl).initFrom(page).build());
    }

    /**
     * When a Minimal UI is shown as a result of a redirect chain, closing the Minimal UI should
     * return the user to the navigation entry prior to the redirect chain.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    public void testCloseButtonReturnsToUrlBeforeRedirects() throws Exception {
        Intent launchIntent = mActivityTestRule.createIntent();
        mActivityTestRule.addTwaExtrasToIntent(launchIntent);
        WebappPageStation page = runWebappActivityAndWaitForIdle(launchIntent);
        WebappActivity activity = page.getActivity();

        EmbeddedTestServer testServer = mActivityTestRule.getTestServer();
        String initialInScopeUrl = WebappTestPage.getTestUrl(testServer);

        final String redirectingUrl =
                testServer.getURL(
                        "/chrome/test/data/android/redirect/js_redirect.html"
                                + "?replace_text="
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8("PARAM_URL"),
                                        Base64.URL_SAFE)
                                + ":"
                                + Base64.encodeToString(
                                        ApiCompatibilityUtils.getBytesUtf8(offOriginUrl()),
                                        Base64.URL_SAFE));
        page =
                addAnchorAndClickTo(page, redirectingUrl, "_self")
                        .arriveAt(WebappPageStation.at(offOriginUrl()).initFrom(page).build());

        // Close the Minimal UI. The WebappActivity should be navigated to the page prior to the
        // redirect.
        WebappActivityTestRule.assertToolbarShownMaybeHideable(activity);
        page.runOnUiThreadTo(
                        () ->
                                activity.getToolbarManager()
                                        .getToolbarLayoutForTesting()
                                        .findViewById(R.id.close_button)
                                        .callOnClick())
                .arriveAt(WebappPageStation.at(initialInScopeUrl).initFrom(page).build());
    }

    /** Test a permission dialog can be correctly presented and dismissed by navigation. */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    public void testShowPermissionPrompt() throws TimeoutException, ExecutionException {
        Intent launchIntent = mActivityTestRule.createIntent();
        mActivityTestRule.addTwaExtrasToIntent(launchIntent);

        WebappPageStation page =
                runWebappActivityAndWaitForIdleWithUrl(
                        launchIntent,
                        mActivityTestRule
                                .getTestServer()
                                .getURL("/content/test/data/android/permission_navigation.html"));
        WebappActivity activity = page.getActivity();
        WebContents webContents = page.webContentsElement.value();
        JavaScriptUtils.executeJavaScriptWithUserGestureAndWaitForResult(
                webContents, "requestGeolocationPermission()");
        CriteriaHelper.pollUiThread(
                () -> PermissionDialogController.getInstance().isDialogShownForTest(),
                "Permission prompt did not appear in allotted time");
        Assert.assertEquals(
                "Only App modal dialog is supported on web apk",
                activity.getModalDialogManager()
                        .getPresenterForTest(ModalDialogManager.ModalDialogType.APP),
                activity.getModalDialogManager().getCurrentPresenterForTest());
        // Launch a new page, which should be in CCT
        JavaScriptUtils.executeJavaScriptAndWaitForResult(webContents, "navigate()");
        CriteriaHelper.pollUiThread(
                () -> !PermissionDialogController.getInstance().isDialogShownForTest(),
                "Permission prompt is not dismissed.");

        // Toolbar with the close button should be visible.
        WebappActivityTestRule.assertToolbarShownMaybeHideable(activity);

        // Navigate back to in-scope through a close button.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        activity.getToolbarManager()
                                .getToolbarLayoutForTesting()
                                .findViewById(R.id.close_button)
                                .callOnClick());
        CriteriaHelper.pollUiThread(
                () -> !PermissionDialogController.getInstance().isDialogShownForTest(),
                "Permission prompt is not dismissed.");
    }

    private WebappPageStation runWebappActivityAndWaitForIdle(Intent intent) {
        return runWebappActivityAndWaitForIdleWithUrl(
                intent, WebappTestPage.getTestUrl(mActivityTestRule.getTestServer()));
    }

    private WebappPageStation runWebappActivityAndWaitForIdleWithUrl(Intent intent, String url) {
        return mActivityTestRule.startWebappActivity(
                intent.putExtra(WebappConstants.EXTRA_URL, url),
                WebappPageStation.newBuilder().withFacility(new BrowserControlsSettledFacility()));
    }

    private static class BrowserControlsSettledFacility extends Facility<WebappPageStation> {
        @Override
        public void declareExtraElements() {
            declareEnterCondition(
                    new BrowserControlsSettledCondition(
                            mHostStation.getActivityElement(), mHostStation.loadedTabElement));
        }

        private static class BrowserControlsSettledCondition extends Condition {
            private final Supplier<WebappActivity> mActivitySupplier;
            private final Supplier<Tab> mTabSupplier;

            private BrowserControlsSettledCondition(
                    Supplier<WebappActivity> activitySupplier, Supplier<Tab> tabSupplier) {
                super(/* isRunOnUiThread= */ true);
                mActivitySupplier = dependOnSupplier(activitySupplier, "WebappActivity");
                mTabSupplier = dependOnSupplier(tabSupplier, "Tab");
            }

            @Override
            protected ConditionStatus checkWithSuppliers() {
                WebappActivity activity = mActivitySupplier.get();
                var compositorViewHolder = activity.getCompositorViewHolderForTesting();
                if (compositorViewHolder == null) {
                    return notFulfilled("compositorViewHolder not initialized");
                }
                BrowserControlsManager controls = activity.getBrowserControlsManager();
                if (TabBrowserControlsConstraintsHelper.getConstraints(mTabSupplier.get())
                        == BrowserControlsState.HIDDEN) {
                    boolean atMinHeight =
                            controls.getContentOffset() == controls.getTopControlsMinHeight()
                                    && BrowserControlsUtils.getBottomContentOffset(controls)
                                            == controls.getBottomControlsMinHeight();
                    boolean resizing = compositorViewHolder.controlsResizeView();
                    return whether(
                            atMinHeight && !resizing,
                            "atMinHeight=%b, resizing=%b",
                            atMinHeight,
                            resizing);
                }
                boolean idle = BrowserControlsUtils.areBrowserControlsIdle(controls);
                return whether(idle, "idle=%b", idle);
            }

            @Override
            public String buildDescription() {
                return "Browser controls settled";
            }
        }
    }

    private WebappPageStation loadLinkInPage(WebappPageStation page, String url) {
        return page.runOnUiThreadTo(
                        () -> page.getTab().loadUrl(new LoadUrlParams(url, PageTransition.LINK)))
                .waitForAnd(new PageLoadStoppedCondition(page.getTab(), /* expectedUrl= */ null))
                .arriveAt(WebappPageStation.at(url).initFrom(page).build());
    }

    private long getDefaultPrimaryColor() {
        return ChromeColors.getDefaultThemeColor(mActivityTestRule.getActivity(), false);
    }

    private String offOriginUrl() {
        return mActivityTestRule.getTestServer().getURLWithHostName("foo.com", "/defaultresponse");
    }

    private void addAnchor(WebContents webContents, String id, String url, String target)
            throws TimeoutException {
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                webContents,
                String.format(
                        "var aTag = document.createElement('a');"
                                + "aTag.id = '%s';"
                                + "aTag.setAttribute('href','%s');"
                                + "aTag.setAttribute('target','%s');"
                                + "aTag.innerHTML = 'Click Me!';"
                                + "document.body.appendChild(aTag);",
                        id, url, target));
    }

    private void clickNodeWithId(WebContents webContents, String id) {
        DOMUtils.waitForNonZeroNodeBounds(webContents, id);
        try {
            JavaScriptUtils.executeJavaScriptWithUserGestureAndWaitForResult(
                    webContents, String.format("document.getElementById('%s').click();", id));
        } catch (TimeoutException e) {
            throw new RuntimeException(e);
        }
    }

    private TripBuilder addAnchorAndClickTo(WebappPageStation page, String url, String target) {
        return page.runTo(
                () -> {
                    try {
                        WebContents webContents = page.webContentsElement.value();
                        addAnchor(webContents, "testId", url, target);
                        clickNodeWithId(webContents, "testId");
                    } catch (TimeoutException e) {
                        throw new RuntimeException(e);
                    }
                });
    }
}
