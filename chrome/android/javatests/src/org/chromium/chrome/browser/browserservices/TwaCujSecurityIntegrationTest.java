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
import android.net.Uri;
import android.os.Bundle;

import androidx.browser.trusted.LaunchHandlerClientMode;
import androidx.browser.trusted.sharing.ShareData;
import androidx.browser.trusted.sharing.ShareTarget;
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
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.base.test.util.ImportantFormFactors;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.TranslucentCustomTabActivity;
import org.chromium.chrome.browser.customtabs.content.WebAppLaunchHandler;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.test.MockCertVerifierRuleAndroid;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.twa.test.TwaTestContracts;
import org.chromium.ui.base.DeviceFormFactor;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.function.Consumer;

/**
 * Cross-UID security integration tests for Trusted Web Activities covering unexported
 * CustomTabActivity launches and spoofed verified-data tokens across three distinct Android
 * apps/UIDs:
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
}
