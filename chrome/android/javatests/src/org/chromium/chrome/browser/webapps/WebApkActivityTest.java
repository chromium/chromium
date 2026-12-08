// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static org.junit.Assert.assertEquals;

import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.widget.ImageView;

import androidx.core.widget.ImageViewCompat;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.LargeTest;
import androidx.test.runner.lifecycle.Stage;

import org.hamcrest.Matchers;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Restriction;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.ui.controller.CurrentPageVerifier.VerificationStatus;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabTestUtils;
import org.chromium.chrome.browser.tab.TabWebContentsDelegateAndroid;
import org.chromium.chrome.browser.test.MockCertVerifierRuleAndroid;
import org.chromium.chrome.browser.toolbar.LocationBarModel;
import org.chromium.chrome.browser.ui.desktop_windowing.AppHeaderUtils;
import org.chromium.chrome.browser.ui.system.StatusBarColorController;
import org.chromium.chrome.test.ChromeActivityTestRule;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.page.WebappPageStation;
import org.chromium.chrome.test.util.browser.webapps.WebApkIntentDataProviderBuilder;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.components.permissions.PermissionDialogController;
import org.chromium.components.security_state.ConnectionSecurityLevel;
import org.chromium.components.security_state.SecurityStateModel;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.net.NetError;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.concurrent.TimeoutException;

/** Tests for WebAPK {@link WebappActivity}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
public final class WebApkActivityTest {
    private static final String TEST_WEBAPK_PACKAGE_NAME = "org.chromium.webapk.for.testing";

    public final WebApkActivityTestRule mActivityTestRule = new WebApkActivityTestRule();

    public final MockCertVerifierRuleAndroid mCertVerifierRule =
            new MockCertVerifierRuleAndroid(/* result= */ 0);

    @Rule
    public final RuleChain mRuleChain =
            RuleChain.emptyRuleChain().around(mActivityTestRule).around(mCertVerifierRule);

    @Before
    public void setUp() {
        mActivityTestRule.getEmbeddedTestServerRule().setServerUsesHttps(true);

        // WebAPK is not installed. Ensure that WebappRegistry#unregisterOldWebapps() does not
        // delete the WebAPK's shared preferences.
        SharedPreferences sharedPrefs =
                ContextUtils.getApplicationContext()
                        .getSharedPreferences(
                                WebappRegistry.REGISTRY_FILE_NAME, Context.MODE_PRIVATE);
        sharedPrefs
                .edit()
                .putLong(WebappRegistry.KEY_LAST_CLEANUP, System.currentTimeMillis())
                .apply();
    }

    /**
     * Test that navigating a WebAPK to a URL which is outside of the WebAPK's scope shows the
     * toolbar.
     */
    @Test
    @LargeTest
    @Feature({"WebApk"})
    public void testLaunchAndNavigateOutsideScope() throws Exception {
        String inScopeUrl = getTestServerUrl("scope_a/page_1.html");
        WebappActivity webApkActivity =
                mActivityTestRule.startWebApkActivity(
                        createIntentDataProvider(inScopeUrl, getTestServerUrl("scope_a/")));
        assertEquals(
                BrowserControlsState.HIDDEN,
                WebappActivityTestRule.getToolbarShowState(webApkActivity));

        // We navigate outside scope and expect CCT toolbar to show on top of WebAPK Activity.
        String outOfScopeUrl = getTestServerUrl("manifest_test_page.html");
        WebappPageStation page =
                WebappPageStation.at(inScopeUrl)
                        .shownIn(mActivityTestRule.getActivityTab())
                        .await();
        page =
                page.runJsTo("window.top.location = '" + outOfScopeUrl + "'")
                        .arriveAt(WebappPageStation.at(outOfScopeUrl).initFrom(page).build());
        WebappActivityTestRule.assertToolbarShownMaybeHideable(page.getActivity());
    }

    /**
     * Verifies that navigating an out-of-scope WebAPK tab onto a committed page where theming is
     * disallowed falls back from the manifest theme color to the default browser theme, including
     * after leaving a non-interstitial error page, and restores the manifest theme color on a valid
     * out-of-scope page.
     */
    @Test
    @LargeTest
    @Feature({"WebApk"})
    public void testOutOfScopeDangerousPageUsesDefaultThemeColor() throws Exception {
        final long timeoutMs = 10000L;
        final int intentThemeColor = Color.rgb(0x22, 0x44, 0x66);
        BrowserServicesIntentDataProvider intentDataProvider =
                new WebApkIntentDataProviderBuilder(
                                TEST_WEBAPK_PACKAGE_NAME, getTestServerUrl("scope_a/page_1.html"))
                        .setScope(getTestServerUrl("scope_a/"))
                        .setToolbarColor(Integer.toUnsignedLong(intentThemeColor))
                        .build();
        WebappActivity webApkActivity = mActivityTestRule.startWebApkActivity(intentDataProvider);
        assertEquals(
                BrowserControlsState.HIDDEN,
                WebappActivityTestRule.getToolbarShowState(webApkActivity));

        int defaultThemeColor =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Assert.assertTrue(
                                    webApkActivity
                                            .getIntentDataProvider()
                                            .getColorProvider()
                                            .hasCustomToolbarColor());
                            assertEquals(
                                    intentThemeColor,
                                    webApkActivity
                                            .getIntentDataProvider()
                                            .getColorProvider()
                                            .getToolbarColor());
                            return ChromeColors.getDefaultThemeColor(
                                    webApkActivity, /* isIncognito= */ false);
                        });
        Assert.assertNotEquals(defaultThemeColor, intentThemeColor);

        Tab tab = ThreadUtils.runOnUiThreadBlocking(webApkActivity::getActivityTab);
        LocationBarModel locationBarModel =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> webApkActivity.getToolbarManager().getLocationBarModelForTesting());
        StatusBarColorController statusBarColorController =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> webApkActivity.getToolbarManager().getStatusBarColorController());
        int expectedDangerIconColor =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> webApkActivity.getColor(R.color.default_red));

        EmbeddedTestServer server = mActivityTestRule.getEmbeddedTestServerRule().getServer();
        try {
            // 1. Navigate out of scope (distinct host so a fresh TLS handshake runs) to a
            // certificate interstitial: Chrome owns the error page, so theming stays allowed and
            // the intent theme color remains active.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mCertVerifierRule.setResult(NetError.ERR_CERT_AUTHORITY_INVALID));
            String badCertUrl = server.getURLWithHostName("localhost", "/defaultresponse");
            ThreadUtils.runOnUiThreadBlocking(
                    () -> tab.loadUrl(new LoadUrlParams(badCertUrl, PageTransition.LINK)));

            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(
                                webApkActivity.getCurrentPageVerifier().getState().status,
                                Matchers.is(VerificationStatus.FAILURE));
                        Criteria.checkThat(tab.isShowingErrorPage(), Matchers.is(true));
                        Criteria.checkThat(tab.isLoading(), Matchers.is(false));
                        Criteria.checkThat(
                                SecurityStateModel.getSecurityLevelForWebContents(
                                        tab.getWebContents()),
                                Matchers.is(ConnectionSecurityLevel.DANGEROUS));
                        Criteria.checkThat(tab.isThemingAllowed(), Matchers.is(true));
                        Criteria.checkThat(
                                WebappActivityTestRule.getToolbarShowState(webApkActivity),
                                Matchers.not(BrowserControlsState.HIDDEN));
                    },
                    timeoutMs,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);
            pollForIntentThemeColor(
                    webApkActivity,
                    locationBarModel,
                    statusBarColorController,
                    intentThemeColor,
                    timeoutMs);

            // 2. Proceed past the interstitial: theming is now disallowed, so toolbar, status bar,
            // and security icon tint must drop the intent theme color.
            CriteriaHelper.pollInstrumentationThread(
                    () -> {
                        try {
                            String ready =
                                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                            tab.getWebContents(),
                                            "document.readyState === 'complete'"
                                                    + " && typeof"
                                                    + " window.certificateErrorPageController"
                                                    + " !== 'undefined'");
                            Criteria.checkThat(ready, Matchers.is("true"));
                        } catch (TimeoutException e) {
                            Criteria.checkThat(
                                    "Interstitial readiness check timed out",
                                    false,
                                    Matchers.is(true));
                        }
                    },
                    timeoutMs,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);
            JavaScriptUtils.executeJavaScriptAndWaitForResult(
                    tab.getWebContents(), "window.certificateErrorPageController.proceed()");
            pollForCommittedDangerousTheme(
                    webApkActivity,
                    tab,
                    locationBarModel,
                    statusBarColorController,
                    defaultThemeColor,
                    expectedDangerIconColor,
                    timeoutMs);

            // 3. Navigate to a non-interstitial network error page and back to the already-bypassed
            // URL (no interstitial), verifying error-page exit still drops the intent theme color.
            // Keep mCertVerifierRule rejecting certs so an in-flight favicon fetch for badCertUrl
            // cannot succeed and trigger SSLManager::DidStartResourceResponse() to revoke the
            // remembered localhost exception; sending plain HTTP to the HTTPS server triggers a
            // non-interstitial network error without invoking the cert verifier.
            String networkErrorUrl =
                    server.getURL("/close-socket").replaceFirst("^https://", "http://");
            ThreadUtils.runOnUiThreadBlocking(
                    () -> tab.loadUrl(new LoadUrlParams(networkErrorUrl, PageTransition.LINK)));
            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(tab.isShowingErrorPage(), Matchers.is(true));
                        Criteria.checkThat(tab.isLoading(), Matchers.is(false));
                        Criteria.checkThat(
                                SecurityStateModel.getSecurityLevelForWebContents(
                                        tab.getWebContents()),
                                Matchers.is(ConnectionSecurityLevel.NONE));
                        Criteria.checkThat(tab.isThemingAllowed(), Matchers.is(true));
                    },
                    timeoutMs,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);
            pollForIntentThemeColor(
                    webApkActivity,
                    locationBarModel,
                    statusBarColorController,
                    intentThemeColor,
                    timeoutMs);

            ThreadUtils.runOnUiThreadBlocking(
                    () -> tab.loadUrl(new LoadUrlParams(badCertUrl, PageTransition.LINK)));
            pollForCommittedDangerousTheme(
                    webApkActivity,
                    tab,
                    locationBarModel,
                    statusBarColorController,
                    defaultThemeColor,
                    expectedDangerIconColor,
                    timeoutMs);

            // 4. Navigate to a valid out-of-scope page and confirm the intent theme color restores.
            ThreadUtils.runOnUiThreadBlocking(() -> mCertVerifierRule.setResult(0));
            String validOutOfScopeUrl = server.getURL("/defaultresponse");
            ThreadUtils.runOnUiThreadBlocking(
                    () -> tab.loadUrl(new LoadUrlParams(validOutOfScopeUrl, PageTransition.LINK)));
            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(tab.isShowingErrorPage(), Matchers.is(false));
                        Criteria.checkThat(tab.isLoading(), Matchers.is(false));
                        Criteria.checkThat(tab.isThemingAllowed(), Matchers.is(true));
                        Criteria.checkThat(
                                webApkActivity.getCurrentPageVerifier().getState().status,
                                Matchers.is(VerificationStatus.FAILURE));
                    },
                    timeoutMs,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);
            pollForIntentThemeColor(
                    webApkActivity,
                    locationBarModel,
                    statusBarColorController,
                    intentThemeColor,
                    timeoutMs);
        } finally {
            ThreadUtils.runOnUiThreadBlocking(() -> mCertVerifierRule.setResult(0));
        }
    }

    private static void pollForIntentThemeColor(
            WebappActivity activity,
            LocationBarModel locationBarModel,
            StatusBarColorController statusBarColorController,
            int intentThemeColor,
            long timeoutMs) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            statusBarColorController.getStatusBarColorWithoutStatusIndicator(),
                            Matchers.is(intentThemeColor));
                    if (!AppHeaderUtils.isAppInDesktopWindow(
                            activity.getRootUiCoordinatorForTesting()
                                    .getDesktopWindowStateManager())) {
                        Criteria.checkThat(
                                locationBarModel.getPrimaryColor(), Matchers.is(intentThemeColor));
                    }
                },
                timeoutMs,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    private static void pollForCommittedDangerousTheme(
            WebappActivity activity,
            Tab tab,
            LocationBarModel locationBarModel,
            StatusBarColorController statusBarColorController,
            int defaultThemeColor,
            int expectedDangerIconColor,
            long timeoutMs) {
        CriteriaHelper.pollUiThread(
                () -> {
                    int securityLevel =
                            SecurityStateModel.getSecurityLevelForWebContents(tab.getWebContents());
                    int verificationStatus = activity.getCurrentPageVerifier().getState().status;
                    String stateDiag =
                            String.format(
                                    "url=%s err=%s loading=%s sec=%d theming=%s status=%d",
                                    tab.getUrl().getSpec(),
                                    tab.isShowingErrorPage(),
                                    tab.isLoading(),
                                    securityLevel,
                                    tab.isThemingAllowed(),
                                    verificationStatus);
                    Criteria.checkThat(stateDiag, tab.isShowingErrorPage(), Matchers.is(false));
                    Criteria.checkThat(stateDiag, tab.isLoading(), Matchers.is(false));
                    Criteria.checkThat(
                            stateDiag,
                            securityLevel,
                            Matchers.is(ConnectionSecurityLevel.DANGEROUS));
                    Criteria.checkThat(stateDiag, tab.isThemingAllowed(), Matchers.is(false));
                    Criteria.checkThat(
                            stateDiag, verificationStatus, Matchers.is(VerificationStatus.FAILURE));

                    int primaryColor = locationBarModel.getPrimaryColor();
                    boolean usingBrandColor = locationBarModel.isUsingBrandColor();
                    int securityIconColorRes = locationBarModel.getSecurityIconColorStateList();
                    int statusBarColor =
                            statusBarColorController.getStatusBarColorWithoutStatusIndicator();
                    ImageView securityIcon = activity.findViewById(R.id.security_icon);
                    ColorStateList iconTint =
                            securityIcon != null
                                    ? ImageViewCompat.getImageTintList(securityIcon)
                                    : null;
                    int actualIconColor = iconTint != null ? iconTint.getDefaultColor() : 0;
                    String diag =
                            String.format(
                                    "default=#%08X primary=#%08X usingBrand=%s"
                                            + " iconRes=%d(expected=%d)"
                                            + " iconTint=#%08X(expected=#%08X) statusBar=#%08X",
                                    defaultThemeColor,
                                    primaryColor,
                                    usingBrandColor,
                                    securityIconColorRes,
                                    R.color.default_red,
                                    actualIconColor,
                                    expectedDangerIconColor,
                                    statusBarColor);
                    Criteria.checkThat(diag, primaryColor, Matchers.is(defaultThemeColor));
                    Criteria.checkThat(diag, usingBrandColor, Matchers.is(false));
                    Criteria.checkThat(
                            diag, securityIconColorRes, Matchers.is(R.color.default_red));
                    Criteria.checkThat(diag, actualIconColor, Matchers.is(expectedDangerIconColor));
                    Criteria.checkThat(diag, statusBarColor, Matchers.is(defaultThemeColor));
                },
                timeoutMs,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    /**
     * Test the L+ logic in {@link TabWebContentsDelegateAndroid#activateContents} for bringing
     * WebAPK to the foreground.
     */
    @LargeTest
    @Test
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO) // Flaky, see crbug.com/393561248
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/511287766
    public void testActivateWebApkLPlus() throws Exception {
        // Launch WebAPK.
        WebappActivity webApkActivity =
                mActivityTestRule.startWebApkActivity(
                        createIntentDataProvider(
                                getTestServerUrl("manifest_test_page.html"),
                                getTestServerUrl("/")));

        Class<? extends ChromeActivity> mainClass = ChromeTabbedActivity.class;

        // Move WebAPK to the background by launching Chrome.
        Intent intent = new Intent(ApplicationProvider.getApplicationContext(), mainClass);
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_NEW_DOCUMENT);
        ApplicationProvider.getApplicationContext().startActivity(intent);
        ChromeActivityTestRule.waitFor(mainClass);

        ApplicationTestUtils.waitForActivityState(webApkActivity, Stage.STOPPED);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabWebContentsDelegateAndroid tabDelegate =
                            TabTestUtils.getTabWebContentsDelegate(webApkActivity.getActivityTab());
                    tabDelegate.activateContents();
                });

        // WebAPK Activity should have been brought back to the foreground.
        ChromeActivityTestRule.waitFor(WebappActivity.class);
    }

    /** Test a permission dialog can be correctly presented. */
    @Test
    @LargeTest
    @DisabledTest(message = "The test is flaky, see b/324471058.")
    public void testShowPermissionPrompt() throws TimeoutException {
        EmbeddedTestServer server = mActivityTestRule.getEmbeddedTestServerRule().getServer();
        String url = server.getURL("/content/test/data/android/permission_navigation.html");
        String baseUrl = server.getURL("/content/test/data/android/");
        WebappActivity activity =
                mActivityTestRule.startWebApkActivity(createIntentDataProvider(url, baseUrl));
        mActivityTestRule.runJavaScriptCodeInCurrentTab("requestGeolocationPermission()");
        CriteriaHelper.pollUiThread(
                () -> PermissionDialogController.getInstance().isDialogShownForTest(),
                "Permission prompt did not appear in allotted time");
        Assert.assertEquals(
                "Only App modal dialog is supported on web apk",
                activity.getModalDialogManager()
                        .getPresenterForTest(ModalDialogManager.ModalDialogType.APP),
                activity.getModalDialogManager().getCurrentPresenterForTest());
    }

    private BrowserServicesIntentDataProvider createIntentDataProvider(
            String startUrl, String scopeUrl) {
        WebApkIntentDataProviderBuilder intentDataProviderBuilder =
                new WebApkIntentDataProviderBuilder(TEST_WEBAPK_PACKAGE_NAME, startUrl);
        intentDataProviderBuilder.setScope(scopeUrl);
        return intentDataProviderBuilder.build();
    }

    private String getTestServerUrl(String relativeUrl) {
        return mActivityTestRule
                .getEmbeddedTestServerRule()
                .getServer()
                .getURL("/chrome/test/data/banners/" + relativeUrl);
    }
}
