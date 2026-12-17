// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import static org.junit.Assert.assertEquals;

import android.app.Activity;
import android.content.ClipData;
import android.content.ComponentName;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.Resources;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Parcelable;
import android.os.Process;
import android.os.SystemClock;
import android.provider.Browser;
import android.text.TextUtils;
import android.util.Pair;

import androidx.browser.trusted.sharing.ShareData;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.LargeTest;
import androidx.test.runner.lifecycle.Stage;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.CommandLine;
import org.chromium.base.FileUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.ImportantFormFactors;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.build.annotations.Nullable;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.banners.AppMenuVerbiage;
import org.chromium.chrome.browser.browserservices.intents.WebApkExtras;
import org.chromium.chrome.browser.browserservices.intents.WebappConstants;
import org.chromium.chrome.browser.browserservices.ui.controller.CurrentPageVerifier;
import org.chromium.chrome.browser.browserservices.ui.controller.CurrentPageVerifier.VerificationStatus;
import org.chromium.chrome.browser.customtabs.CustomTabDelegateFactory;
import org.chromium.chrome.browser.customtabs.content.WebAppLaunchHandler;
import org.chromium.chrome.browser.document.ChromeLauncherActivity;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.test.MockCertVerifierRuleAndroid;
import org.chromium.chrome.test.ChromeActivityTestRule;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.page.BasePageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.page.WebappPageStation;
import org.chromium.chrome.test.util.ChromeApplicationTestUtils;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.components.webapk.lib.client.WebApkValidator;
import org.chromium.components.webapk.proto.WebApkProto;
import org.chromium.components.webapps.AddToHomescreenCoordinator;
import org.chromium.components.webapps.AddToHomescreenDialogView;
import org.chromium.components.webapps.AddToHomescreenProperties;
import org.chromium.components.webapps.AddToHomescreenViewDelegate;
import org.chromium.components.webapps.AppType;
import org.chromium.components.webapps.WebApkInstallResult;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.test.util.TestWebServer;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.test.util.DeviceRestriction;
import org.chromium.webapk.lib.client.WebApkNavigationClient;
import org.chromium.webapk.lib.client.WebApkServiceConnectionManager;
import org.chromium.webapk.lib.common.WebApkConstants;
import org.chromium.webapk.lib.runtime_library.IWebApkApi;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Objects;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicLong;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Integration tests for the WebAPK feature.
 *
 * <p><b>Harness setup:</b> Tests exercise three distinct Linux UIDs: Chrome under test ({@code
 * org.chromium.chrome.tests}), the standalone {@code JavatestsWebApk.apk} ({@code
 * //chrome/android/webapk/shell_apk:javatests_webapk}, package {@code org.chromium.webapk.test}),
 * and {@code ChromePublicTestSupport.apk} ({@code
 * //chrome/test/android/chrome_public_test_support:chrome_public_test_support_apk}, package {@code
 * org.chromium.chrome.tests.support}). {@code chrome_public_test_apk} bundles and pre-installs
 * {@code JavatestsWebApk.apk} with {@code https://pwa-directory.appspot.com/} statically compiled
 * into its manifest {@code <intent-filter>} and {@code scope_url} metadata ({@code
 * manifest/javatest_manifest_config_delta.json}). {@code ChromePublicTestSupport.apk} hosts {@code
 * TestCrossUidContentProvider} and {@code TestCrossUidLaunchActivity} in a third UID to stage files
 * and initiate cross-UID intent launches. {@link #setUp()} maps that host to the local HTTPS {@code
 * EmbeddedTestServer} via {@code --host-resolver-rules} and {@link MockCertVerifierRuleAndroid},
 * and calls {@link WebApkValidator#setDisableValidationForTesting} because the test APK is signed
 * with the local build key rather than the production minting key.
 *
 * <p><b>Real vs. stubbed boundaries:</b> Launching via {@code org.chromium.webapk.test} exercises
 * the real cross-UID shell APK trampoline ({@code H2OTransparentLauncherActivity -> SplashActivity
 * -> WebappLauncherActivity -> SameTaskWebApkActivity}), real {@code PackageManager} metadata and
 * intent-filter lookup, and cross-UID {@code WebApkService} binding. In {@link
 * #testInstallAndLaunchWebApk}, a local {@link TestWebServer} ({@code --webapk-server-url}) stubs
 * the minting server response with {@code org.chromium.webapk.test}, causing {@code
 * WebApkInstaller} to complete immediately because the package is already installed (skipping
 * server APK generation and Google Play or {@code PackageInstaller} installation).
 *
 * <p>Prefer {@link WebApkActivityTestRule} when testing post-install {@link WebappActivity} UI and
 * lifecycle without needing installation or the cross-UID shell APK trampoline.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@DoNotBatch(reason = "Tests activity start behavior")
@ImportantFormFactors(DeviceFormFactor.DESKTOP)
public class WebApkIntegrationTest {
    public final WebApkActivityTestRule mActivityTestRule = new WebApkActivityTestRule();

    public MockCertVerifierRuleAndroid mCertVerifierRule =
            new MockCertVerifierRuleAndroid(0 /* net::OK */);

    @Rule
    public RuleChain mRuleChain =
            RuleChain.emptyRuleChain().around(mActivityTestRule).around(mCertVerifierRule);

    private static final long STARTUP_TIMEOUT = 15000L;
    private static final long ECHO_TIMEOUT_MS = 25000L;
    private static final String WEBAPK_PACKAGE = "org.chromium.webapk.test";
    private static final String WEBAPK_ORIGIN = "https://pwa-directory.appspot.com";
    private static final String ECHO_URL = WEBAPK_ORIGIN + "/echoall";
    private static final String SHARE_ACTIVITY = "org.chromium.webapk.shell_apk.ShareActivity0";
    private static final String LAUNCHER_ACTIVITY =
            "org.chromium.webapk.shell_apk.h2o.H2OTransparentLauncherActivity";
    private static final String SUPPORT_PACKAGE = "org.chromium.chrome.tests.support";
    private static final String LAUNCH_ACTIVITY = SUPPORT_PACKAGE + ".TestCrossUidLaunchActivity";

    // Keep in sync with TestCrossUidContentProvider and TestCrossUidLaunchActivity.
    private static final Uri CONTROL_URI =
            Uri.parse("content://" + SUPPORT_PACKAGE + ".provider.control");
    private static final String METHOD_STAGE_FILE = "stageFile";
    private static final String METHOD_RESET = "reset";
    private static final String EXTRA_BYTES = "bytes";
    private static final String EXTRA_DISPLAY_NAME = "displayName";
    private static final String EXTRA_MIME_TYPE = "mimeType";
    private static final String EXTRA_GRANT_TO_PACKAGE = "grantToPackage";
    private static final String EXTRA_MODE_FLAGS = "modeFlags";
    private static final String EXTRA_URI = "uri";
    private static final String EXTRA_TARGET_INTENT = "targetIntent";
    private static final String EXTRA_CLIP_URI = "clipUri";

    private final List<File> mStagedTempFiles = new ArrayList<>();
    private boolean mCreatedNetExportDir;

    @Before
    public void setUp() {
        mActivityTestRule.getEmbeddedTestServerRule().setServerUsesHttps(true);
        Uri mapToUri =
                Uri.parse(mActivityTestRule.getEmbeddedTestServerRule().getServer().getURL("/"));
        // Route requests for the test WebAPK's compiled-in pwa-directory.appspot.com scope to the
        // local EmbeddedTestServer (see class Javadoc).
        CommandLine.getInstance()
                .appendSwitchWithValue(
                        ContentSwitches.HOST_RESOLVER_RULES,
                        "MAP * "
                                + mapToUri.getAuthority()
                                + ", EXCLUDE 127.0.0.1, EXCLUDE localhost");
        WebApkValidator.setDisableValidationForTesting(true);
        Assert.assertNotNull(
                "ChromePublicTestSupport control provider unavailable",
                ApplicationProvider.getApplicationContext()
                        .getContentResolver()
                        .call(CONTROL_URI, METHOD_RESET, null, null));
    }

    @After
    public void tearDown() {
        try {
            ApplicationProvider.getApplicationContext()
                    .getContentResolver()
                    .call(CONTROL_URI, METHOD_RESET, null, null);
        } catch (Exception ignored) {
            // Ignore cleanup errors if the support process or APK is unavailable.
        }
        ThreadUtils.runOnUiThreadBlocking(WebAppLaunchHandler::clearVerifiedDataForTesting);
        for (File file : mStagedTempFiles) {
            if (file.exists()) {
                file.delete();
            }
        }
        mStagedTempFiles.clear();
        File internalDir =
                new File(ApplicationProvider.getApplicationContext().getCacheDir(), "net-export");
        if (mCreatedNetExportDir && internalDir.exists() && internalDir.isDirectory()) {
            internalDir.delete();
            mCreatedNetExportDir = false;
        }
    }

    private static String readUriAsString(Context context, Uri uri) throws Exception {
        try (InputStream is = context.getContentResolver().openInputStream(uri)) {
            Assert.assertNotNull("Should be able to read " + uri, is);
            return new String(FileUtils.readStream(is), StandardCharsets.UTF_8);
        }
    }

    private static Uri stageCrossUidFile(
            Context context,
            String displayName,
            String mimeType,
            String content,
            @Nullable String grantToPackage) {
        Bundle stageExtras = new Bundle();
        stageExtras.putString(EXTRA_DISPLAY_NAME, displayName);
        stageExtras.putString(EXTRA_MIME_TYPE, mimeType);
        stageExtras.putByteArray(EXTRA_BYTES, content.getBytes(StandardCharsets.UTF_8));
        if (grantToPackage != null) {
            stageExtras.putString(EXTRA_GRANT_TO_PACKAGE, grantToPackage);
            stageExtras.putInt(EXTRA_MODE_FLAGS, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        }
        Bundle stageResult =
                context.getContentResolver()
                        .call(CONTROL_URI, METHOD_STAGE_FILE, null, stageExtras);
        Assert.assertNotNull(stageResult);
        String uriString = stageResult.getString(EXTRA_URI);
        Assert.assertNotNull(uriString);
        return Uri.parse(uriString);
    }

    private Uri stageChromeInternalFileUri(
            Context context, String fileName, String content, boolean includeUserPrefix)
            throws Exception {
        File internalDir = new File(context.getCacheDir(), "net-export");
        if (!internalDir.exists()) {
            mCreatedNetExportDir = internalDir.mkdirs();
        }
        File internalFile = new File(internalDir, fileName);
        try (FileOutputStream fos = new FileOutputStream(internalFile)) {
            fos.write(content.getBytes(StandardCharsets.UTF_8));
        }
        mStagedTempFiles.add(internalFile);
        String authority =
                (includeUserPrefix ? (Process.myUid() / 100000) + "@" : "")
                        + context.getPackageName()
                        + ".FileProvider";
        Uri uri = Uri.parse("content://" + authority + "/cache/" + fileName);
        Assert.assertEquals(content, readUriAsString(context, uri));
        return uri;
    }

    private static Tab waitForWebApkTab(WebappActivity activity) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Tab candidateTab = activity.getActivityTab();
                    Criteria.checkThat(candidateTab, Matchers.notNullValue());
                    Criteria.checkThat(candidateTab.getWebContents(), Matchers.notNullValue());
                },
                STARTUP_TIMEOUT,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        return ThreadUtils.runOnUiThreadBlocking(activity::getActivityTab);
    }

    private static void waitForStandaloneDisplayMode(Tab tab) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        String result =
                                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                        tab.getWebContents(),
                                        "window.matchMedia('(display-mode:"
                                                + " standalone)').matches");
                        Criteria.checkThat(result, Matchers.is("true"));
                    } catch (TimeoutException e) {
                        Criteria.checkThat("JS evaluation timed out", false, Matchers.is(true));
                    }
                },
                STARTUP_TIMEOUT,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    private String launchCrossUidAndAssertEchoContains(
            Context context,
            Intent targetIntent,
            @Nullable String clipUri,
            int modeFlags,
            String... expectedSubstrings)
            throws Exception {
        return launchCrossUidAndAssertEchoContainsWithActivity(
                        context, targetIntent, clipUri, modeFlags, expectedSubstrings)
                .second;
    }

    private Pair<WebappActivity, String> launchCrossUidAndAssertEchoContainsWithActivity(
            Context context,
            Intent targetIntent,
            @Nullable String clipUri,
            int modeFlags,
            String... expectedSubstrings)
            throws Exception {
        Intent launchIntent = new Intent();
        launchIntent.setComponent(new ComponentName(SUPPORT_PACKAGE, LAUNCH_ACTIVITY));
        launchIntent.putExtra(EXTRA_TARGET_INTENT, targetIntent);
        if (clipUri != null) {
            launchIntent.putExtra(EXTRA_CLIP_URI, clipUri);
        }
        launchIntent.putExtra(EXTRA_MODE_FLAGS, modeFlags);
        launchIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        context.startActivity(launchIntent);

        WebappActivity lastActivity =
                ChromeActivityTestRule.waitFor(WebappActivity.class, STARTUP_TIMEOUT);
        Assert.assertEquals(ActivityType.WEB_APK, lastActivity.getActivityType());

        Tab tab = waitForWebApkTab(lastActivity);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            ChromeTabUtils.getUrlStringOnUiThread(tab), Matchers.is(ECHO_URL));
                },
                ECHO_TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);

        String[] preText = new String[1];
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    WebContents webContents =
                            ThreadUtils.runOnUiThreadBlocking(
                                    () -> {
                                        Tab activeTab = lastActivity.getActivityTab();
                                        return activeTab != null
                                                ? activeTab.getWebContents()
                                                : null;
                                    });
                    Criteria.checkThat(webContents, Matchers.notNullValue());
                    String text;
                    try {
                        text =
                                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                        webContents,
                                        "document.readyState === 'complete' &&"
                                                + " document.querySelector('pre') ?"
                                                + " document.querySelector('pre').innerText : ''");
                    } catch (Exception e) {
                        text = "JS_ERROR: " + e.getMessage();
                    }
                    preText[0] = text;
                    for (String expected : expectedSubstrings) {
                        Criteria.checkThat(text, Matchers.containsString(expected));
                    }
                },
                ECHO_TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        return Pair.create(lastActivity, preText[0]);
    }

    private static TestWebServer startStubWebApkServer() throws Exception {
        TestWebServer webServer = TestWebServer.start();
        byte[] responseProto =
                WebApkProto.WebApkResponse.newBuilder()
                        .setPackageName(WEBAPK_PACKAGE)
                        .setVersion("1")
                        .setToken("token")
                        .build()
                        .toByteArray();
        List<Pair<String, String>> responseHeaders = new ArrayList<>();
        responseHeaders.add(Pair.create("Content-Type", "application/x-protobuf"));
        String serverUrl = webServer.setResponse("/webapkserver", responseProto, responseHeaders);
        CommandLine.getInstance().appendSwitchWithValue("webapk-server-url", serverUrl);
        return webServer;
    }

    private static ChromeTabbedActivity launchChromeTabbedActivity(Context context) {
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
        return tabbedActivity;
    }

    private static void installWebApkAndWait(ChromeTabbedActivity tabbedActivity, Tab tab) {
        HistogramWatcher installWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "WebApk.Install.InstallResult", WebApkInstallResult.SUCCESS);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    boolean started =
                            new TestAddToHomescreenCoordinator(
                                            tab.getWebContents(),
                                            tabbedActivity,
                                            tabbedActivity.getWindowAndroid(),
                                            tabbedActivity.getModalDialogManager(),
                                            "",
                                            AppType.WEBAPK)
                                    .showForAppMenu(AppMenuVerbiage.APP_MENU_OPTION_INSTALL);
                    Assert.assertTrue("AddToHomescreenCoordinator failed to start", started);
                });

        installWatcher.pollInstrumentationThreadUntilSatisfied();
    }

    private static WebappPageStation launchOrAwaitInstalledWebApk(
            String url, @Nullable Tab tabToReparent, @Nullable String reparentScope) {
        TripBuilder launchTrip;
        if (!WebApkInstallService.shouldAutoLaunchAfterInstall()) {
            Intent launchIntent =
                    WebApkNavigationClient.createLaunchWebApkIntent(WEBAPK_PACKAGE, url, false);
            if (tabToReparent != null) {
                String scope = Objects.requireNonNull(reparentScope);
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                WebApkReparentingHandler.getInstance()
                                        .prepareIntentForReparenting(
                                                launchIntent,
                                                tabToReparent,
                                                WEBAPK_PACKAGE,
                                                url,
                                                scope));
            }
            launchTrip = Triggers.startActivityTo(launchIntent);
        } else {
            launchTrip = Triggers.noopTo();
        }

        WebappPageStation webappPage =
                launchTrip
                        .withTimeout(STARTUP_TIMEOUT)
                        .reach(WebappPageStation.at(url).inNewWindow());
        WebappActivity webappActivity = webappPage.getActivity();
        Assert.assertEquals(ActivityType.WEB_APK, webappActivity.getActivityType());
        WebappActivityTestRule.waitUntilSplashHides(webappActivity);
        return webappPage;
    }

    /** Tests that sending deep link intent to WebAPK launches WebAPK Activity. */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    public void testDeepLink() {
        String pageUrl = "https://pwa-directory.appspot.com/defaultresponse";

        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(pageUrl));
        intent.setPackage("org.chromium.webapk.test");
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        ApplicationProvider.getApplicationContext().startActivity(intent);

        WebappActivity lastActivity =
                ChromeActivityTestRule.waitFor(WebappActivity.class, STARTUP_TIMEOUT);
        Assert.assertEquals(ActivityType.WEB_APK, lastActivity.getActivityType());
        Assert.assertEquals(pageUrl, lastActivity.getIntentDataProvider().getUrlToLoad());
    }

    /**
     * Tests that Chrome will trampoline out to WebAPKs if they exist but are not verified. See
     * https://crbug.com/40191153
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    @MinAndroidSdkLevel(Build.VERSION_CODES.S)
    public void testWebApkTrampoline() {
        Context targetContext = ApplicationProvider.getApplicationContext();
        String pageUrl = "https://pwa-directory.appspot.com/defaultresponse";

        // Make a standard browsable Intent to a page within the WebAPK's scope.
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(pageUrl));
        intent.addCategory(Intent.CATEGORY_BROWSABLE);

        // FLAG_ACTIVITY_NEW_TASK required because we're launching from a non-Activity context.
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        // We need to set the component name to make sure the Intent ends up in the Chrome build
        // that we're testing. We can't set the package name, because our launch code has special
        // handling if the package name is set and is equal to Chrome
        // (see RedirectHandler#updateIntent).
        intent.setComponent(new ComponentName(targetContext, ChromeLauncherActivity.class));

        targetContext.startActivity(intent);

        // Check we end up in the WebAPK.
        ChromeActivityTestRule.waitFor(WebappActivity.class, STARTUP_TIMEOUT);
    }

    /**
     * Tests launching WebAPK via multipart POST share intent across UID boundaries with a transient
     * Intent ClipData grant.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    @Features.EnableFeatures("ShareTargetWaitForServiceWorker:timeout/50ms")
    public void testCrossUidMultipartShareTextAndFile() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();

        Uri fileUri =
                stageCrossUidFile(
                        context,
                        "hello-webapk.txt",
                        "text/plain",
                        "WebAPK cross-UID file payload",
                        null);

        ContentResolver contentResolver = context.getContentResolver();
        Assert.assertThrows(
                SecurityException.class, () -> contentResolver.openInputStream(fileUri));

        int webApkUid = context.getPackageManager().getPackageUid(WEBAPK_PACKAGE, 0);
        Assert.assertEquals(
                PackageManager.PERMISSION_DENIED,
                context.checkUriPermission(
                        fileUri, 0, webApkUid, Intent.FLAG_GRANT_READ_URI_PERMISSION));

        Intent shareIntent = new Intent(Intent.ACTION_SEND);
        shareIntent.setComponent(new ComponentName(WEBAPK_PACKAGE, SHARE_ACTIVITY));
        shareIntent.setType("text/plain");
        shareIntent.putExtra(Intent.EXTRA_SUBJECT, "Fun tea parties");
        shareIntent.putExtra(Intent.EXTRA_TEXT, "Boston");
        shareIntent.putExtra(Intent.EXTRA_STREAM, fileUri);

        launchCrossUidAndAssertEchoContains(
                context,
                shareIntent,
                fileUri.toString(),
                Intent.FLAG_GRANT_READ_URI_PERMISSION,
                "Fun tea parties",
                "Boston",
                "hello-webapk.txt",
                "WebAPK cross-UID file payload");
    }

    /**
     * Tests that warm-starting an already-running {@link WebappActivity} via {@link
     * WebappLauncherActivity} with a share intent preserves transient URI read grants after {@link
     * WebappLauncherActivity} is destroyed.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    // Cold-load manifest_no_service_worker.html so no same-origin service worker bypasses
    // ShareTargetWaitForServiceWorker, and use 2000ms for headroom against emulator onDestroy()
    // scheduling jitter before the upload navigation reads the URI.
    @Features.EnableFeatures("ShareTargetWaitForServiceWorker:timeout/2000ms")
    public void testWarmStartWebappActivityShare() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();

        String initialUrl =
                WEBAPK_ORIGIN + "/chrome/test/data/banners/manifest_no_service_worker.html";
        Intent coldLaunchIntent = new Intent(WebappLauncherActivity.ACTION_START_WEBAPP);
        coldLaunchIntent.setComponent(
                new ComponentName(
                        context.getPackageName(), WebappLauncherActivity.class.getName()));
        coldLaunchIntent.putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, WEBAPK_PACKAGE);
        coldLaunchIntent.putExtra(WebApkConstants.EXTRA_URL, initialUrl);
        coldLaunchIntent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        WebappPageStation webappPage =
                Triggers.startActivityTo(coldLaunchIntent)
                        .withTimeout(STARTUP_TIMEOUT)
                        .reach(WebappPageStation.at(initialUrl).inNewWindow());
        WebappActivity webappActivity = webappPage.getActivity();
        Assert.assertEquals(ActivityType.WEB_APK, webappActivity.getActivityType());
        Tab tab = webappPage.getTab();
        WebappActivityTestRule.waitUntilSplashHides(webappActivity);

        Uri fileUri =
                stageCrossUidFile(
                        context,
                        "warm-share.txt",
                        "text/plain",
                        "WebAPK warm-start payload",
                        WEBAPK_PACKAGE);
        ContentResolver contentResolver = context.getContentResolver();
        Assert.assertThrows(
                SecurityException.class, () -> contentResolver.openInputStream(fileUri));
        int webApkUid = context.getPackageManager().getPackageUid(WEBAPK_PACKAGE, 0);
        Assert.assertEquals(
                PackageManager.PERMISSION_GRANTED,
                context.checkUriPermission(
                        fileUri, 0, webApkUid, Intent.FLAG_GRANT_READ_URI_PERMISSION));

        AtomicReference<Activity> warmLauncher = new AtomicReference<>();
        AtomicBoolean launcherDestroyed = new AtomicBoolean();
        AtomicBoolean sawEchoNavigation = new AtomicBoolean();
        AtomicBoolean launcherDestroyedBeforeShareNav = new AtomicBoolean();
        AtomicLong warmLauncherCreatedMs = new AtomicLong(-1L);
        AtomicLong launcherDestroyedMs = new AtomicLong(-1L);
        AtomicLong echoNavStartedMs = new AtomicLong(-1L);
        ApplicationStatus.ActivityStateListener listener =
                (activity, newState) -> {
                    if (activity instanceof WebappLauncherActivity) {
                        if (newState == ActivityState.CREATED
                                && warmLauncher.compareAndSet(null, activity)) {
                            warmLauncherCreatedMs.set(SystemClock.elapsedRealtime());
                        } else if (activity == warmLauncher.get()
                                && newState == ActivityState.DESTROYED) {
                            launcherDestroyedMs.set(SystemClock.elapsedRealtime());
                            launcherDestroyed.set(true);
                        }
                    }
                };
        TabObserver tabObserver =
                new TabObserver() {
                    @Override
                    public void onDidStartNavigationInPrimaryMainFrame(
                            Tab observedTab, NavigationHandle navigationHandle) {
                        if (ECHO_URL.equals(navigationHandle.getUrl().getSpec())
                                && sawEchoNavigation.compareAndSet(false, true)) {
                            echoNavStartedMs.set(SystemClock.elapsedRealtime());
                            launcherDestroyedBeforeShareNav.set(launcherDestroyed.get());
                        }
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ApplicationStatus.registerStateListenerForAllActivities(listener);
                    tab.addObserver(tabObserver);
                });
        try {
            Intent shareIntent = new Intent(WebappLauncherActivity.ACTION_START_WEBAPP);
            shareIntent.setComponent(
                    new ComponentName(
                            context.getPackageName(), WebappLauncherActivity.class.getName()));
            shareIntent.putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, WEBAPK_PACKAGE);
            shareIntent.putExtra(WebApkConstants.EXTRA_URL, ECHO_URL);
            shareIntent.putExtra(
                    WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                    SHARE_ACTIVITY);
            shareIntent.putExtra(Intent.EXTRA_STREAM, fileUri);

            launchCrossUidAndAssertEchoContains(
                    context,
                    shareIntent,
                    fileUri.toString(),
                    Intent.FLAG_GRANT_READ_URI_PERMISSION,
                    "warm-share.txt",
                    "WebAPK warm-start payload");

            Assert.assertNotNull(
                    "Expected warm-start WebappLauncherActivity to be created", warmLauncher.get());
            CriteriaHelper.pollUiThread(
                    () -> Criteria.checkThat(launcherDestroyed.get(), Matchers.is(true)));
            Assert.assertTrue(
                    "Expected existing Tab to observe share navigation to " + ECHO_URL,
                    sawEchoNavigation.get());
            long createdMs = warmLauncherCreatedMs.get();
            long destroyDeltaMs =
                    launcherDestroyedMs.get() >= 0 && createdMs >= 0
                            ? launcherDestroyedMs.get() - createdMs
                            : -1L;
            long navStartDeltaMs =
                    echoNavStartedMs.get() >= 0 && createdMs >= 0
                            ? echoNavStartedMs.get() - createdMs
                            : -1L;
            Assert.assertTrue(
                    "Expected warm-start WebappLauncherActivity to reach DESTROYED before share"
                            + " navigation started (destroyDeltaMs="
                            + destroyDeltaMs
                            + ", navStartDeltaMs="
                            + navStartDeltaMs
                            + ")",
                    launcherDestroyedBeforeShareNav.get());
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        tab.removeObserver(tabObserver);
                        ApplicationStatus.unregisterActivityStateListener(listener);
                    });
        }
    }

    /**
     * Tests that unauthorized URIs and spoofed verified share data are rejected when sharing across
     * UIDs to a WebAPK.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    @Features.EnableFeatures("ShareTargetWaitForServiceWorker:timeout/50ms")
    public void testShareRejectsUnauthorizedAndSpoofedUris() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();

        // Grant read permission to Chrome only (not WEBAPK_PACKAGE) to exercise the confused-deputy
        // boundary.
        Uri secretUri =
                stageCrossUidFile(
                        context,
                        "chrome-only-secret.txt",
                        "text/plain",
                        "TOP_SECRET_CHROME_ONLY",
                        context.getPackageName());

        // Verify Chrome itself has read permission for secretUri.
        Assert.assertEquals("TOP_SECRET_CHROME_ONLY", readUriAsString(context, secretUri));
        int webApkUid = context.getPackageManager().getPackageUid(WEBAPK_PACKAGE, 0);
        Assert.assertEquals(
                PackageManager.PERMISSION_DENIED,
                context.checkUriPermission(
                        secretUri, 0, webApkUid, Intent.FLAG_GRANT_READ_URI_PERMISSION));

        Uri chromeProviderUri =
                stageChromeInternalFileUri(
                        context, "internal.txt", "CHROME_INTERNAL_PROVIDER_SECRET", false);
        Uri userInfoProviderUri =
                stageChromeInternalFileUri(
                        context, "internal-user.txt", "CHROME_USER_PREFIX_PROVIDER_SECRET", true);

        File localFile = new File(context.getCacheDir(), "local-secret.txt");
        try (FileOutputStream fos = new FileOutputStream(localFile)) {
            fos.write("LOCAL_FILE_SCHEME_SECRET".getBytes(StandardCharsets.UTF_8));
        }
        mStagedTempFiles.add(localFile);
        Uri fileUri = Uri.fromFile(localFile);

        ArrayList<Uri> streams = new ArrayList<>();
        streams.add(secretUri);
        streams.add(chromeProviderUri);
        streams.add(userInfoProviderUri);
        streams.add(fileUri);

        Intent intent = new Intent(Intent.ACTION_SEND_MULTIPLE);
        intent.setComponent(new ComponentName(WEBAPK_PACKAGE, SHARE_ACTIVITY));
        intent.setType("text/plain");
        intent.putExtra(Intent.EXTRA_SUBJECT, "Filtered Share");
        intent.putExtra(Intent.EXTRA_TEXT, "Safe Text Payload");
        intent.putParcelableArrayListExtra(Intent.EXTRA_STREAM, streams);
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        // Explicitly set text ClipData without URI grants so framework's
        // migrateExtraStreamToClipData does not auto-grant secretUri to org.chromium.webapk.test.
        intent.setClipData(ClipData.newPlainText("text", "Safe Text Payload"));
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        WebAppLaunchHandler.stashVerifiedShareDataForTesting(
                                intent,
                                new ShareData(
                                        "Spoofed Title",
                                        "Spoofed Payload",
                                        new ArrayList<>(streams))));

        String preText =
                launchCrossUidAndAssertEchoContains(context, intent, null, 0, "Safe Text Payload");
        Assert.assertFalse(preText.contains("TOP_SECRET_CHROME_ONLY"));
        Assert.assertFalse(preText.contains("CHROME_INTERNAL_PROVIDER_SECRET"));
        Assert.assertFalse(preText.contains("CHROME_USER_PREFIX_PROVIDER_SECRET"));
        Assert.assertFalse(preText.contains("LOCAL_FILE_SCHEME_SECRET"));
        Assert.assertFalse(preText.contains("chrome-only-secret.txt"));
        Assert.assertFalse(preText.contains("Spoofed Title"));
        Assert.assertFalse(preText.contains("Spoofed Payload"));
        Assert.assertFalse(preText.contains("internal.txt"));
        Assert.assertFalse(preText.contains("internal-user.txt"));
        Assert.assertFalse(preText.contains("secret.txt"));
    }

    /**
     * Tests that directly launching WebappLauncherActivity from an external UID with a spoofed
     * EXTRA_VERIFIED_SHARE_DATA_TOKEN strips the spoofed share data.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    @Features.EnableFeatures("ShareTargetWaitForServiceWorker:timeout/50ms")
    public void testDirectWebappLauncherStripsSpoofedVerifiedShareData() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();

        Uri chromeProviderUri =
                stageChromeInternalFileUri(
                        context, "internal.txt", "CHROME_INTERNAL_PROVIDER_SECRET", false);

        Intent directIntent = new Intent(WebappLauncherActivity.ACTION_START_WEBAPP);
        directIntent.setComponent(
                new ComponentName(
                        context.getPackageName(), WebappLauncherActivity.class.getName()));
        directIntent.putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, WEBAPK_PACKAGE);
        directIntent.putExtra(WebApkConstants.EXTRA_URL, ECHO_URL);
        directIntent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                SHARE_ACTIVITY);
        directIntent.putExtra(Intent.EXTRA_TEXT, "Direct Safe Payload");
        directIntent.putParcelableArrayListExtra(
                Intent.EXTRA_STREAM, new ArrayList<>(Collections.singletonList(chromeProviderUri)));
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        WebAppLaunchHandler.stashVerifiedShareDataForTesting(
                                directIntent,
                                new ShareData(
                                        "Spoofed Direct Title",
                                        "Spoofed Direct Payload",
                                        new ArrayList<>(
                                                Collections.singletonList(chromeProviderUri)))));
        directIntent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        String preText =
                launchCrossUidAndAssertEchoContains(
                        context, directIntent, null, 0, "Direct Safe Payload");
        Assert.assertFalse(preText.contains("CHROME_INTERNAL_PROVIDER_SECRET"));
        Assert.assertFalse(preText.contains("Spoofed Direct Title"));
        Assert.assertFalse(preText.contains("Spoofed Direct Payload"));
        Assert.assertFalse(preText.contains("internal.txt"));
    }

    /**
     * Tests that directly launching WebappLauncherActivity from an external UID with mismatched
     * extra types, a mixed non-Uri EXTRA_STREAM list, and non-allowlisted extras drops all invalid
     * extras across Binder without crashing while preserving valid share fields.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    @Features.EnableFeatures("ShareTargetWaitForServiceWorker:timeout/50ms")
    public void testDirectWebappLauncherDropsMismatchedExtrasAcrossBinder() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();

        Uri validFileUri =
                stageCrossUidFile(
                        context, "mixed-valid.txt", "text/plain", "MIXED_STREAM_FILE_SECRET", null);

        Intent directIntent = new Intent(WebappLauncherActivity.ACTION_START_WEBAPP);
        directIntent.setComponent(
                new ComponentName(
                        context.getPackageName(), WebappLauncherActivity.class.getName()));
        directIntent.putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, WEBAPK_PACKAGE);
        directIntent.putExtra(WebApkConstants.EXTRA_URL, ECHO_URL);
        directIntent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                SHARE_ACTIVITY);
        directIntent.putExtra(Intent.EXTRA_SUBJECT, "Safe Subject");
        directIntent.putExtra(Intent.EXTRA_TEXT, "Safe Text Payload");
        directIntent.putExtra(WebApkConstants.EXTRA_WEBAPK_LAUNCH_TIME, new int[] {1, 2, 3, 4});
        directIntent.putExtra(WebApkConstants.EXTRA_SPLASH_PROVIDED_BY_WEBAPK, "true");
        directIntent.putExtra(WebappConstants.EXTRA_SOURCE, "invalid_int");
        directIntent.putParcelableArrayListExtra(
                Intent.EXTRA_STREAM,
                new ArrayList<Parcelable>(
                        Arrays.asList(validFileUri, new ComponentName("com.example", "NotAUri"))));
        directIntent.putExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED, true);
        directIntent.putExtra(WebappConstants.EXTRA_ICON, "forged_icon");
        directIntent.putExtra(WebappConstants.EXTRA_DISPLAY_MODE, DisplayMode.FULLSCREEN);
        directIntent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        Pair<WebappActivity, String> result =
                launchCrossUidAndAssertEchoContainsWithActivity(
                        context,
                        directIntent,
                        validFileUri.toString(),
                        Intent.FLAG_GRANT_READ_URI_PERMISSION,
                        "Safe Subject",
                        "Safe Text Payload");
        String preText = result.second;
        Assert.assertFalse(preText.contains("MIXED_STREAM_FILE_SECRET"));
        Assert.assertFalse(preText.contains("mixed-valid.txt"));

        Intent receivedIntent = ThreadUtils.runOnUiThreadBlocking(result.first::getIntent);
        Assert.assertEquals(
                WEBAPK_PACKAGE,
                IntentUtils.safeGetStringExtra(
                        receivedIntent, WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME));
        Assert.assertFalse(receivedIntent.hasExtra(WebApkConstants.EXTRA_WEBAPK_LAUNCH_TIME));
        Assert.assertFalse(
                receivedIntent.hasExtra(WebApkConstants.EXTRA_SPLASH_PROVIDED_BY_WEBAPK));
        Assert.assertFalse(receivedIntent.hasExtra(WebappConstants.EXTRA_SOURCE));
        Assert.assertFalse(receivedIntent.hasExtra(Intent.EXTRA_STREAM));
        Assert.assertFalse(receivedIntent.hasExtra(WebappConstants.EXTRA_IS_ICON_TRUSTED));
        Assert.assertFalse(receivedIntent.hasExtra(WebappConstants.EXTRA_ICON));
        Assert.assertFalse(receivedIntent.hasExtra(WebappConstants.EXTRA_DISPLAY_MODE));
        Assert.assertNull(receivedIntent.getClipData());
        Assert.assertEquals(0, receivedIntent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION);
    }

    /**
     * Tests shortcut launch and verification fallback to showing the toolbar when navigating
     * outside scope.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    public void testShortcutLaunchAndOutOfScopeToolbarFallback() throws Exception {
        String shortcutUrl =
                WEBAPK_ORIGIN + "/chrome/test/data/banners/manifest_test_page.html?shortcut=1";

        // Use ACTION_VIEW rather than ACTION_MAIN: Android 13+ enforces <intent-filter> matching on
        // cross-app explicit intents, and H2OTransparentLauncherActivity only declares ACTION_VIEW
        // (while H2OOpaqueMainActivity's ACTION_MAIN filter has no <data> tag).
        // HostBrowserLauncherParams routes any non-share intent with a data URI identically.
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setComponent(new ComponentName(WEBAPK_PACKAGE, LAUNCHER_ACTIVITY));
        intent.setData(Uri.parse(shortcutUrl));
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        WebappPageStation webappPage =
                Triggers.startActivityTo(intent)
                        .withTimeout(STARTUP_TIMEOUT)
                        .reach(WebappPageStation.at(shortcutUrl).inNewWindow());
        WebappActivity lastActivity = webappPage.getActivity();
        Assert.assertEquals(ActivityType.WEB_APK, lastActivity.getActivityType());
        Assert.assertNotNull(lastActivity.getIntentDataProvider().getWebApkExtras());
        List<WebApkExtras.ShortcutItem> shortcutItems =
                lastActivity.getIntentDataProvider().getWebApkExtras().shortcutItems;
        Assert.assertNotNull(shortcutItems);
        Assert.assertEquals(1, shortcutItems.size());
        Assert.assertEquals(shortcutUrl, shortcutItems.get(0).launchUrl);
        Assert.assertFalse(TextUtils.isEmpty(shortcutItems.get(0).name));
        Assert.assertEquals(WEBAPK_ORIGIN + "/icon1.png", shortcutItems.get(0).iconUrl);
        Assert.assertEquals(shortcutUrl, lastActivity.getIntentDataProvider().getUrlToLoad());

        Tab tab = webappPage.getTab();
        WebappActivityTestRule.waitUntilSplashHides(lastActivity);

        waitForStandaloneDisplayMode(tab);

        CriteriaHelper.pollUiThread(
                () -> {
                    CurrentPageVerifier.VerificationState state =
                            lastActivity.getCurrentPageVerifier().getState();
                    Criteria.checkThat(state, Matchers.notNullValue());
                    Criteria.checkThat(state.status, Matchers.is(VerificationStatus.SUCCESS));
                },
                STARTUP_TIMEOUT,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);

        Assert.assertEquals(
                BrowserControlsState.HIDDEN,
                WebappActivityTestRule.getToolbarShowState(lastActivity));

        String outOfScopeUrl =
                mActivityTestRule
                        .getEmbeddedTestServerRule()
                        .getServer()
                        .getURL("/chrome/test/data/simple.html");
        mActivityTestRule.loadUrlInTab(outOfScopeUrl, PageTransition.LINK, tab);

        CriteriaHelper.pollUiThread(
                () -> {
                    CurrentPageVerifier.VerificationState state =
                            lastActivity.getCurrentPageVerifier().getState();
                    Criteria.checkThat(state, Matchers.notNullValue());
                    Criteria.checkThat(state.status, Matchers.is(VerificationStatus.FAILURE));
                },
                STARTUP_TIMEOUT,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);

        WebappActivityTestRule.assertToolbarShownMaybeHideable(lastActivity);
    }

    /**
     * Integration test for the WebAPK service loading logic. The WebAPK service loads its
     * implementation from a dex stored in Chrome's APK.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    @DisableIf.Device(DeviceFormFactor.TABLET_OR_DESKTOP) // crbug.com/362218524
    public void testWebApkServiceIntegration() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();

        // Launch WebAPK in order to cache host browser.
        Intent intent =
                new Intent(
                        Intent.ACTION_VIEW,
                        Uri.parse("https://pwa-directory.appspot.com/defaultresponse"));
        intent.setPackage("org.chromium.webapk.test");
        intent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        context.startActivity(intent);
        ChromeActivityTestRule.waitFor(WebappActivity.class);

        // Extract small icon id from WebAPK resources.
        Resources res =
                context.getPackageManager().getResourcesForApplication("org.chromium.webapk.test");
        final int expectedSmallIconId =
                res.getIdentifier("notification_badge", "drawable", "org.chromium.webapk.test");

        CallbackHelper callbackHelper = new CallbackHelper();
        WebApkServiceConnectionManager connectionManager =
                new WebApkServiceConnectionManager(
                        TaskTraits.UI_DEFAULT,
                        WebApkServiceClient.CATEGORY_WEBAPK_API,
                        /* action= */ null);
        connectionManager.connect(
                ApplicationProvider.getApplicationContext(),
                "org.chromium.webapk.test",
                new WebApkServiceConnectionManager.ConnectionCallback() {
                    @Override
                    public void onConnected(IBinder api) {
                        try {
                            int actualSmallIconId =
                                    IWebApkApi.Stub.asInterface(api).getSmallIconId();
                            assertEquals(expectedSmallIconId, actualSmallIconId);
                            callbackHelper.notifyCalled();
                        } catch (Exception e) {
                            throw new AssertionError(
                                    "WebApkService binder call threw exception", e);
                        }
                    }
                });

        callbackHelper.waitForNext();
    }

    /**
     * Test {@link AddToHomescreenCoordinator} subclass that automatically submits the install
     * dialog once manifest and icon data have been fetched and validated.
     */
    private static class TestAddToHomescreenCoordinator extends AddToHomescreenCoordinator {
        private String mTitle;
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
                private boolean mSubmitted;

                @Override
                protected void setTitle(String title) {
                    super.setTitle(title);
                    if (TextUtils.isEmpty(mTitle)) {
                        mTitle = title;
                    }
                }

                @Override
                protected void setCanSubmit(boolean canSubmit) {
                    super.setCanSubmit(canSubmit);
                    if (!canSubmit || mSubmitted) {
                        return;
                    }
                    mSubmitted = true;
                    if (getPropertyModelForTesting() != null) {
                        Assert.assertEquals(
                                mExpectedDialogType,
                                (int)
                                        getPropertyModelForTesting()
                                                .get(AddToHomescreenProperties.TYPE));
                    }
                    PostTask.postTask(
                            TaskTraits.UI_DEFAULT, () -> mDelegate.onAddToHomescreen(mTitle));
                }
            };
        }
    }

    /**
     * End-to-end integration test verifying that a WebAPK can be installed from a browser tab and
     * launched into a standalone {@link WebappActivity}, entering standalone display mode without
     * leaving the originating browser window with zero tabs.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    public void testInstallAndLaunchWebApk() throws Exception {
        TestWebServer webServer = startStubWebApkServer();
        try {
            // Matches the scope statically compiled into JavatestsWebApk.apk (see class Javadoc).
            String pageUrl = WEBAPK_ORIGIN + "/chrome/test/data/banners/manifest_test_page.html";

            Context context = ApplicationProvider.getApplicationContext();
            ChromeTabbedActivity tabbedActivity = launchChromeTabbedActivity(context);
            Tab tab = ThreadUtils.runOnUiThreadBlocking(tabbedActivity::getActivityTab);
            BasePageStation.loadUrlTo(tab, pageUrl).reach(WebPageStation.at(pageUrl).shownIn(tab));

            installWebApkAndWait(tabbedActivity, tab);

            WebappPageStation webappPage =
                    launchOrAwaitInstalledWebApk(
                            pageUrl, /* tabToReparent= */ null, /* reparentScope= */ null);

            waitForStandaloneDisplayMode(webappPage.getTab());

            int remainingTabCount =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> tabbedActivity.getTabModelSelector().getTotalTabCount());
            Assert.assertTrue(
                    "Originating browser window should not remain with zero tabs",
                    remainingTabCount > 0);
        } finally {
            webServer.shutdown();
        }
    }

    /**
     * Tests that reparenting a tab upon WebAPK installation prunes navigation history prior to the
     * WebAPK's scope and preserves the browser window's tab count.
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    public void testInstallReparentingPrunesPreScopeHistory() throws Exception {
        TestWebServer webServer = startStubWebApkServer();
        try {
            String outOfScopeUrl =
                    mActivityTestRule
                            .getEmbeddedTestServerRule()
                            .getServer()
                            .getURL("/chrome/test/data/simple.html");
            String inScopeUrl1 =
                    WEBAPK_ORIGIN + "/chrome/test/data/banners/manifest_no_service_worker.html";
            String inScopeUrl2 =
                    WEBAPK_ORIGIN + "/chrome/test/data/banners/manifest_test_page.html";

            Context context = ApplicationProvider.getApplicationContext();
            ChromeTabbedActivity tabbedActivity = launchChromeTabbedActivity(context);
            Tab tab = ThreadUtils.runOnUiThreadBlocking(tabbedActivity::getActivityTab);

            BasePageStation.loadUrlTo(tab, outOfScopeUrl)
                    .reach(WebPageStation.at(outOfScopeUrl).shownIn(tab))
                    .loadWebPageProgrammatically(inScopeUrl1)
                    .loadWebPageProgrammatically(inScopeUrl2);

            int originalTabId = ThreadUtils.runOnUiThreadBlocking(tab::getId);

            Assert.assertTrue(
                    "Tab should be able to go back prior to install",
                    ThreadUtils.runOnUiThreadBlocking(tab::canGoBack));

            JavaScriptUtils.executeJavaScriptAndWaitForResult(
                    tab.getWebContents(), "window.__reparentMarker = 'alive'");

            installWebApkAndWait(tabbedActivity, tab);

            WebappPageStation webappPage =
                    launchOrAwaitInstalledWebApk(
                            inScopeUrl2, tab, WEBAPK_ORIGIN + "/chrome/test/data/banners/");
            Tab webappTab = webappPage.getTab();

            String reparentMarker =
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            webappTab.getWebContents(), "window.__reparentMarker");
            Assert.assertEquals(
                    "Live DOM should be preserved without reload on reparenting",
                    "\"alive\"",
                    reparentMarker);

            Assert.assertEquals(
                    "Original tab should be reparented into WebappActivity",
                    originalTabId,
                    (int) ThreadUtils.runOnUiThreadBlocking(webappTab::getId));

            int remainingTabCount =
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> tabbedActivity.getTabModelSelector().getTotalTabCount());
            Assert.assertTrue(
                    "Originating browser window should not remain with zero tabs",
                    remainingTabCount > 0);
            int activeBrowserTabId =
                    ThreadUtils.runOnUiThreadBlocking(
                            () ->
                                    tabbedActivity.getActivityTab() != null
                                            ? tabbedActivity.getActivityTab().getId()
                                            : Tab.INVALID_TAB_ID);
            Assert.assertNotEquals(
                    "Originating browser window active tab should not be the reparented tab",
                    originalTabId,
                    activeBrowserTabId);

            Assert.assertTrue(
                    "In-scope history should be preserved in reparented WebAPK tab",
                    ThreadUtils.runOnUiThreadBlocking(webappTab::canGoBack));

            ThreadUtils.runOnUiThreadBlocking(webappTab::goBack);
            CriteriaHelper.pollUiThread(
                    () -> {
                        Criteria.checkThat(
                                ChromeTabUtils.getUrlStringOnUiThread(webappTab),
                                Matchers.is(inScopeUrl1));
                    },
                    STARTUP_TIMEOUT,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);

            Assert.assertFalse(
                    "Pre-scope history should be pruned in reparented WebAPK tab",
                    ThreadUtils.runOnUiThreadBlocking(webappTab::canGoBack));
        } finally {
            webServer.shutdown();
        }
    }

    /**
     * End-to-end test covering the bound-WebAPK happy path across UIDs: starting
     * H2OTransparentLauncherActivity (shell 203+) for a Home-backgrounded SameTaskWebApkActivity
     * succeeds without falling back and returns the existing activity to RESUMED without finishing.
     * Note that FLAG_ACTIVITY_NEW_TASK alone already resurfaces a Home-backgrounded task even if
     * bringExistingTaskToFront() is skipped, and JavatestsWebApk binds to org.chromium.chrome.tests
     * (see LaunchTest and crbug.com/512117951 for occluded-task, unbound, and unauthorized-caller
     * behavior).
     */
    @Test
    @LargeTest
    @Feature({"Webapps"})
    @Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO) // See crbug.com/393561248
    public void testBringToFrontRestoresBackgroundedWebApk() throws Exception {
        String pageUrl = WEBAPK_ORIGIN + "/chrome/test/data/banners/manifest_test_page.html";
        Intent launchIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(pageUrl));
        launchIntent.setComponent(new ComponentName(WEBAPK_PACKAGE, LAUNCHER_ACTIVITY));
        launchIntent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);

        WebappPageStation webappPage =
                Triggers.startActivityTo(launchIntent)
                        .withTimeout(STARTUP_TIMEOUT)
                        .reach(WebappPageStation.at(pageUrl).inNewWindow());
        WebappActivity webApkActivity = webappPage.getActivity();
        Assert.assertTrue(
                "WebAPK should launch in SameTaskWebApkActivity",
                webApkActivity instanceof SameTaskWebApkActivity);
        WebApkExtras webApkExtras = webApkActivity.getIntentDataProvider().getWebApkExtras();
        Assert.assertNotNull(webApkExtras);
        Assert.assertTrue(webApkExtras.isSplashProvidedByWebApk);
        Assert.assertTrue(webApkExtras.shellApkVersion >= 203);
        WebappActivityTestRule.waitUntilSplashHides(webApkActivity);

        ChromeApplicationTestUtils.fireHomeScreenIntent(
                ApplicationProvider.getApplicationContext());
        ApplicationTestUtils.waitForActivityState(webApkActivity, Stage.STOPPED);

        boolean started =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                CustomTabDelegateFactory.tryBringingWebApkToForegroundForTesting(
                                        webApkActivity.getWebContentsDelegate()));
        Assert.assertTrue(
                "Expected H2OTransparentLauncherActivity launch to succeed without fallback",
                started);

        ApplicationTestUtils.waitForActivityState(webApkActivity, Stage.RESUMED);
        Assert.assertFalse(webApkActivity.isFinishing());
    }
}
