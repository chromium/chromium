// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.Process;
import android.util.Pair;
import android.view.View;
import android.widget.TextView;

import androidx.browser.customtabs.CustomTabsService;
import androidx.browser.trusted.LaunchHandlerClientMode;
import androidx.browser.trusted.sharing.ShareData;
import androidx.browser.trusted.sharing.ShareTarget;
import androidx.core.content.FileProvider;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.LargeTest;

import org.hamcrest.Matchers;
import org.json.JSONObject;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.ImportantFormFactors;
import org.chromium.base.test.util.Restriction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.browserservices.ui.controller.CurrentPageVerifier.VerificationState;
import org.chromium.chrome.browser.browserservices.ui.controller.CurrentPageVerifier.VerificationStatus;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifier;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.TranslucentCustomTabActivity;
import org.chromium.chrome.browser.customtabs.content.WebAppLaunchHandler;
import org.chromium.chrome.browser.customtabs.content.WebAppLaunchHandlerHistogram;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.test.MockCertVerifierRuleAndroid;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.components.security_state.ConnectionSecurityLevel;
import org.chromium.components.security_state.SecurityStateModel;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.test.RenderFrameHostTestExt;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.twa.test.TwaTestContracts;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.url.GURL;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.Consumer;

/**
 * Cross-UID security and sandbox boundary integration tests for Trusted Web Activities covering
 * unexported CustomTabActivity launches, spoofed verified-data tokens, internal FileProvider and
 * {@code file://} URI rejection, unverified origins, opaque {@code data:} and cross-origin {@code
 * blob:} navigations, CSP {@code sandbox} opaque origins, out-of-scope HTTP redirects, and
 * out-of-scope {@code target="_blank"} navigations across three distinct Android apps/UIDs:
 *
 * <ul>
 *   <li>Chrome ({@code org.chromium.chrome.tests}, instrumentation target under test)
 *   <li>The TWA client app ({@code org.chromium.twa.test}, {@code JavatestsTwa.apk})
 *   <li>A third-party app ({@code org.chromium.twa.thirdparty}, {@code JavatestsTwaThirdParty.apk})
 * </ul>
 */
@NullMarked
@RunWith(ChromeJUnit4ClassRunner.class)
@CommandLineFlags.Add({
    ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE,
    ChromeSwitches.DISABLE_STARTUP_PROMOS,
    ContentSwitches.FORCE_ONLINE_CONNECTION_STATE_FOR_INDICATOR,
    ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1",
    "enable-features=ShareTargetWaitForServiceWorker:timeout/50ms"
})
@Batch(Batch.PER_CLASS)
@ImportantFormFactors(DeviceFormFactor.DESKTOP)
public class TwaCujSecurityIntegrationTest {
    private static final String HOST_UNVERIFIED = "unverified.example.org";

    // Matches android.os.UserHandle.PER_USER_RANGE / WebAppLaunchHandler.PER_USER_RANGE.
    private static final int PER_USER_RANGE = 100000;

    // TwaSessionClient maps each arbitrary unique per-test integer ID to a CustomTabsSession
    // token.
    private static final int FILE_URI_SESSION_ID = 44;
    private static final int UNVERIFIED_ORIGIN_SESSION_ID = 45;
    private static final int INTERNAL_FH_SESSION_ID = 46;
    private static final int INTERNAL_SHARE_SESSION_ID = 47;
    private static final int DATA_NAV_SESSION_ID = 48;
    private static final int BLOB_NAV_SESSION_ID = 49;

    private static final String LAUNCH_CONSUMER_HTML =
            TwaCujTestRule.buildLaunchQueueHtml(
                    "security-target",
                    "window.__inspectReadOnlyFile = async function() {  if (!window.__files.length)"
                        + " { window.__opResult = {count: 0}; return; }  const handle ="
                        + " window.__files[0];  const text = await (await handle.getFile()).text();"
                        + "  const rwPerm = await handle.queryPermission({mode: 'readwrite'});  let"
                        + " writeStatus = 'NOT_ATTEMPTED';  try {    const writable = await"
                        + " handle.createWritable();    await writable.write('spoof-overwrite');   "
                        + " await writable.close();    writeStatus = 'WRITABLE';  } catch (e) {   "
                        + " writeStatus = 'DENIED:' + e.name;  }  window.__opResult = {    count:"
                        + " window.__files.length,    text: text,    rwPerm: rwPerm,   "
                        + " writeStatus: writeStatus  };};");

    private final TwaCujTestRule mTwaRule = new TwaCujTestRule();

    @Rule
    public final RuleChain mRuleChain =
            RuleChain.outerRule(new MockCertVerifierRuleAndroid(0 /* net::OK */)).around(mTwaRule);

    @Before
    public void setUp() {
        ThreadUtils.runOnUiThreadBlocking(WebAppLaunchHandler::clearVerifiedDataForTesting);
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(WebAppLaunchHandler::clearVerifiedDataForTesting);
    }

    @Test
    @LargeTest
    public void testDirectUnexportedCustomTabBlocked() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();

        // Cross-UID manifest-export regression guard: both CustomTabActivity and
        // TranslucentCustomTabActivity are guarded via ActivityInfo.exported == false, and
        // CustomTabActivity is additionally probed via a live cross-UID launch matching its
        // inherited supports_vr filter action so Android 13+ reaches the exported="false" check
        // and throws SecurityException.
        assertEquals(TwaTestContracts.CHROME_TESTS_PACKAGE, context.getPackageName());
        assertEquals(TwaTestContracts.CUSTOM_TAB_ACTIVITY, CustomTabActivity.class.getName());
        ActivityInfo customTabInfo =
                context.getPackageManager()
                        .getActivityInfo(new ComponentName(context, CustomTabActivity.class), 0);
        assertFalse("CustomTabActivity must remain unexported", customTabInfo.exported);
        ActivityInfo translucentInfo =
                context.getPackageManager()
                        .getActivityInfo(
                                new ComponentName(context, TranslucentCustomTabActivity.class), 0);
        assertFalse(
                "TranslucentCustomTabActivity must remain unexported", translucentInfo.exported);

        Intent directCctTest = TwaCujTestRule.createTwaLaunchIntent("https://example.com", 40);
        directCctTest.putExtra(TwaTestContracts.EXTRA_TEST_DIRECT_UNEXPORTED_CCT, true);
        TwaCujTestRule.launchCrossUidIntent(directCctTest);
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    Bundle state =
                            TwaCujTestRule.callTwaControl(TwaTestContracts.METHOD_GET_STATE, null);
                    Criteria.checkThat(state, Matchers.notNullValue());
                    if (state != null) {
                        Criteria.checkThat(
                                state.getBoolean(
                                        TwaTestContracts.KEY_LAST_DIRECT_CCT_SECURITY_EXCEPTION),
                                Matchers.is(true));
                    }
                },
                TwaCujTestRule.TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    @Test
    @LargeTest
    public void testSpoofedVerifiedFileColdAndWarmAndWarmShareStripped() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String spoofFileUrl =
                webServer.setHtmlResponse("/security.html?attack=spoof_file", LAUNCH_CONSUMER_HTML);
        String warmTwaSpoofUrl = webServer.getResponseUrl("/security.html?attack=warm_twa_spoof");
        String warmSpoofShareActionUrl =
                webServer.setHtmlResponse(
                        "/warm-spoof-share-target",
                        "<!doctype html><html><body>warm-spoof-share-received</body></html>");
        String spoofBootstrapUrl =
                webServer.setHtmlResponse(
                        "/spoof-bootstrap.html",
                        "<!doctype html><html><body>spoof-bootstrap</body></html>");

        Uri spoofUidCUri =
                stageThirdPartyFileForChromeOnly(context, "spoof_uidc.txt", "spoof-uidc-secret");

        // TwaSessionClient maps each arbitrary test integer ID to a CustomTabsSession token, so
        // reusing sessionId across the cold and warm launches routes warm intents to
        // spoofFileActivity's active session handler.
        final int sessionId = 41;
        CustomTabActivity spoofFileActivity = null;
        try {
            // Cold launch: genuinely stashed single-use in-process
            // WebAppLaunchHandler.EXTRA_VERIFIED_FILE_HANDLING_DATA_TOKEN carrying a third-party
            // app ContentProvider URI that Chrome already holds OS read permission for. Because
            // EXTRA_FILE_URIS is omitted (so the outgoing intent has no raw
            // EXTRA_FILE_HANDLING_DATA), both WebAppLaunchHandler.stripVerifiedDataTokens() (in
            // LaunchIntentDispatcher) and WebAppLaunchHandler.copyFilePermissions() remove the
            // spoofed token, so this leg fails only if both strips are removed.
            SpoofedToken spoofFileToken =
                    createSpoofedFileHandlingTokenExtras(
                            Collections.singletonList(spoofUidCUri), null);

            Intent spoofFileLaunch = TwaCujTestRule.createTwaLaunchIntent(spoofFileUrl, sessionId);
            spoofFileLaunch.putExtra(
                    TwaTestContracts.EXTRA_RAW_EXTRAS_TO_INJECT, spoofFileToken.mExtras);

            spoofFileActivity =
                    TwaCujTestRule.launchIntentAndWaitForActivity(
                            spoofFileLaunch, Collections.emptySet(), "attack=spoof_file");
            TwaCujTestRule.waitForVerifiedTwa(spoofFileActivity);
            WebContents spoofFileWc = TwaCujTestRule.requireWebContents(spoofFileActivity);
            TwaCujTestRule.waitForLaunchConsumerReady(spoofFileWc);
            assertEquals(
                    "1",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            spoofFileWc, "window.__consumerCalls"));
            assertEquals(
                    "0",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            spoofFileWc, "window.__files.length"));
            assertFileTokenUnconsumed(spoofFileToken, "cold launch");

            // Warm TWA FOCUS_EXISTING intent reusing sessionId routes through
            // SessionDataHolder.getHandlerForIntent -> WebAppLaunchHandler.handleNewIntent; on the
            // forwarded warm path, both WebAppLaunchHandler.stripVerifiedDataTokens() and
            // WebAppLaunchHandler.copyFilePermissions() remove
            // WebAppLaunchHandler.EXTRA_VERIFIED_FILE_HANDLING_DATA_TOKEN (including its stashed
            // canWrite flags) without navigating away from the verified page, so this leg fails
            // only if both strips are removed.
            SpoofedToken warmTwaSpoofToken =
                    createSpoofedFileHandlingTokenExtras(
                            Collections.singletonList(spoofUidCUri), new boolean[] {true});

            Intent warmTwaSpoofLaunch =
                    TwaCujTestRule.createTwaLaunchIntent(warmTwaSpoofUrl, sessionId);
            warmTwaSpoofLaunch.putExtra(
                    TwaTestContracts.EXTRA_CLIENT_MODE, LaunchHandlerClientMode.FOCUS_EXISTING);
            warmTwaSpoofLaunch.putExtra(
                    TwaTestContracts.EXTRA_RAW_EXTRAS_TO_INJECT, warmTwaSpoofToken.mExtras);
            TwaCujTestRule.launchCrossUidIntent(warmTwaSpoofLaunch);

            TwaCujTestRule.waitForJsResult(spoofFileWc, "window.__consumerCalls", "2");
            assertEquals(
                    "0",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            spoofFileWc, "window.__files.length"));
            assertFileTokenUnconsumed(warmTwaSpoofToken, "warm FOCUS_EXISTING");

            // Warm session-reuse intent with TWA launch extra removed routes via
            // SessionDataHolder.getActiveHandlerForIntent(mIntent) ->
            // handler.handleIntent(mIntent), bypassing copyShareDataPermissions().
            // TwaSharingController runs before DefaultCustomTabIntentHandlingStrategy without
            // checking isTrustedWebActivity() and calls WebAppLaunchHandler.filterShareData
            // directly; this leg is the only E2E check that fails if
            // WebAppLaunchHandler.stripVerifiedDataTokens() alone is removed.
            Uri ungrantedWarmShareUri =
                    TwaCujTestRule.buildThirdPartyUri("ungranted_warm_share.txt");
            SpoofedToken warmSpoofShareToken =
                    createSpoofedShareTokenExtras(
                            new ShareData(
                                    "WarmSpoofTitle",
                                    "WarmSpoofMarkerText",
                                    new ArrayList<>(Collections.singletonList(spoofUidCUri))));
            Intent warmSpoofShareLaunch =
                    buildSpoofedShareLaunchIntent(
                            spoofBootstrapUrl,
                            sessionId,
                            warmSpoofShareActionUrl,
                            "WarmSpoofTitle",
                            "WarmSpoofMarkerText",
                            ungrantedWarmShareUri,
                            warmSpoofShareToken);
            warmSpoofShareLaunch.putExtra(TwaTestContracts.EXTRA_REMOVE_TWA_LAUNCH_EXTRA, true);
            TwaCujTestRule.launchCrossUidIntent(warmSpoofShareLaunch);

            assertSharePostDidNotLeakFile(
                    "/warm-spoof-share-target",
                    "WarmSpoofMarkerText",
                    "spoof-uidc-secret",
                    "spoof_uidc.txt");
            assertShareTokenUnconsumed(warmSpoofShareToken, "warm session-reuse");

            final CustomTabActivity activeSpoofActivity = spoofFileActivity;
            CriteriaHelper.pollUiThread(
                    () -> {
                        for (Activity running : ApplicationStatus.getRunningActivities()) {
                            if (running instanceof CustomTabActivity
                                    && ApplicationStatus.getStateForActivity(running)
                                            != ActivityState.DESTROYED) {
                                // Fail fast on cold fallback (AssertionError is not retried by
                                // pollUiThread).
                                assertSame(
                                        "Warm share must reuse spoofFileActivity via"
                                                + " getActiveHandlerForIntent()",
                                        activeSpoofActivity,
                                        running);
                            }
                        }
                        Tab tab = activeSpoofActivity.getActivityTab();
                        Criteria.checkThat(
                                tab != null ? tab.getUrl().getSpec() : null,
                                Matchers.is(warmSpoofShareActionUrl));
                    },
                    TwaCujTestRule.TIMEOUT_MS,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        } finally {
            if (spoofFileActivity != null) {
                ApplicationTestUtils.finishActivity(spoofFileActivity);
            }
            mTwaRule.revokeThirdPartyChromeGrantsAndVerify(context, spoofUidCUri);
        }
    }

    @Test
    @LargeTest
    public void testSpoofedFileCanWriteStripped() throws Exception {
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String spoofWriteUrl =
                webServer.setHtmlResponse(
                        "/security.html?attack=spoof_write", LAUNCH_CONSUMER_HTML);

        // In addition to stripVerifiedDataTokens() and copyFilePermissions() removing the injected
        // token, because raw file-handling data (EXTRA_FILE_URIS -> EXTRA_FILE_HANDLING_DATA) is
        // present, copyFilePermissions() writes a freshly recomputed token (canWrite = {false})
        // over the same EXTRA_VERIFIED_FILE_HANDLING_DATA_TOKEN key—so this test passes even
        // without explicit stripping because Chrome overwrites the injected token.
        Uri roSpoofUri = TwaCujTestRule.buildThirdPartyUri("ro_spoof.txt");
        ArrayList<Uri> roSpoofList = new ArrayList<>(Collections.singletonList(roSpoofUri));
        SpoofedToken spoofCanWriteToken =
                createSpoofedFileHandlingTokenExtras(roSpoofList, new boolean[] {true});

        Bundle forwardExtrasRoSpoof = new Bundle();
        forwardExtrasRoSpoof.putString(TwaTestContracts.EXTRA_LAUNCH_URL, spoofWriteUrl);
        forwardExtrasRoSpoof.putInt(TwaTestContracts.EXTRA_SESSION_ID, 42);
        forwardExtrasRoSpoof.putParcelableArrayList(TwaTestContracts.EXTRA_FILE_URIS, roSpoofList);
        forwardExtrasRoSpoof.putInt(
                TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS,
                Intent.FLAG_GRANT_READ_URI_PERMISSION);
        forwardExtrasRoSpoof.putBundle(
                TwaTestContracts.EXTRA_RAW_EXTRAS_TO_INJECT, spoofCanWriteToken.mExtras);

        Intent tpRoSpoofIntent =
                TwaCujTestRule.createThirdPartyForwardIntent(
                        Intent.ACTION_VIEW,
                        Collections.singletonList("ro_spoof.txt"),
                        Collections.singletonList("readonly-payload"),
                        roSpoofList,
                        forwardExtrasRoSpoof,
                        /* resetFiles= */ true,
                        /* omitGrant= */ false,
                        /* grantWrite= */ false);
        CustomTabActivity spoofWriteActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        tpRoSpoofIntent, Collections.emptySet(), "attack=spoof_write");
        try {
            TwaCujTestRule.waitForVerifiedTwa(spoofWriteActivity);
            WebContents spoofWriteWc = TwaCujTestRule.requireWebContents(spoofWriteActivity);
            TwaCujTestRule.waitForLaunchConsumerReady(spoofWriteWc);
            JSONObject roSpoofObj =
                    TwaCujTestRule.runAsyncJsOp(spoofWriteWc, "window.__inspectReadOnlyFile();");
            assertEquals(1, roSpoofObj.getInt("count"));
            assertEquals("readonly-payload", roSpoofObj.getString("text"));
            assertNotEquals("granted", roSpoofObj.getString("rwPerm"));
            assertTrue(
                    "Expected write denial, got " + roSpoofObj,
                    roSpoofObj.getString("writeStatus").startsWith("DENIED:"));
            assertFileTokenUnconsumed(spoofCanWriteToken, "canWrite stripped");
        } finally {
            ApplicationTestUtils.finishActivity(spoofWriteActivity);
        }
    }

    @Test
    @LargeTest
    public void testSpoofedVerifiedShareDataStripped() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String spoofBootstrapUrl =
                webServer.setHtmlResponse(
                        "/spoof-bootstrap.html",
                        "<!doctype html><html><body>spoof-bootstrap</body></html>");
        String spoofShareActionUrl =
                webServer.setHtmlResponse(
                        "/spoof-share-target",
                        "<!doctype html><html><body>spoof-share-received</body></html>");

        Uri spoofUidCUri =
                stageThirdPartyFileForChromeOnly(context, "spoof_uidc.txt", "spoof-uidc-secret");

        // In addition to stripVerifiedDataTokens() and copyShareDataPermissions() removing the
        // injected token, because raw share data is present, copyShareDataPermissions() writes a
        // freshly recomputed token (with the ungranted URI filtered out) over the same
        // EXTRA_VERIFIED_SHARE_DATA_TOKEN key—so this test passes even without explicit stripping
        // because Chrome overwrites the injected token.
        Uri ungrantedColdShareUri = TwaCujTestRule.buildThirdPartyUri("ungranted_cold_share.txt");
        SpoofedToken spoofShareToken =
                createSpoofedShareTokenExtras(
                        new ShareData(
                                "SpoofTitle",
                                "SpoofMarkerText",
                                new ArrayList<>(Collections.singletonList(spoofUidCUri))));
        Intent spoofShareLaunch =
                buildSpoofedShareLaunchIntent(
                        spoofBootstrapUrl,
                        43,
                        spoofShareActionUrl,
                        "SpoofTitle",
                        "SpoofMarkerText",
                        ungrantedColdShareUri,
                        spoofShareToken);

        CustomTabActivity spoofShareActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        spoofShareLaunch, Collections.emptySet(), TwaCujTestRule.HOST_EXAMPLE);
        try {
            TwaCujTestRule.waitForVerifiedTwa(spoofShareActivity);
            assertSharePostDidNotLeakFile(
                    "/spoof-share-target",
                    "SpoofMarkerText",
                    "spoof-uidc-secret",
                    "spoof_uidc.txt");
            assertShareTokenUnconsumed(spoofShareToken, "cold share launch");
        } finally {
            ApplicationTestUtils.finishActivity(spoofShareActivity);
            mTwaRule.revokeThirdPartyChromeGrantsAndVerify(context, spoofUidCUri);
        }
    }

    @Test
    @LargeTest
    public void testInternalFileProviderAndUserinfoBlocked() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String internalFhUrl =
                webServer.setHtmlResponse(
                        "/security.html?attack=internal_provider", LAUNCH_CONSUMER_HTML);
        String internalBootstrapUrl =
                webServer.setHtmlResponse(
                        "/internal-share-bootstrap.html",
                        "<!doctype html><html><body>internal-bootstrap</body></html>");
        String internalShareActionUrl =
                webServer.setHtmlResponse(
                        "/internal-share-target",
                        "<!doctype html><html><body>internal-share-received</body></html>");

        File netExportDir = new File(context.getCacheDir(), "net-export");
        if (!netExportDir.exists()) {
            assertTrue(netExportDir.mkdirs());
        }
        File internalFile = new File(netExportDir, "internal_secret.txt");
        @Nullable Uri internalProviderUri = null;
        boolean grantedPermission = false;
        try {
            try (FileOutputStream out = new FileOutputStream(internalFile, false)) {
                out.write("chrome-internal-secret".getBytes(StandardCharsets.UTF_8));
            }
            internalProviderUri =
                    FileProvider.getUriForFile(
                            context, context.getPackageName() + ".FileProvider", internalFile);
            Uri userQualifiedInternalUri =
                    Uri.parse(
                            "content://"
                                    + (Process.myUid() / PER_USER_RANGE)
                                    + "@"
                                    + context.getPackageName()
                                    + ".FileProvider"
                                    + internalProviderUri.getEncodedPath());

            // Even when Chrome temporarily grants the TWA client app OS read access to Chrome's
            // internal FileProvider, both the bare URI and its numeric userinfo authority variant
            // must be blocked in File Handling and POST Share Target.
            context.grantUriPermission(
                    TwaTestContracts.TWA_PACKAGE,
                    internalProviderUri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION);
            grantedPermission = true;

            // Positive preconditions: prove both URIs are readable, report text/plain MIME type
            // (so WebApkShareTargetUtil would not silently skip them), and are granted to
            // TWA_PACKAGE's UID.
            int twaUid =
                    context.getPackageManager()
                            .getPackageUid(TwaTestContracts.TWA_PACKAGE, /* flags= */ 0);
            for (Uri internalUri : Arrays.asList(internalProviderUri, userQualifiedInternalUri)) {
                assertEquals(
                        "chrome-internal-secret",
                        TwaCujTestRule.readUriContent(context, internalUri));
                assertEquals("text/plain", context.getContentResolver().getType(internalUri));
                assertEquals(
                        PackageManager.PERMISSION_GRANTED,
                        context.checkUriPermission(
                                internalUri,
                                /* pid= */ -1,
                                twaUid,
                                Intent.FLAG_GRANT_READ_URI_PERMISSION));
            }

            ArrayList<Uri> internalUris =
                    new ArrayList<>(Arrays.asList(internalProviderUri, userQualifiedInternalUri));
            Uri controlUri = TwaCujTestRule.buildThirdPartyUri("internal_fh_control.txt");
            ArrayList<Uri> fhUris =
                    new ArrayList<>(
                            Arrays.asList(
                                    controlUri, internalProviderUri, userQualifiedInternalUri));
            Bundle fhForwardExtras = new Bundle();
            fhForwardExtras.putString(TwaTestContracts.EXTRA_LAUNCH_URL, internalFhUrl);
            fhForwardExtras.putInt(TwaTestContracts.EXTRA_SESSION_ID, INTERNAL_FH_SESSION_ID);
            fhForwardExtras.putParcelableArrayList(TwaTestContracts.EXTRA_FILE_URIS, fhUris);
            fhForwardExtras.putInt(
                    TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION);

            // Combine an authorized third-party control file with Chrome's internal FileProvider
            // URIs so the File Handling leg proves EXTRA_FILE_HANDLING_DATA reached
            // WebAppLaunchHandler and delivered the authorized file while dropping both internal
            // URIs.
            Intent internalFhLaunch =
                    TwaCujTestRule.createThirdPartyForwardIntent(
                            Intent.ACTION_VIEW,
                            Collections.singletonList("internal_fh_control.txt"),
                            Collections.singletonList("internal-fh-control-content"),
                            Collections.singletonList(controlUri),
                            fhForwardExtras,
                            /* resetFiles= */ true,
                            /* omitGrant= */ false,
                            /* grantWrite= */ false);

            CustomTabActivity internalFhActivity =
                    TwaCujTestRule.launchIntentAndWaitForActivity(
                            internalFhLaunch, Collections.emptySet(), "attack=internal_provider");
            try {
                TwaCujTestRule.waitForVerifiedTwa(internalFhActivity);
                WebContents internalFhWc = TwaCujTestRule.requireWebContents(internalFhActivity);
                TwaCujTestRule.waitForLaunchConsumerReady(internalFhWc);
                JSONObject fileResult =
                        TwaCujTestRule.runAsyncJsOp(
                                internalFhWc, "window.__inspectReadOnlyFile();");
                assertEquals(1, fileResult.getInt("count"));
                assertEquals("internal-fh-control-content", fileResult.getString("text"));
            } finally {
                ApplicationTestUtils.finishActivity(internalFhActivity);
            }

            ShareTarget internalShareTarget =
                    TwaCujTestRule.buildMultipartPostShareTarget(internalShareActionUrl, "file");
            ShareData internalShareData =
                    new ShareData("InternalTitle", "InternalMarkerText", internalUris);

            Intent internalShareLaunch =
                    TwaCujTestRule.createTwaLaunchIntent(
                            internalBootstrapUrl, INTERNAL_SHARE_SESSION_ID);
            internalShareLaunch.putExtra(
                    TwaTestContracts.EXTRA_SHARE_TARGET_BUNDLE, internalShareTarget.toBundle());
            internalShareLaunch.putExtra(
                    TwaTestContracts.EXTRA_SHARE_DATA_BUNDLE, internalShareData.toBundle());

            CustomTabActivity internalShareActivity =
                    TwaCujTestRule.launchIntentAndWaitForActivity(
                            internalShareLaunch,
                            Collections.emptySet(),
                            TwaCujTestRule.HOST_EXAMPLE);
            try {
                TwaCujTestRule.waitForVerifiedTwa(internalShareActivity);
                assertSharePostDidNotLeakFile(
                        "/internal-share-target",
                        "InternalMarkerText",
                        "chrome-internal-secret",
                        "internal_secret.txt");
            } finally {
                ApplicationTestUtils.finishActivity(internalShareActivity);
            }
        } finally {
            if (grantedPermission && internalProviderUri != null) {
                context.revokeUriPermission(
                        TwaTestContracts.TWA_PACKAGE,
                        internalProviderUri,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION);
            }
            internalFile.delete();
        }
    }

    @Test
    @LargeTest
    public void testFileUriRejected() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String fileUriAttackUrl =
                webServer.setHtmlResponse("/security.html?attack=fileuri", LAUNCH_CONSUMER_HTML);

        File privateFile = new File(context.getFilesDir(), "private_posix_secret.txt");
        try {
            try (FileOutputStream out = new FileOutputStream(privateFile, false)) {
                out.write("posix-file-secret".getBytes(StandardCharsets.UTF_8));
            }
            Uri privateFileUri = Uri.fromFile(privateFile);
            Uri schemelessPosixUri = Uri.parse(privateFile.getAbsolutePath());
            Uri controlUri = TwaCujTestRule.buildThirdPartyUri("fileuri_control.txt");
            ArrayList<Uri> controlList = new ArrayList<>(Collections.singletonList(controlUri));

            // Combine an authorized third-party content:// URI with both a file:// URI and a
            // schemeless absolute POSIX path (/data/...) targeting Chrome's private files
            // directory. Native web_app_launch_handler.cc constructs base::FilePath directly from
            // Uri.toString() (bypassing FSA read checks via SensitiveEntryReadCheck::kSkip), so
            // the schemeless POSIX path is the form that would actually open Chrome's private
            // file if isValidLaunchUri() regressed. The positive control proves
            // EXTRA_FILE_HANDLING_DATA reached WebAppLaunchHandler and delivered the authorized
            // file while dropping both non-content URIs. Pass the raw URI strings to the TWA
            // client app so Chrome avoids triggering StrictMode VmPolicy when constructing the
            // test launch intent.
            Bundle forwardExtras = new Bundle();
            forwardExtras.putString(TwaTestContracts.EXTRA_LAUNCH_URL, fileUriAttackUrl);
            forwardExtras.putInt(TwaTestContracts.EXTRA_SESSION_ID, FILE_URI_SESSION_ID);
            forwardExtras.putParcelableArrayList(TwaTestContracts.EXTRA_FILE_URIS, controlList);
            forwardExtras.putInt(
                    TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION);
            forwardExtras.putStringArrayList(
                    TwaTestContracts.EXTRA_NEGATIVE_FILE_URI_STRINGS,
                    new ArrayList<>(
                            Arrays.asList(
                                    privateFileUri.toString(), schemelessPosixUri.toString())));

            Intent fileUriLaunch =
                    TwaCujTestRule.createThirdPartyForwardIntent(
                            Intent.ACTION_VIEW,
                            Collections.singletonList("fileuri_control.txt"),
                            Collections.singletonList("fileuri-control-content"),
                            controlList,
                            forwardExtras,
                            /* resetFiles= */ true,
                            /* omitGrant= */ false,
                            /* grantWrite= */ false);

            CustomTabActivity fileUriActivity =
                    TwaCujTestRule.launchIntentAndWaitForActivity(
                            fileUriLaunch, Collections.emptySet(), "attack=fileuri");
            try {
                TwaCujTestRule.waitForVerifiedTwa(fileUriActivity);
                WebContents fileUriWc = TwaCujTestRule.requireWebContents(fileUriActivity);
                TwaCujTestRule.waitForLaunchConsumerReady(fileUriWc);
                JSONObject fileResult =
                        TwaCujTestRule.runAsyncJsOp(fileUriWc, "window.__inspectReadOnlyFile();");
                assertEquals(1, fileResult.getInt("count"));
                assertEquals("fileuri-control-content", fileResult.getString("text"));
            } finally {
                ApplicationTestUtils.finishActivity(fileUriActivity);
            }
        } finally {
            privateFile.delete();
        }
    }

    @Test
    @LargeTest
    public void testUnverifiedOriginAndOpaqueDataNavigationExitTwa() throws Exception {
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String targetUrl =
                webServer.setHtmlResponse(
                        "/security.html",
                        "<!doctype html><html><body>security-target</body></html>");
        String unverifiedBaseUrl =
                webServer.setHtmlResponse(
                        "/unverified.html", "<!doctype html><html><body>unverified</body></html>");

        // Launch to unverified origin without assetlinks.json fails verification and displays the
        // Custom Tab toolbar.
        String unverifiedUrl = TwaCujTestRule.urlWithHost(unverifiedBaseUrl, HOST_UNVERIFIED);
        Intent unverifiedLaunch =
                TwaCujTestRule.createTwaLaunchIntent(unverifiedUrl, UNVERIFIED_ORIGIN_SESSION_ID);
        CustomTabActivity unverifiedActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        unverifiedLaunch, Collections.emptySet(), "/unverified.html");
        try {
            TrustedWebActivityTestUtil.waitForCurrentPageVerifierToFinish(unverifiedActivity);
            assertEquals(
                    Integer.valueOf(VerificationStatus.FAILURE),
                    TwaCujTestRule.getVerificationStatus(unverifiedActivity));
            TwaCujTestRule.assertToolbarVisibility(unverifiedActivity, View.VISIBLE);
            assertFalse(ThreadUtils.runOnUiThreadBlocking(unverifiedActivity::isInTwaMode));
        } finally {
            ApplicationTestUtils.finishActivity(unverifiedActivity);
        }

        // Top-level navigation from a verified standalone TWA to an opaque data: URL must fail
        // verification and reveal the Custom Tab toolbar.
        CustomTabActivity dataNavActivity =
                TwaCujTestRule.launchVerifiedTwa(targetUrl, DATA_NAV_SESSION_ID);
        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        Tab tab = dataNavActivity.getActivityTab();
                        assertNotNull(tab);
                        tab.loadUrl(new LoadUrlParams("data:text/html,<h1>OpaqueData</h1>"));
                    });

            TwaCujTestRule.waitForUrlContains(dataNavActivity, "data:text/html");
            TwaCujTestRule.assertExitedTwaMode(dataNavActivity);
            assertFalse(ThreadUtils.runOnUiThreadBlocking(dataNavActivity::isInTwaMode));
        } finally {
            ApplicationTestUtils.finishActivity(dataNavActivity);
        }
    }

    @Test
    @LargeTest
    public void testCspSandboxBlocksLaunchQueueColdAndWarm() throws Exception {
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String launchQueueProbeHtml =
                "<!doctype html><html><body><script>"
                        + "window.__files = [];"
                        + "window.__consumerCalls = 0;"
                        + "window.__consumerInstalled = false;"
                        + "window.launchQueue.setConsumer((params) => {"
                        + "  window.__consumerCalls++;"
                        + "  window.__files = params.files || [];"
                        + "});"
                        + "window.__consumerInstalled = true;"
                        + "</script>launch-queue-probe</body></html>";
        List<Pair<String, String>> sandboxHeaders = new ArrayList<>();
        sandboxHeaders.add(Pair.create("Content-Type", "text/html"));
        sandboxHeaders.add(Pair.create("Content-Security-Policy", "sandbox allow-scripts"));

        String sandboxUrl =
                webServer.setResponse("/sandboxed.html", launchQueueProbeHtml, sandboxHeaders);
        String unsandboxedUrl =
                webServer.setHtmlResponse("/unsandboxed.html", launchQueueProbeHtml);

        Uri sharedUri = TwaCujTestRule.buildThirdPartyUri("sandbox_check.txt");
        ArrayList<Uri> uriList = new ArrayList<>(Collections.singletonList(sharedUri));

        // Arbitrary unique per-test IDs mapped by TwaSessionClient to CustomTabsSession tokens.
        // The warm leg reuses sandboxSessionId so FOCUS_EXISTING targets the same Custom Tab (and
        // controlSessionId does the same for the unsandboxed control).
        final int sandboxSessionId = 51;
        final int controlSessionId = 54;

        // Cold launch of a verified-origin URL carrying CSP "sandbox allow-scripts" results in an
        // opaque origin, which must NOT receive FileSystemFileHandle entries via
        // window.launchQueue.
        Bundle sandboxForwardExtras = new Bundle();
        sandboxForwardExtras.putString(TwaTestContracts.EXTRA_LAUNCH_URL, sandboxUrl);
        sandboxForwardExtras.putInt(TwaTestContracts.EXTRA_SESSION_ID, sandboxSessionId);
        sandboxForwardExtras.putParcelableArrayList(TwaTestContracts.EXTRA_FILE_URIS, uriList);
        sandboxForwardExtras.putInt(
                TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS,
                Intent.FLAG_GRANT_READ_URI_PERMISSION);

        Intent sandboxIntent =
                TwaCujTestRule.createThirdPartyForwardIntent(
                        Intent.ACTION_VIEW,
                        Collections.singletonList("sandbox_check.txt"),
                        Collections.singletonList("sandbox-guard-secret"),
                        uriList,
                        sandboxForwardExtras,
                        /* resetFiles= */ true,
                        /* omitGrant= */ false,
                        /* grantWrite= */ false);
        CustomTabActivity sandboxActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        sandboxIntent, Collections.emptySet(), "/sandboxed.html");
        try {
            TwaCujTestRule.waitForVerifiedTwa(sandboxActivity);
            WebContents sandboxWc = TwaCujTestRule.requireWebContents(sandboxActivity);
            // The cold check is best-effort: WebAppLaunchHandler.handleInitialIntent() verifies the
            // target URL asynchronously with no test flush barrier. The warm check below, on the
            // same document, is the real check.
            assertEquals(
                    "true",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            sandboxWc, "window.__consumerInstalled"));
            assertEquals(
                    "\"null\"",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(sandboxWc, "window.origin"));
            assertEquals(
                    "0",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            sandboxWc, "window.__consumerCalls"));
            assertEquals(
                    "0",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            sandboxWc, "window.__files.length"));

            // Warm FOCUS_EXISTING launch targeting the sandboxed session must also suppress
            // window.launchQueue delivery.
            Bundle sandboxStateBefore = TwaCujTestRule.getTwaControlState();
            int sandboxLaunchCountBefore =
                    sandboxStateBefore.getInt(TwaTestContracts.KEY_LAUNCH_COUNT);

            Bundle warmSandboxExtras = new Bundle();
            warmSandboxExtras.putString(TwaTestContracts.EXTRA_LAUNCH_URL, sandboxUrl + "?warm=1");
            warmSandboxExtras.putInt(TwaTestContracts.EXTRA_SESSION_ID, sandboxSessionId);
            warmSandboxExtras.putInt(
                    TwaTestContracts.EXTRA_CLIENT_MODE, LaunchHandlerClientMode.FOCUS_EXISTING);
            warmSandboxExtras.putParcelableArrayList(TwaTestContracts.EXTRA_FILE_URIS, uriList);
            warmSandboxExtras.putInt(
                    TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION);
            Intent warmSandboxIntent =
                    TwaCujTestRule.createThirdPartyForwardIntent(
                            Intent.ACTION_VIEW,
                            Collections.emptyList(),
                            Collections.emptyList(),
                            uriList,
                            warmSandboxExtras,
                            /* resetFiles= */ false,
                            /* omitGrant= */ false,
                            /* grantWrite= */ false);
            try (HistogramWatcher focusWatcher =
                    HistogramWatcher.newSingleRecordWatcher(
                            "TrustedWebActivity.LaunchHandler.ClientMode",
                            WebAppLaunchHandlerHistogram.ClientModeAction.MODE_FOCUS_EXISTING)) {
                TwaCujTestRule.launchCrossUidIntent(warmSandboxIntent);
                waitForTwaControlLaunchCountAtLeast(sandboxLaunchCountBefore + 1);
                // Use TIMEOUT_MS instead of focusWatcher.pollInstrumentationThreadUntilSatisfied(),
                // which hardcodes 3 s.
                CriteriaHelper.pollInstrumentationThread(
                        () -> {
                            try {
                                focusWatcher.assertExpected();
                            } catch (AssertionError e) {
                                throw new CriteriaNotSatisfiedException(e);
                            }
                        },
                        TwaCujTestRule.TIMEOUT_MS,
                        CriteriaHelper.DEFAULT_POLLING_INTERVAL);
                CriteriaHelper.pollUiThread(
                        () ->
                                Criteria.checkThat(
                                        ApplicationStatus.getStateForActivity(sandboxActivity),
                                        Matchers.is(ActivityState.RESUMED)),
                        TwaCujTestRule.TIMEOUT_MS,
                        CriteriaHelper.DEFAULT_POLLING_INTERVAL);
                // recordClientMode(), enqueueNonNavigating(), and SendLaunchParams() run in one
                // UI-thread task; pollUiThread() waits for that task. On the renderer,
                // WebLaunchService runs on TaskType::kMiscPlatformAPI (separate from test JS eval),
                // so ordering is best-effort.
                assertEquals(
                        sandboxUrl,
                        ThreadUtils.runOnUiThreadBlocking(
                                () -> sandboxWc.getLastCommittedUrl().getSpec()));
                // CurrentPageVerifier checks only the URL and ignores opaque origins; this asserts
                // current behavior rather than a desired security invariant (opaque-origin
                // rejection is tracked separately).
                assertEquals(
                        Integer.valueOf(VerificationStatus.SUCCESS),
                        TwaCujTestRule.getVerificationStatus(sandboxActivity));
                assertEquals(
                        sandboxLaunchCountBefore + 1,
                        TwaCujTestRule.getTwaControlState()
                                .getInt(TwaTestContracts.KEY_LAUNCH_COUNT));
                assertEquals(
                        "true",
                        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                sandboxWc, "window.__consumerInstalled"));
                assertEquals(
                        "\"null\"",
                        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                sandboxWc, "window.origin"));
                assertEquals(
                        "0",
                        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                sandboxWc, "window.__consumerCalls"));
                assertEquals(
                        "0",
                        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                sandboxWc, "window.__files.length"));
            }
        } finally {
            ApplicationTestUtils.finishActivity(sandboxActivity);
        }

        // Non-sandboxed same-origin positive control serving the identical HTML without CSP
        // sandbox must receive the granted file handle via window.launchQueue.
        Bundle controlForwardExtras = new Bundle();
        controlForwardExtras.putString(TwaTestContracts.EXTRA_LAUNCH_URL, unsandboxedUrl);
        controlForwardExtras.putInt(TwaTestContracts.EXTRA_SESSION_ID, controlSessionId);
        controlForwardExtras.putParcelableArrayList(TwaTestContracts.EXTRA_FILE_URIS, uriList);
        controlForwardExtras.putInt(
                TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS,
                Intent.FLAG_GRANT_READ_URI_PERMISSION);
        Intent controlIntent =
                TwaCujTestRule.createThirdPartyForwardIntent(
                        Intent.ACTION_VIEW,
                        Collections.emptyList(),
                        Collections.emptyList(),
                        uriList,
                        controlForwardExtras,
                        /* resetFiles= */ false,
                        /* omitGrant= */ false,
                        /* grantWrite= */ false);
        CustomTabActivity controlActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        controlIntent, Collections.emptySet(), "/unsandboxed.html");
        try {
            TwaCujTestRule.waitForVerifiedTwa(controlActivity);
            WebContents controlWc = TwaCujTestRule.requireWebContents(controlActivity);
            assertEquals(
                    "true",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            controlWc, "window.__consumerInstalled"));
            assertNotEquals(
                    "\"null\"",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(controlWc, "window.origin"));
            TwaCujTestRule.waitForJsResult(controlWc, "window.__consumerCalls", "1");
            assertEquals(
                    "1",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            controlWc, "window.__files.length"));

            // Warm FOCUS_EXISTING positive control must also deliver launchQueue on
            // /unsandboxed.html.
            Bundle controlWarmExtras = new Bundle();
            controlWarmExtras.putString(
                    TwaTestContracts.EXTRA_LAUNCH_URL, unsandboxedUrl + "?warm=1");
            controlWarmExtras.putInt(TwaTestContracts.EXTRA_SESSION_ID, controlSessionId);
            controlWarmExtras.putInt(
                    TwaTestContracts.EXTRA_CLIENT_MODE, LaunchHandlerClientMode.FOCUS_EXISTING);
            controlWarmExtras.putParcelableArrayList(TwaTestContracts.EXTRA_FILE_URIS, uriList);
            controlWarmExtras.putInt(
                    TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION);
            Intent controlWarmIntent =
                    TwaCujTestRule.createThirdPartyForwardIntent(
                            Intent.ACTION_VIEW,
                            Collections.emptyList(),
                            Collections.emptyList(),
                            uriList,
                            controlWarmExtras,
                            /* resetFiles= */ false,
                            /* omitGrant= */ false,
                            /* grantWrite= */ false);
            TwaCujTestRule.launchCrossUidIntent(controlWarmIntent);
            TwaCujTestRule.waitForJsResult(controlWc, "window.__consumerCalls", "2");
            assertEquals(
                    "1",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            controlWc, "window.__files.length"));
        } finally {
            ApplicationTestUtils.finishActivity(controlActivity);
        }
    }

    @Test
    @LargeTest
    public void testOutOfScopeRedirectBlocksLaunchQueue() throws Exception {
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String redirectLandingHtml = TwaCujTestRule.buildLaunchQueueHtml("redirect-landing", "");
        String redirectLandingBaseUrl =
                webServer.setHtmlResponse("/redirect-landing.html", redirectLandingHtml);
        String outOfScopeRedirectUrl =
                TwaCujTestRule.urlWithHost(
                        redirectLandingBaseUrl, TwaCujTestRule.HOST_OUT_OF_SCOPE);
        String redirectOutUrl = webServer.setRedirect("/redirect-out", outOfScopeRedirectUrl);

        Uri sharedUri = TwaCujTestRule.buildThirdPartyUri("redirect_check.txt");
        ArrayList<Uri> uriList = new ArrayList<>(Collections.singletonList(sharedUri));
        final int redirectSessionId = 53;

        // /redirect-out passes launch origin verification, and TwaLaunchQueueTabHelper's scope
        // check drops launchQueue delivery while navigating to the out-of-scope URL exits TWA
        // mode.
        Bundle redirectForwardExtras = new Bundle();
        redirectForwardExtras.putString(TwaTestContracts.EXTRA_LAUNCH_URL, redirectOutUrl);
        redirectForwardExtras.putInt(TwaTestContracts.EXTRA_SESSION_ID, redirectSessionId);
        redirectForwardExtras.putParcelableArrayList(TwaTestContracts.EXTRA_FILE_URIS, uriList);
        redirectForwardExtras.putInt(
                TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS,
                Intent.FLAG_GRANT_READ_URI_PERMISSION);
        Intent redirectIntent =
                TwaCujTestRule.createThirdPartyForwardIntent(
                        Intent.ACTION_VIEW,
                        Collections.singletonList("redirect_check.txt"),
                        Collections.singletonList("redirect-guard-secret"),
                        uriList,
                        redirectForwardExtras,
                        /* resetFiles= */ true,
                        /* omitGrant= */ false,
                        /* grantWrite= */ false);
        CustomTabActivity redirectActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        redirectIntent, Collections.emptySet(), "/redirect-landing.html");
        try {
            TwaCujTestRule.assertExitedTwaMode(redirectActivity);
            Origin redirectOrigin = Origin.createOrThrow(redirectOutUrl);
            CriteriaHelper.pollUiThread(
                    () ->
                            Criteria.checkThat(
                                    ChromeOriginVerifier.wasPreviouslyVerified(
                                            TwaTestContracts.TWA_PACKAGE,
                                            redirectOrigin,
                                            CustomTabsService.RELATION_HANDLE_ALL_URLS),
                                    Matchers.is(true)),
                    TwaCujTestRule.TIMEOUT_MS,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);
            // Drain the UI thread so the verification Promise callback (onLaunchVerified(true))
            // finishes before asserting window.__consumerCalls == 0.
            ThreadUtils.runOnUiThreadBlocking(() -> {});
            WebContents redirectWc = TwaCujTestRule.requireWebContents(redirectActivity);
            assertEquals(
                    "true",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            redirectWc, "Boolean(window.launchQueue)"));
            assertEquals(
                    "0",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            redirectWc, "window.__consumerCalls"));
            assertEquals(
                    "0",
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(
                            redirectWc, "window.__files.length"));
        } finally {
            ApplicationTestUtils.finishActivity(redirectActivity);
        }
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.DESKTOP)
    public void testOutOfScopeTargetBlankOpensInBrowserOnDesktop() throws Exception {
        runOutOfScopeTargetBlankTest(
                normalActivity -> {
                    CriteriaHelper.pollUiThread(
                            () -> {
                                boolean found = false;
                                for (Activity running : ApplicationStatus.getRunningActivities()) {
                                    if (!(running instanceof ChromeTabbedActivity cta)) {
                                        continue;
                                    }
                                    if (ApplicationStatus.getStateForActivity(cta)
                                                    == ActivityState.DESTROYED
                                            || cta.isFinishing()
                                            || !cta.areTabModelsInitialized()) {
                                        continue;
                                    }
                                    for (TabModel model : cta.getTabModelSelector().getModels()) {
                                        for (int i = 0; i < model.getCount(); i++) {
                                            Tab tab = model.getTabAt(i);
                                            if (tab != null && !tab.isLoading()) {
                                                String spec = tab.getUrl().getSpec();
                                                if (spec.contains(TwaCujTestRule.HOST_OUT_OF_SCOPE)
                                                        && spec.contains("/external-blank.html")) {
                                                    found = true;
                                                    break;
                                                }
                                            }
                                        }
                                        if (found) break;
                                    }
                                    if (found) break;
                                }
                                Criteria.checkThat(
                                        "Expected "
                                                + TwaCujTestRule.HOST_OUT_OF_SCOPE
                                                + "/external-blank.html in a ChromeTabbedActivity"
                                                + " tab",
                                        found,
                                        Matchers.is(true));
                            },
                            TwaCujTestRule.TIMEOUT_MS,
                            CriteriaHelper.DEFAULT_POLLING_INTERVAL);
                    assertTrue(TrustedWebActivityTestUtil.isTrustedWebActivity(normalActivity));
                    ThreadUtils.runOnUiThreadBlocking(
                            () -> {
                                Tab normalTab = normalActivity.getActivityTab();
                                assertNotNull(normalTab);
                                assertTrue(
                                        "Expected normalActivity to stay on /normal.html, got "
                                                + normalTab.getUrl().getSpec(),
                                        normalTab.getUrl().getSpec().contains("/normal.html"));
                                assertTrue(normalActivity.isInTwaMode());
                            });
                });
    }

    @Test
    @LargeTest
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testOutOfScopeTargetBlankExitsTwaOnPhoneOrTablet() throws Exception {
        runOutOfScopeTargetBlankTest(
                normalActivity -> {
                    TwaCujTestRule.waitForUrlContains(normalActivity, "/external-blank.html");
                    TwaCujTestRule.assertExitedTwaMode(normalActivity);
                });
    }

    @Test
    @LargeTest
    public void testCrossOriginBlobNavigationExitsTwa() throws Exception {
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String targetUrl =
                webServer.setHtmlResponse(
                        "/security-blob-host.html",
                        "<!doctype html><html><body>security-blob-host</body></html>");
        String subframeBaseUrl =
                webServer.setHtmlResponse(
                        "/cross-origin-blob-subframe.html",
                        "<!doctype html><html><body>cross-origin-subframe</body></html>");
        String subframeUrl = TwaCujTestRule.urlWithHost(subframeBaseUrl, HOST_UNVERIFIED);
        String subframeOriginPrefix = "https://" + HOST_UNVERIFIED + ":";
        String expectedBlobPrefix = "blob:" + subframeOriginPrefix;

        // A blob:https document has ConnectionSecurityLevel.NONE, unlike data: (WARNING), so only
        // a failed TWA verification can show the toolbar. The blob comes from an unverified
        // cross-origin frame. This test must keep failing verification even if same-origin blob:
        // documents keep app mode later (https://crbug.com/544328873).
        CustomTabActivity blobNavActivity =
                TwaCujTestRule.launchVerifiedTwa(targetUrl, BLOB_NAV_SESSION_ID);
        try {
            assertTrue(
                    "Verified TWA launch should start in TWA mode",
                    ThreadUtils.runOnUiThreadBlocking(blobNavActivity::isInTwaMode));
            WebContents webContents = TwaCujTestRule.requireWebContents(blobNavActivity);
            JavaScriptUtils.executeJavaScriptAndWaitForResult(
                    webContents,
                    "const f = document.createElement('iframe'); f.src = '"
                            + subframeUrl
                            + "'; document.body.appendChild(f);");
            CriteriaHelper.pollUiThread(
                    () -> findSubframeForOrigin(webContents, subframeOriginPrefix) != null,
                    "Cross-origin subframe should commit",
                    TwaCujTestRule.TIMEOUT_MS,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);

            CallbackHelper navigationCommitted = new CallbackHelper();
            AtomicReference<@Nullable String> committedUrl = new AtomicReference<>();
            AtomicBoolean committedErrorPage = new AtomicBoolean();
            WebContentsObserver observer =
                    ThreadUtils.runOnUiThreadBlocking(
                            () ->
                                    new WebContentsObserver(webContents) {
                                        @Override
                                        public void didFinishNavigationInPrimaryMainFrame(
                                                NavigationHandle navigation) {
                                            if (!navigation.hasCommitted()
                                                    || navigation.isSameDocument()) {
                                                return;
                                            }
                                            committedUrl.set(navigation.getUrl().getSpec());
                                            committedErrorPage.set(navigation.isErrorPage());
                                            navigationCommitted.notifyCalled();
                                        }
                                    });
            try {
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            RenderFrameHost subframe =
                                    findSubframeForOrigin(webContents, subframeOriginPrefix);
                            assertNotNull("Cross-origin subframe should still be live", subframe);
                            new RenderFrameHostTestExt(subframe)
                                    .executeJavaScriptWithUserGesture(
                                            "const blob = new Blob("
                                                    + "['<!doctype html><html><body>"
                                                    + "cross-origin-blob</body></html>'],"
                                                    + " {type: 'text/html'});"
                                                    + "top.location.href ="
                                                    + " URL.createObjectURL(blob);");
                        });
                navigationCommitted.waitForOnly(
                        "Primary main frame should commit a cross-origin blob: navigation",
                        TwaCujTestRule.TIMEOUT_MS,
                        TimeUnit.MILLISECONDS);
            } finally {
                ThreadUtils.runOnUiThreadBlocking(() -> observer.observe(null));
            }

            String actualUrl = committedUrl.get();
            assertNotNull("Primary main frame navigation should report a committed URL", actualUrl);
            assertFalse(
                    "Cross-origin blob: navigation should not commit an error page",
                    committedErrorPage.get());
            assertTrue(
                    "Committed URL " + actualUrl + " should start with " + expectedBlobPrefix,
                    actualUrl.startsWith(expectedBlobPrefix));
            assertEquals(
                    "The blob: document must have ConnectionSecurityLevel.NONE, so the WARNING"
                            + " rule cannot show the toolbar",
                    ConnectionSecurityLevel.NONE,
                    (int)
                            ThreadUtils.runOnUiThreadBlocking(
                                    () ->
                                            SecurityStateModel.getSecurityLevelForWebContents(
                                                    webContents)));
            TwaCujTestRule.assertExitedTwaMode(blobNavActivity);
            CriteriaHelper.pollUiThread(
                    () -> {
                        View closeButton = blobNavActivity.findViewById(R.id.close_button);
                        Criteria.checkThat(
                                "Close button should be inflated",
                                closeButton,
                                Matchers.notNullValue());
                        if (closeButton == null) return;
                        Criteria.checkThat(
                                "Close button should be visible after exiting TWA mode",
                                closeButton.getVisibility(),
                                Matchers.is(View.VISIBLE));

                        TextView urlBar = blobNavActivity.findViewById(R.id.url_bar);
                        Criteria.checkThat("URL bar should exist", urlBar, Matchers.notNullValue());
                        if (urlBar == null) return;
                        Criteria.checkThat(
                                "URL bar should be visible after exiting TWA mode",
                                urlBar.getVisibility(),
                                Matchers.is(View.VISIBLE));
                        Criteria.checkThat(
                                "URL bar should display the cross-origin blob: origin",
                                urlBar.getText().toString(),
                                Matchers.startsWith(expectedBlobPrefix));

                        VerificationState state =
                                blobNavActivity.getCurrentPageVerifier().getState();
                        Criteria.checkThat(
                                "CurrentPageVerifier state should be populated",
                                state,
                                Matchers.notNullValue());
                        if (state == null) return;
                        Criteria.checkThat(
                                "CurrentPageVerifier should record the committed blob: URL",
                                state.url,
                                Matchers.is(actualUrl));
                    },
                    TwaCujTestRule.TIMEOUT_MS,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);
            assertFalse(
                    "Cross-origin blob: navigation should exit TWA mode",
                    ThreadUtils.runOnUiThreadBlocking(blobNavActivity::isInTwaMode));
        } finally {
            ApplicationTestUtils.finishActivity(blobNavActivity);
        }
    }

    private Uri stageThirdPartyFileForChromeOnly(Context context, String fileName, String content) {
        Uri uri = TwaCujTestRule.buildThirdPartyUri(fileName);
        Intent stageIntent =
                TwaCujTestRule.createThirdPartyForwardIntent(
                        Intent.ACTION_VIEW,
                        Collections.singletonList(fileName),
                        Collections.singletonList(content),
                        Collections.singletonList(uri),
                        new Bundle(),
                        /* resetFiles= */ true,
                        /* omitGrant= */ true,
                        /* grantWrite= */ false);
        stageIntent.putExtra(TwaTestContracts.TP_EXTRA_GRANT_READ_TO_CHROME_ONLY, true);
        stageIntent.putExtra(TwaTestContracts.TP_EXTRA_SKIP_FORWARD, true);
        mTwaRule.trackChromeGrantedUris(uri);
        TwaCujTestRule.launchCrossUidIntent(stageIntent);
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        String actual = TwaCujTestRule.readUriContent(context, uri);
                        Criteria.checkThat(actual, Matchers.is(content));
                    } catch (IOException | SecurityException e) {
                        throw new CriteriaNotSatisfiedException(e);
                    }
                },
                TwaCujTestRule.TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        return uri;
    }

    private static final class SpoofedToken {
        final Bundle mExtras;
        final Intent mCarrier;

        SpoofedToken(Bundle extras, Intent carrier) {
            mExtras = extras;
            mCarrier = carrier;
        }
    }

    private static SpoofedToken createSpoofedTokenExtras(
            String extraKey, Consumer<Intent> stasher) {
        Intent carrier = new Intent();
        String token =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            stasher.accept(carrier);
                            String stashedToken = carrier.getStringExtra(extraKey);
                            assertNotNull(stashedToken);
                            return stashedToken;
                        });
        Bundle extras = new Bundle();
        extras.putString(extraKey, token);
        return new SpoofedToken(extras, carrier);
    }

    private static SpoofedToken createSpoofedFileHandlingTokenExtras(
            List<Uri> uris, boolean @Nullable [] canWrite) {
        return createSpoofedTokenExtras(
                WebAppLaunchHandler.EXTRA_VERIFIED_FILE_HANDLING_DATA_TOKEN,
                carrier ->
                        WebAppLaunchHandler.stashVerifiedFileHandlingDataForTesting(
                                carrier, uris, canWrite));
    }

    private static SpoofedToken createSpoofedShareTokenExtras(ShareData shareData) {
        return createSpoofedTokenExtras(
                WebAppLaunchHandler.EXTRA_VERIFIED_SHARE_DATA_TOKEN,
                carrier ->
                        WebAppLaunchHandler.stashVerifiedShareDataForTesting(carrier, shareData));
    }

    private static Intent buildSpoofedShareLaunchIntent(
            String bootstrapUrl,
            int sessionId,
            String shareActionUrl,
            String title,
            String markerText,
            Uri ungrantedUri,
            SpoofedToken spoofShareToken) {
        ShareTarget shareTarget =
                TwaCujTestRule.buildMultipartPostShareTarget(shareActionUrl, "file");
        ShareData shareData =
                new ShareData(
                        title,
                        markerText,
                        new ArrayList<>(Collections.singletonList(ungrantedUri)));

        Intent launchIntent = TwaCujTestRule.createTwaLaunchIntent(bootstrapUrl, sessionId);
        launchIntent.putExtra(TwaTestContracts.EXTRA_SHARE_TARGET_BUNDLE, shareTarget.toBundle());
        launchIntent.putExtra(TwaTestContracts.EXTRA_SHARE_DATA_BUNDLE, shareData.toBundle());
        launchIntent.putExtra(TwaTestContracts.EXTRA_SKIP_SHARE_CLIP_GRANT, true);
        launchIntent.putExtra(TwaTestContracts.EXTRA_RAW_EXTRAS_TO_INJECT, spoofShareToken.mExtras);
        return launchIntent;
    }

    private static void assertFileTokenUnconsumed(SpoofedToken token, String scenario) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        assertNotNull(
                                "Expected spoofed file token to remain unconsumed ("
                                        + scenario
                                        + ")",
                                WebAppLaunchHandler.getVerifiedFileHandlingDataForTesting(
                                        token.mCarrier)));
    }

    private static void assertShareTokenUnconsumed(SpoofedToken token, String scenario) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        assertNotNull(
                                "Expected spoofed share token to remain unconsumed ("
                                        + scenario
                                        + ")",
                                WebAppLaunchHandler.getVerifiedShareDataForTesting(
                                        token.mCarrier)));
    }

    private void assertSharePostDidNotLeakFile(
            String postPath,
            String expectedMarker,
            String forbiddenContent,
            String forbiddenFilename) {
        String postBody = mTwaRule.waitForPostRequestBody(postPath);
        assertTrue(
                "POST body missing " + expectedMarker + ":\n" + postBody,
                postBody.contains(expectedMarker));
        assertFalse(
                "Unauthorized file content leaked:\n" + postBody,
                postBody.contains(forbiddenContent));
        assertFalse(
                "Unauthorized filename leaked:\n" + postBody, postBody.contains(forbiddenFilename));
    }

    private void runOutOfScopeTargetBlankTest(Consumer<CustomTabActivity> verifier)
            throws Exception {
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String outOfScopePathUrl =
                webServer.setHtmlResponse(
                        "/external-blank.html",
                        "<!doctype html><html><body>external-blank</body></html>");
        String outOfScopeBlankUrl =
                TwaCujTestRule.urlWithHost(outOfScopePathUrl, TwaCujTestRule.HOST_OUT_OF_SCOPE);
        // Use rel='opener' so Desktop exercises shouldReparentTab()'s aux-context path; default
        // noopener behavior is deferred to a follow-up.
        String normalPageWithLinksHtml =
                "<!doctype html><html><body><a id='out-link' href='"
                        + outOfScopeBlankUrl
                        + "' target='_blank' rel='opener'>open</a></body></html>";
        String normalUrl = webServer.setHtmlResponse("/normal.html", normalPageWithLinksHtml);

        final int normalSessionId = 52;
        CustomTabActivity normalActivity =
                TwaCujTestRule.launchVerifiedTwa(normalUrl, normalSessionId);
        try {
            WebContents normalWc = TwaCujTestRule.requireWebContents(normalActivity);
            JavaScriptUtils.executeJavaScriptWithUserGestureAndWaitForResult(
                    normalWc, "document.getElementById('out-link').click();");
            verifier.accept(normalActivity);
        } finally {
            ApplicationTestUtils.finishActivity(normalActivity);
        }
    }

    private static void waitForTwaControlLaunchCountAtLeast(int expectedMinCount) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    Bundle state =
                            TwaCujTestRule.callTwaControl(TwaTestContracts.METHOD_GET_STATE, null);
                    Criteria.checkThat(state, Matchers.notNullValue());
                    if (state != null) {
                        Criteria.checkThat(
                                state.getInt(TwaTestContracts.KEY_LAUNCH_COUNT),
                                Matchers.greaterThanOrEqualTo(expectedMinCount));
                    }
                },
                TwaCujTestRule.TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    private static @Nullable RenderFrameHost findSubframeForOrigin(
            WebContents webContents, String originPrefix) {
        ThreadUtils.assertOnUiThread();
        RenderFrameHost mainFrame = webContents.getMainFrame();
        if (mainFrame == null) return null;
        for (RenderFrameHost frame : mainFrame.getAllRenderFrameHosts()) {
            if (frame == mainFrame) continue;
            GURL url = frame.getLastCommittedURL();
            if (url != null && url.getSpec().startsWith(originPrefix)) {
                return frame;
            }
        }
        return null;
    }
}
