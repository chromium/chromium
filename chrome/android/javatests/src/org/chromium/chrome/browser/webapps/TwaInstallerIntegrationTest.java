// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.webapp.WebAppInstallRequest;
import android.net.Uri;
import android.os.Build;
import android.os.Process;
import android.os.SystemClock;
import android.provider.Browser;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.LargeTest;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.uiautomator.By;
import androidx.test.uiautomator.StaleObjectException;
import androidx.test.uiautomator.UiDevice;
import androidx.test.uiautomator.UiObject2;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Assume;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;

import org.chromium.base.CommandLine;
import org.chromium.base.IntentUtils;
import org.chromium.base.Log;
import org.chromium.base.PackageUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableLeakChecks;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.banners.AppMenuVerbiage;
import org.chromium.chrome.browser.browserservices.TrustedWebActivityTestUtil;
import org.chromium.chrome.browser.browserservices.ui.controller.CurrentPageVerifier.VerificationStatus;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifier;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.test.MockCertVerifierRuleAndroid;
import org.chromium.chrome.test.ChromeActivityTestRule;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.ChromeTabbedActivityTestRule;
import org.chromium.chrome.test.transit.page.BasePageStation;
import org.chromium.chrome.test.transit.page.CctPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.webapps.AddToHomescreenCoordinator;
import org.chromium.components.webapps.TwaInstaller;
import org.chromium.components.webapps.WebappsUtils;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.net.test.EmbeddedTestServerRule;

import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import java.util.regex.Pattern;

/**
 * Integration tests for Auto-Minted TWA installation via {@link TwaInstaller}.
 *
 * <p><b>Test Modes:</b>
 *
 * <ol>
 *   <li><b>Hermetic {@link TwaInstaller.InstallDelegateForTesting} mode:</b> Runs on all Android
 *       SDK levels (SDK &lt;= 36 on standard CQ bots). Intercepts {@link TwaInstaller} before
 *       calling {@code WebAppManager}, exercising the Chrome-seam install pipeline, banner
 *       coordinators, and standalone TWA display mode without requiring the Android 17+ OS service.
 *   <li><b>Real-OS {@code WebAppManager} + semantic {@code UiDevice} {@code InstallConfirmActivity}
 *       mode:</b> Runs on Android 17+ ({@link Build.VERSION_CODES#CINNAMON_BUN}) devices and
 *       emulators that include the {@code com.google.android.webapp} or {@code com.android.webapp}
 *       Mainline module. Exercises real on-device TWA minting, user confirmation/cancellation via
 *       semantic UiAutomator interactions matching Android CTS {@code WebAppTestBase}, separate OS
 *       UID attribution, and browser binding verification across process boundaries.
 * </ol>
 *
 * <p><b>Boundaries and limitations:</b> In the hermetic mode, no real TWA APK is minted or
 * installed by the OS, and the simulated launch originates from Chrome's own process and package
 * ({@code context.getPackageName()}) rather than an OS-minted separate-UID client APK launcher
 * activity while spoofing Digital Asset Links verification in memory. In the real-OS mode, the OS
 * module mints a real APK with an ephemeral self-signed certificate, which requires {@link
 * TrustedWebActivityTestUtil#spoofVerification} and {@link
 * ChromeSwitches#DISABLE_DIGITAL_ASSET_LINK_VERIFICATION} for DAL verification (the loopback HTTP
 * {@code 127.0.0.1} test server fails HTTPS origin verification checks without the command-line
 * switch), and fetches web resources directly in the OS process via HTTP, necessitating a plain
 * HTTP test server on {@code 127.0.0.1}.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@DoNotBatch(reason = "Tests activity start behavior")
// Native Binder IPC holds an indirect outer reference via
// androidx.browser.customtabs.CustomTabsService$1.this$0 across minted package teardown.
// @DisableLeakChecks only supports ElementType.TYPE, so it applies class-wide (including the
// hermetic test).
@DisableLeakChecks(
        "Cross-UID TWA binder stub retains CustomTabsConnectionService until system_server GCs")
public class TwaInstallerIntegrationTest {
    private static final String TAG = "TwaInstallerIntTest";
    private static final String[] WEBAPP_MINTER_PACKAGES = {
        "com.google.android.webapp",
        "com.android.webapp",
        "com.google.android.webapp.service",
        "com.android.webapp.service",
    };
    private static final Pattern WEBAPP_MINTER_PKG =
            Pattern.compile("^com\\.(google\\.)?android\\.webapp(\\.service)?\\z");
    private static final Pattern SAFE_PACKAGE_NAME =
            Pattern.compile(
                    "^com\\.(google\\.)?android\\.webapp(?!(\\.service)?\\z)\\.?[a-zA-Z0-9_]+\\z");
    private static final Pattern CONFIRM_BUTTON_PATTERN =
            Pattern.compile("^(Install|Allow)$", Pattern.CASE_INSENSITIVE);
    private static final Pattern CANCEL_BUTTON_PATTERN =
            Pattern.compile("^Cancel$", Pattern.CASE_INSENSITIVE);
    private static final long STARTUP_TIMEOUT = 15000L;
    private static final long CONFIRM_DIALOG_TIMEOUT_MS = 15000L;
    private static final long MINT_INSTALL_TIMEOUT_MS = 45000L;

    public ChromeTabbedActivityTestRule mActivityTestRule = new ChromeTabbedActivityTestRule();
    public EmbeddedTestServerRule mEmbeddedTestServerRule = new EmbeddedTestServerRule();
    public MockCertVerifierRuleAndroid mCertVerifierRule =
            new MockCertVerifierRuleAndroid(0 /* net::OK */);

    @Rule
    public RuleChain mRuleChain =
            RuleChain.emptyRuleChain()
                    .around(mActivityTestRule)
                    .around(mEmbeddedTestServerRule)
                    .around(mCertVerifierRule);

    private @Nullable UiDevice mUiDevice;
    private @Nullable String mPrevMinterSetting;
    private @Nullable volatile String mMintedPackage;
    private @Nullable CustomTabActivity mLaunchedCustomTabActivity;

    @After
    public void tearDown() {
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    ChromeOriginVerifier::clearCachedVerificationsForTesting);
        } catch (Exception e) {
            Log.w(TAG, "Failed to clear cached verifications", e);
        }

        CustomTabActivity launchedCustomTabActivity = mLaunchedCustomTabActivity;
        if (launchedCustomTabActivity != null) {
            try {
                ApplicationTestUtils.finishActivity(launchedCustomTabActivity);
            } catch (Exception | AssertionError e) {
                Log.w(TAG, "Failed to finish launched CustomTabActivity", e);
            }
            mLaunchedCustomTabActivity = null;
        }

        UiDevice uiDevice = mUiDevice;
        if (uiDevice != null) {
            try {
                if (uiDevice.hasObject(By.pkg(WEBAPP_MINTER_PKG))) {
                    uiDevice.pressBack();
                }
                for (String pkg : WEBAPP_MINTER_PACKAGES) {
                    uiDevice.executeShellCommand("am force-stop " + pkg);
                }
            } catch (Exception e) {
                Log.w(TAG, "Failed to clean up WebApp minter activity/service state", e);
            }

            String mintedPackage = mMintedPackage;
            if (mintedPackage != null) {
                if (SAFE_PACKAGE_NAME.matcher(mintedPackage).matches()) {
                    try {
                        uiDevice.executeShellCommand("pm uninstall " + mintedPackage);
                    } catch (Exception e) {
                        Log.w(TAG, "Failed to uninstall package " + mintedPackage, e);
                    }
                } else {
                    Log.w(TAG, "Skipping uninstall of invalid package name: " + mintedPackage);
                }
                mMintedPackage = null;
            }

            if (mPrevMinterSetting != null) {
                try {
                    restoreWebAppMinterSetting(uiDevice, mPrevMinterSetting);
                } catch (Exception e) {
                    Log.w(TAG, "Failed to restore enable_webapp_minter setting", e);
                }
                mPrevMinterSetting = null;
            }
            mUiDevice = null;
        }
    }

    private static void restoreWebAppMinterSetting(UiDevice uiDevice, String prev)
            throws Exception {
        if ("0".equals(prev) || "1".equals(prev)) {
            uiDevice.executeShellCommand("settings put global enable_webapp_minter " + prev);
        } else {
            // `settings get` returns literal "null" (or empty) when the key is unset.
            uiDevice.executeShellCommand("settings delete global enable_webapp_minter");
        }
    }

    private static boolean isWebAppMinterInstalled() {
        for (String pkg : WEBAPP_MINTER_PACKAGES) {
            if (PackageUtils.isPackageInstalled(pkg)) {
                return true;
            }
        }
        return false;
    }

    private static final class InstallResultCapture {
        final CallbackHelper mCallbackHelper = new CallbackHelper();
        final AtomicReference<String> mMintedPackage = new AtomicReference<>();
        final AtomicInteger mResultCode = new AtomicInteger(-1);
    }

    private UiDevice setUpRealOsMinter() throws Exception {
        // Must be called before the first getServer() because EmbeddedTestServerRule starts lazily.
        mEmbeddedTestServerRule.setServerUsesHttps(false);

        Assume.assumeTrue(
                "WebApp minter module not installed on this image", isWebAppMinterInstalled());

        UiDevice uiDevice = UiDevice.getInstance(InstrumentationRegistry.getInstrumentation());
        mUiDevice = uiDevice;

        mPrevMinterSetting =
                uiDevice.executeShellCommand("settings get global enable_webapp_minter").trim();
        uiDevice.executeShellCommand("settings put global enable_webapp_minter 1");
        uiDevice.executeShellCommand("input keyevent KEYCODE_WAKEUP");
        uiDevice.executeShellCommand("wm dismiss-keyguard");
        return uiDevice;
    }

    private InstallResultCapture registerInstallResultObserver() {
        InstallResultCapture capture = new InstallResultCapture();
        TwaInstaller.setInstallResultObserverForTesting(
                (pkg, code) -> {
                    mMintedPackage = pkg;
                    capture.mMintedPackage.set(pkg);
                    capture.mResultCode.set(code);
                    capture.mCallbackHelper.notifyCalled();
                });
        return capture;
    }

    private void verifyStandaloneTwaLaunched(
            ChromeTabbedActivity tabbedActivity,
            String pageUrl,
            @Nullable String expectedClientPackage)
            throws Exception {
        CustomTabActivity customTabActivity =
                ChromeActivityTestRule.waitFor(CustomTabActivity.class, STARTUP_TIMEOUT);
        mLaunchedCustomTabActivity = customTabActivity;
        Assert.assertEquals(ActivityType.TRUSTED_WEB_ACTIVITY, customTabActivity.getActivityType());
        if (expectedClientPackage != null) {
            Assert.assertEquals(
                    expectedClientPackage,
                    customTabActivity.getIntentDataProvider().getClientPackageName());
        }

        // Hop on by exact Activity instance: hermetic tests launch CustomTabActivity in the same
        // task as ChromeTabbedActivity, whereas real-OS minted TWAs launch in a separate task.
        CctPageStation twaPage =
                Triggers.noopTo()
                        .withTimeout(STARTUP_TIMEOUT)
                        .reach(
                                CctPageStation.newBuilder()
                                        .withExpectedUrlSubstring(pageUrl)
                                        .asEntryPoint()
                                        .hoppingOnAt(customTabActivity));
        CriteriaHelper.pollUiThread(
                () -> {
                    var state = customTabActivity.getCurrentPageVerifier().getState();
                    Criteria.checkThat(state, Matchers.notNullValue());
                    Criteria.checkThat(state.status, Matchers.is(VerificationStatus.SUCCESS));
                },
                STARTUP_TIMEOUT,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        Assert.assertTrue(TrustedWebActivityTestUtil.isTrustedWebActivity(customTabActivity));

        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        String result =
                                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                        twaPage.webContentsElement.value(),
                                        "window.matchMedia('(display-mode: standalone)').matches");
                        Criteria.checkThat(result, Matchers.is("true"));
                    } catch (TimeoutException e) {
                        Criteria.checkThat("JS evaluation timed out", false, Matchers.is(true));
                    }
                },
                STARTUP_TIMEOUT,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);

        int remainingTabCount =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> tabbedActivity.getTabModelSelector().getTotalTabCount());
        Assert.assertTrue(
                "Originating browser window should not remain with zero tabs",
                remainingTabCount > 0);
    }

    private static void clickInstallConfirmButton(UiDevice uiDevice, Pattern buttonPattern) {
        long deadline = SystemClock.uptimeMillis() + CONFIRM_DIALOG_TIMEOUT_MS;
        while (SystemClock.uptimeMillis() < deadline) {
            try {
                UiObject2 button =
                        uiDevice.findObject(By.pkg(WEBAPP_MINTER_PKG).text(buttonPattern));
                if (button == null) {
                    button = uiDevice.findObject(By.pkg(WEBAPP_MINTER_PKG).desc(buttonPattern));
                }
                if (button != null) {
                    UiObject2 current = button;
                    while (current != null && !current.isClickable()) {
                        current = current.getParent();
                    }
                    if (current != null && current.isEnabled()) {
                        current.click();
                        return;
                    }
                }
            } catch (StaleObjectException ignored) {
            }
            SystemClock.sleep(100);
        }
        Assert.fail(
                "InstallConfirmActivity button matching pattern '"
                        + buttonPattern
                        + "' did not appear or was not clickable within "
                        + CONFIRM_DIALOG_TIMEOUT_MS
                        + "ms");
    }

    private ChromeTabbedActivity startTabbedActivityAndTriggerInstall(String pageUrl)
            throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        ChromeTabbedActivity.interceptMoveTaskToBackForTesting();

        Intent browserIntent = new Intent(Intent.ACTION_VIEW, Uri.parse("about:blank"));
        browserIntent.setComponent(new ComponentName(context, ChromeTabbedActivity.class));
        browserIntent.putExtra(Browser.EXTRA_APPLICATION_ID, context.getPackageName());
        browserIntent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        IntentUtils.addTrustedIntentExtras(browserIntent);
        context.startActivity(browserIntent);

        ChromeTabbedActivity tabbedActivity =
                ChromeActivityTestRule.waitFor(ChromeTabbedActivity.class, STARTUP_TIMEOUT);
        ChromeActivityTestRule.waitForActivityCompletelyLoaded(tabbedActivity);
        Tab tab = ThreadUtils.runOnUiThreadBlocking(() -> tabbedActivity.getActivityTab());
        BasePageStation.loadUrlTo(tab, pageUrl).reach(WebPageStation.at(pageUrl).shownIn(tab));

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    boolean started =
                            new AddToHomescreenCoordinator(
                                            tab.getWebContents(),
                                            tabbedActivity,
                                            tabbedActivity.getWindowAndroid(),
                                            tabbedActivity.getModalDialogManager())
                                    .showForAppMenu(AppMenuVerbiage.APP_MENU_OPTION_INSTALL);
                    Assert.assertTrue("AddToHomescreenCoordinator failed to start", started);
                });
        return tabbedActivity;
    }

    /**
     * End-to-end integration test verifying that when {@code kAndroidAutoMintedTWA} is enabled, an
     * installable web app is installed via {@link TwaInstaller} and launched into a standalone
     * {@link CustomTabActivity} in Trusted Web Activity mode, matching {@code
     * window.matchMedia('(display-mode: standalone)').matches === true}.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    @Features.EnableFeatures({ChromeFeatureList.ANDROID_AUTO_MINTED_TWA})
    public void testInstallAndLaunchAutoMintedTwa() throws Exception {
        // Must be called before the first getServer() because EmbeddedTestServerRule starts lazily.
        mEmbeddedTestServerRule.setServerUsesHttps(true);
        WebappsUtils.setIsWebAppServiceEnabledForTesting(true);

        String pageUrl =
                mEmbeddedTestServerRule
                        .getServer()
                        .getURL("/chrome/test/data/banners/manifest_test_page.html");
        String expectedManifestUrl =
                mEmbeddedTestServerRule
                        .getServer()
                        .getURL("/chrome/test/data/banners/manifest.json");

        Context context = ApplicationProvider.getApplicationContext();
        Intent twaIntent =
                TrustedWebActivityTestUtil.createTrustedWebActivityIntentAndVerifiedSession(
                        pageUrl, context.getPackageName());
        twaIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        CallbackHelper installCallbackHelper = new CallbackHelper();
        AtomicReference<String> installedTitle = new AtomicReference<>();
        AtomicReference<String> installedManifestUrl = new AtomicReference<>();
        TwaInstaller.setInstallDelegateForTesting(
                (title,
                        manifestUrl,
                        installSucceededCallback,
                        installFailedCallback,
                        installCancelledCallback) -> {
                    installedTitle.set(title);
                    installedManifestUrl.set(manifestUrl);
                    installSucceededCallback.run();
                    context.startActivity(twaIntent);
                    installCallbackHelper.notifyCalled();
                    return true;
                });

        HistogramWatcher displayModeWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Webapp.Install.DisplayMode2", DisplayMode.STANDALONE);

        ChromeTabbedActivity tabbedActivity = startTabbedActivityAndTriggerInstall(pageUrl);

        installCallbackHelper.waitForOnly();
        displayModeWatcher.pollInstrumentationThreadUntilSatisfied();

        Assert.assertEquals("Manifest test app", installedTitle.get());
        Assert.assertEquals(expectedManifestUrl, installedManifestUrl.get());

        verifyStandaloneTwaLaunched(tabbedActivity, pageUrl, /* expectedClientPackage= */ null);
    }

    /**
     * Real-OS integration test verifying that on Android 17+ with the WebApp module installed,
     * confirming the {@code InstallConfirmActivity} mints and installs a real separate-UID TWA APK,
     * which launches into a standalone Trusted Web Activity bound back to Chrome.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    @Features.EnableFeatures({ChromeFeatureList.ANDROID_AUTO_MINTED_TWA})
    @MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
    public void testRealOsInstallConfirmAndLaunchAutoMintedTwa() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        UiDevice uiDevice = setUpRealOsMinter();

        String pageUrl =
                mEmbeddedTestServerRule
                        .getServer()
                        .getURL("/chrome/test/data/banners/manifest_test_page.html");
        CommandLine.getInstance()
                .appendSwitchWithValue(
                        ChromeSwitches.DISABLE_DIGITAL_ASSET_LINK_VERIFICATION, pageUrl);
        ResettersForTesting.register(
                () ->
                        CommandLine.getInstance()
                                .removeSwitch(
                                        ChromeSwitches.DISABLE_DIGITAL_ASSET_LINK_VERIFICATION));

        InstallResultCapture capture = registerInstallResultObserver();

        HistogramWatcher displayModeWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord("Webapp.Install.DisplayMode2", DisplayMode.STANDALONE)
                        .build();

        ChromeTabbedActivity tabbedActivity = startTabbedActivityAndTriggerInstall(pageUrl);

        clickInstallConfirmButton(uiDevice, CONFIRM_BUTTON_PATTERN);

        capture.mCallbackHelper.waitForOnly(MINT_INSTALL_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        displayModeWatcher.pollInstrumentationThreadUntilSatisfied();
        Assert.assertEquals(WebAppInstallRequest.RESULT_SUCCESS, capture.mResultCode.get());

        String mintedPkg = capture.mMintedPackage.get();
        Assert.assertNotNull("Minted package name should not be null", mintedPkg);
        Assert.assertTrue(
                "Minted package name must be valid: " + mintedPkg,
                SAFE_PACKAGE_NAME.matcher(mintedPkg).matches());

        int mintedUid = context.getPackageManager().getPackageUid(mintedPkg, 0);
        Assert.assertTrue(
                "Minted TWA should run under a distinct OS UID", mintedUid != Process.myUid());

        TrustedWebActivityTestUtil.spoofVerification(mintedPkg, pageUrl);

        Intent launchIntent = context.getPackageManager().getLaunchIntentForPackage(mintedPkg);
        Assert.assertNotNull("Launch intent for minted TWA should not be null", launchIntent);
        launchIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        context.startActivity(launchIntent);

        verifyStandaloneTwaLaunched(tabbedActivity, pageUrl, mintedPkg);
    }

    /**
     * Real-OS integration test verifying that on Android 17+ with the WebApp module installed,
     * cancelling the {@code InstallConfirmActivity} reports {@code RESULT_CANCELLED_BY_USER} to the
     * install result observer.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    @Features.EnableFeatures({ChromeFeatureList.ANDROID_AUTO_MINTED_TWA})
    @MinAndroidSdkLevel(Build.VERSION_CODES.CINNAMON_BUN)
    public void testRealOsCancelInstallConfirmDialog() throws Exception {
        UiDevice uiDevice = setUpRealOsMinter();

        String pageUrl =
                mEmbeddedTestServerRule
                        .getServer()
                        .getURL("/chrome/test/data/banners/manifest_test_page.html");

        InstallResultCapture capture = registerInstallResultObserver();

        HistogramWatcher displayModeWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Webapp.Install.DisplayMode2")
                        .build();

        startTabbedActivityAndTriggerInstall(pageUrl);

        clickInstallConfirmButton(uiDevice, CANCEL_BUTTON_PATTERN);

        capture.mCallbackHelper.waitForOnly(CONFIRM_DIALOG_TIMEOUT_MS, TimeUnit.MILLISECONDS);
        displayModeWatcher.assertExpected();
        Assert.assertEquals(
                WebAppInstallRequest.RESULT_CANCELLED_BY_USER, capture.mResultCode.get());
        Assert.assertNull(capture.mMintedPackage.get());
    }
}
