// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.Process;
import android.os.RemoteException;

import androidx.browser.trusted.LaunchHandlerClientMode;
import androidx.browser.trusted.TrustedWebActivityDisplayMode;
import androidx.browser.trusted.sharing.ShareData;
import androidx.browser.trusted.sharing.ShareTarget;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.LargeTest;

import org.json.JSONObject;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.ImportantFormFactors;
import org.chromium.blink.mojom.DisplayMode;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browserservices.TrustedWebActivityClient.ExecutionCallback;
import org.chromium.chrome.browser.browserservices.TrustedWebActivityClientWrappers.Connection;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.test.MockCertVerifierRuleAndroid;
import org.chromium.chrome.browser.ui.web_app_header.WebAppHeaderUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.components.embedder_support.util.Origin;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.twa.test.TwaTestContracts;
import org.chromium.ui.base.DeviceFormFactor;

import java.io.InputStream;
import java.util.ArrayList;
import java.util.Collections;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;

/**
 * End-to-end Critical User Journey (CUJ) integration tests for client-app Trusted Web Activities
 * using pre-installed helper APKs in distinct Android UIDs without mocked JNI:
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
public class TwaCujIntegrationTest {
    private final TwaCujTestRule mTwaRule = new TwaCujTestRule();

    @Rule
    public final RuleChain mRuleChain =
            RuleChain.outerRule(new MockCertVerifierRuleAndroid(0 /* net::OK */)).around(mTwaRule);

    @Test
    @LargeTest
    public void testCrossUidVerificationDisplayModesAndDelegationService() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        PackageManager pm = context.getPackageManager();
        int chromeUid = Process.myUid();
        int twaClientUid = pm.getApplicationInfo(TwaTestContracts.TWA_PACKAGE, 0).uid;
        int thirdPartyUid = pm.getApplicationInfo(TwaTestContracts.THIRD_PARTY_PACKAGE, 0).uid;
        assertNotEquals("TWA client app UID must differ from Chrome UID", chromeUid, twaClientUid);
        assertNotEquals(
                "Third-party app UID must differ from Chrome UID", chromeUid, thirdPartyUid);
        assertNotEquals(
                "Third-party app UID must differ from TWA client app UID",
                twaClientUid,
                thirdPartyUid);

        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String homeUrl =
                webServer.setHtmlResponse(
                        "/home.html", "<!doctype html><html><body>home</body></html>");
        String outOfScopePathUrl =
                webServer.setHtmlResponse(
                        "/outside.html", "<!doctype html><html><body>outside</body></html>");
        String outOfScopeUrl =
                TwaCujTestRule.urlWithHost(outOfScopePathUrl, TwaCujTestRule.HOST_OUT_OF_SCOPE);

        // 1. Cold launch a verified standalone TWA (TWA client app -> Chrome) using live HTTPS DAL.
        CustomTabActivity activity = TwaCujTestRule.launchVerifiedTwa(homeUrl, 10);

        // 2. Verify authentic cross-UID TrustedWebActivityService IPC via TestTwaDelegationService.
        CallbackHelper echoCallback = new CallbackHelper();
        AtomicReference<@Nullable Bundle> replyRef = new AtomicReference<>();
        AtomicBoolean noTwaFound = new AtomicBoolean(false);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TrustedWebActivityClient.getInstance()
                            .connectAndExecute(
                                    Uri.parse(homeUrl),
                                    new ExecutionCallback() {
                                        @Override
                                        public void onConnected(Origin origin, Connection service)
                                                throws RemoteException {
                                            Bundle args = new Bundle();
                                            args.putString(
                                                    TwaTestContracts.DELEGATION_KEY_MESSAGE,
                                                    "ping-from-chrome");
                                            replyRef.set(
                                                    service.sendExtraCommand(
                                                            TwaTestContracts
                                                                    .DELEGATION_COMMAND_ECHO,
                                                            args,
                                                            null));
                                            echoCallback.notifyCalled();
                                        }

                                        @Override
                                        public void onNoTwaFound() {
                                            noTwaFound.set(true);
                                            echoCallback.notifyCalled();
                                        }
                                    });
                });
        echoCallback.waitForOnly(
                "Expected cross-UID TrustedWebActivityService echo IPC to complete",
                TwaCujTestRule.TIMEOUT_MS,
                TimeUnit.MILLISECONDS);
        assertFalse("Verified TWA delegation service should be found", noTwaFound.get());
        Bundle reply = replyRef.get();
        assertNotNull(reply);
        assertEquals("ping-from-chrome", reply.getString(TwaTestContracts.DELEGATION_KEY_REPLY));
        assertEquals(
                TwaTestContracts.TWA_PACKAGE,
                reply.getString(TwaTestContracts.DELEGATION_KEY_PACKAGE));
        assertEquals(twaClientUid, reply.getInt(TwaTestContracts.DELEGATION_KEY_UID));

        Bundle controlState = TwaCujTestRule.getTwaControlState();
        assertTrue(controlState.getInt(TwaTestContracts.KEY_DELEGATION_EXTRA_COMMAND_COUNT) >= 1);
        assertEquals(
                TwaTestContracts.DELEGATION_COMMAND_ECHO,
                controlState.getString(TwaTestContracts.KEY_LAST_DELEGATION_EXTRA_COMMAND));

        // 3. Out-of-scope navigation inside verified TWA must reveal Custom Tab toolbar.
        WebContents webContents = TwaCujTestRule.requireWebContents(activity);
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                webContents, "window.location.href = '" + outOfScopeUrl + "';");
        TwaCujTestRule.waitForUrlContains(activity, "/outside.html");
        TwaCujTestRule.assertExitedTwaMode(activity);
        ApplicationTestUtils.finishActivity(activity);

        // 4. Verify Minimal UI, Window Controls Overlay, and Immersive display modes launched from
        // the TWA client app.
        Intent launchMinimalUi = TwaCujTestRule.createTwaLaunchIntent(homeUrl, 11);
        launchMinimalUi.putExtra(
                TwaTestContracts.EXTRA_DISPLAY_MODE, TwaTestContracts.DISPLAY_MODE_MINIMAL_UI);
        CustomTabActivity minimalUiActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        launchMinimalUi, Collections.emptySet(), "/home.html");
        TwaCujTestRule.waitForVerifiedTwa(minimalUiActivity);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    CustomTabIntentDataProvider provider =
                            (CustomTabIntentDataProvider) minimalUiActivity.getIntentDataProvider();
                    assertNotNull(provider);
                    assertTrue(
                            provider.getProvidedTwaDisplayMode()
                                    instanceof TrustedWebActivityDisplayMode.MinimalUiMode);
                    int expectedMode =
                            WebAppHeaderUtils.isMinimalUiEnabled()
                                    ? DisplayMode.MINIMAL_UI
                                    : DisplayMode.STANDALONE;
                    assertEquals(expectedMode, provider.getResolvedDisplayMode());
                });
        ApplicationTestUtils.finishActivity(minimalUiActivity);

        Intent launchWco = TwaCujTestRule.createTwaLaunchIntent(homeUrl, 12);
        launchWco.putExtra(TwaTestContracts.EXTRA_DISPLAY_MODE, TwaTestContracts.DISPLAY_MODE_WCO);
        CustomTabActivity wcoActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        launchWco, Collections.emptySet(), "/home.html");
        TwaCujTestRule.waitForVerifiedTwa(wcoActivity);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    CustomTabIntentDataProvider provider =
                            (CustomTabIntentDataProvider) wcoActivity.getIntentDataProvider();
                    assertNotNull(provider);
                    assertEquals(1, provider.getProvidedTwaDisplayOverrideMode().size());
                    assertTrue(
                            provider.getProvidedTwaDisplayOverrideMode().get(0)
                                    instanceof
                                    TrustedWebActivityDisplayMode.WindowControlsOverlayMode);
                    int expectedMode =
                            WebAppHeaderUtils.isWindowControlsOverlayEnabled()
                                    ? DisplayMode.WINDOW_CONTROLS_OVERLAY
                                    : DisplayMode.STANDALONE;
                    assertEquals(expectedMode, provider.getResolvedDisplayMode());
                });
        ApplicationTestUtils.finishActivity(wcoActivity);

        Intent launchImmersive = TwaCujTestRule.createTwaLaunchIntent(homeUrl, 13);
        launchImmersive.putExtra(
                TwaTestContracts.EXTRA_DISPLAY_MODE, TwaTestContracts.DISPLAY_MODE_IMMERSIVE);
        CustomTabActivity immersiveActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        launchImmersive, Collections.emptySet(), "/home.html");
        TwaCujTestRule.waitForVerifiedTwa(immersiveActivity);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    CustomTabIntentDataProvider provider =
                            (CustomTabIntentDataProvider) immersiveActivity.getIntentDataProvider();
                    assertNotNull(provider);
                    assertEquals(DisplayMode.FULLSCREEN, provider.getResolvedDisplayMode());
                });
        ApplicationTestUtils.finishActivity(immersiveActivity);
    }

    @Test
    @LargeTest
    public void testLaunchHandlerModesFocusNavigateExistingAndNavigateNew() throws Exception {
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String launchAppHtml = TwaCujTestRule.buildLaunchQueueHtml("launch-handler-app", "");
        webServer.setHtmlResponse("/app.html", launchAppHtml);
        String urlRun1 = webServer.setHtmlResponse("/app.html?run=1", launchAppHtml);
        String urlRun2 = webServer.setHtmlResponse("/app.html?run=2", launchAppHtml);
        String urlRun3 = webServer.setHtmlResponse("/app.html?run=3", launchAppHtml);
        String urlRun4 = webServer.setHtmlResponse("/app.html?run=4", launchAppHtml);

        // 1. Cold start with FOCUS_EXISTING.
        Intent focus1 = TwaCujTestRule.createTwaLaunchIntent(urlRun1, 1);
        focus1.putExtra(TwaTestContracts.EXTRA_CLIENT_MODE, LaunchHandlerClientMode.FOCUS_EXISTING);
        CustomTabActivity activity1 =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        focus1, Collections.emptySet(), "run=1");
        TwaCujTestRule.waitForVerifiedTwa(activity1);

        WebContents wc1 = TwaCujTestRule.requireWebContents(activity1);
        TwaCujTestRule.waitForLaunchQueueCount(wc1, 1);
        assertTrue(TwaCujTestRule.getLaunchUrlsJson(wc1).contains("run=1"));
        JavaScriptUtils.executeJavaScriptAndWaitForResult(wc1, "window.__domMarker = 'preserved';");

        // 2. Warm launch with FOCUS_EXISTING preserves active page and enqueues second
        // LaunchParams. Exercise TestTwaControlProvider default client_mode fallback by
        // configuring client_mode = FOCUS_EXISTING in the TWA client app and omitting
        // EXTRA_CLIENT_MODE.
        Bundle clientModeConfig = new Bundle();
        clientModeConfig.putInt(
                TwaTestContracts.KEY_CLIENT_MODE, LaunchHandlerClientMode.FOCUS_EXISTING);
        TwaCujTestRule.configureTwaControl(clientModeConfig);
        try {
            Bundle configuredState = TwaCujTestRule.getTwaControlState();
            assertEquals(
                    LaunchHandlerClientMode.FOCUS_EXISTING,
                    configuredState.getInt(TwaTestContracts.KEY_CLIENT_MODE));
            Intent focus2 = TwaCujTestRule.createTwaLaunchIntent(urlRun2, 1);
            TwaCujTestRule.launchCrossUidIntent(focus2);
            TwaCujTestRule.waitForLaunchQueueCount(wc1, 2);
            String markerAfterFocus =
                    JavaScriptUtils.executeJavaScriptAndWaitForResult(wc1, "window.__domMarker");
            assertEquals("\"preserved\"", markerAfterFocus);
            assertTrue(TwaCujTestRule.getLaunchUrlsJson(wc1).contains("run=2"));
        } finally {
            Bundle resetMode = new Bundle();
            resetMode.putInt(TwaTestContracts.KEY_CLIENT_MODE, LaunchHandlerClientMode.AUTO);
            TwaCujTestRule.configureTwaControl(resetMode);
        }

        // 3. Warm launch with NAVIGATE_EXISTING navigates the same CustomTabActivity tab.
        Intent navExisting = TwaCujTestRule.createTwaLaunchIntent(urlRun3, 1);
        navExisting.putExtra(
                TwaTestContracts.EXTRA_CLIENT_MODE, LaunchHandlerClientMode.NAVIGATE_EXISTING);
        TwaCujTestRule.launchCrossUidIntent(navExisting);
        TwaCujTestRule.waitForUrlContains(activity1, "run=3");
        WebContents wcAfterNav = TwaCujTestRule.requireWebContents(activity1);
        TwaCujTestRule.waitForLaunchQueueCount(wcAfterNav, 1);
        assertEquals(
                "null",
                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                        wcAfterNav, "window.__domMarker || null"));
        assertTrue(TwaCujTestRule.getLaunchUrlsJson(wcAfterNav).contains("run=3"));

        // 4. Warm launch with NAVIGATE_NEW bounces FLAG_ACTIVITY_MULTIPLE_TASK back through the
        // TWA client app and opens a second distinct CustomTabActivity instance.
        Intent navNew = TwaCujTestRule.createTwaLaunchIntent(urlRun4, 1);
        navNew.putExtra(TwaTestContracts.EXTRA_CLIENT_MODE, LaunchHandlerClientMode.NAVIGATE_NEW);
        CustomTabActivity activity2 =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        navNew, Collections.singleton(activity1), "run=4");
        assertNotSame("NAVIGATE_NEW must open a distinct CustomTabActivity", activity1, activity2);
        TwaCujTestRule.waitForVerifiedTwa(activity2);

        WebContents wc2 = TwaCujTestRule.requireWebContents(activity2);
        TwaCujTestRule.waitForLaunchQueueCount(wc2, 1);
        assertTrue(TwaCujTestRule.getLaunchUrlsJson(wc2).contains("run=4"));

        Bundle state = TwaCujTestRule.getTwaControlState();
        assertTrue(
                "NAVIGATE_NEW must bounce MULTIPLE_TASK through TestTwaLauncherActivity",
                state.getBoolean(TwaTestContracts.KEY_LAST_WAS_MULTIPLE_TASK));
        assertTrue(
                "Dynamic session ID must be allocated >= 1000",
                state.getInt(TwaTestContracts.KEY_LAST_SESSION_ID) >= 1000);
    }

    @Test
    @LargeTest
    public void testThreeUidFileHandlingReadWriteAndDeniedPermissions() throws Exception {
        Context context = ApplicationProvider.getApplicationContext();
        Uri thirdPartyReadUri = TwaCujTestRule.buildThirdPartyUri("ro.txt");
        Uri thirdPartyWriteUri = TwaCujTestRule.buildThirdPartyUri("rw.txt");

        // Chrome must NOT be able to read the third-party app's non-exported ContentProvider
        // directly.
        ContentResolver resolver = context.getContentResolver();
        try (InputStream ignored = resolver.openInputStream(thirdPartyReadUri)) {
            fail(
                    "Expected SecurityException opening non-exported third-party provider from"
                            + " Chrome");
        } catch (SecurityException expected) {
            // Expected isolation failure.
        }

        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String inspectFileScript =
                "window.__inspectFile = async function(newText) {  if (!window.__files.length) {"
                    + " window.__opResult = {count: 0}; return; }  const handle ="
                    + " window.__files[0];  const initialText = await (await"
                    + " handle.getFile()).text();  let writeStatus = 'NOT_ATTEMPTED';  let"
                    + " afterWriteText = null;  if (newText !== null) {    try {      const"
                    + " writable = await handle.createWritable();      await"
                    + " writable.write(newText);      await writable.close();      writeStatus ="
                    + " 'WRITABLE';      afterWriteText = await (await handle.getFile()).text();   "
                    + " } catch (e) {      writeStatus = 'DENIED:' + e.name;    }  } "
                    + " window.__opResult = {    count: window.__files.length,    initialText:"
                    + " initialText,    writeStatus: writeStatus,    afterWriteText: afterWriteText"
                    + "  };};";
        String fileEditorHtml =
                TwaCujTestRule.buildLaunchQueueHtml("file-editor", inspectFileScript);
        String editorUrl = webServer.setHtmlResponse("/editor.html", fileEditorHtml);
        webServer.setHtmlResponse("/editor.html?mode=ro", fileEditorHtml);
        webServer.setHtmlResponse("/editor.html?mode=rw", fileEditorHtml);
        webServer.setHtmlResponse("/editor.html?mode=denied", fileEditorHtml);

        // 1. Read-only three-UID launch (third-party app -> TWA client app -> Chrome).
        Bundle forwardExtrasRo = new Bundle();
        forwardExtrasRo.putString(TwaTestContracts.EXTRA_LAUNCH_URL, editorUrl + "?mode=ro");
        forwardExtrasRo.putInt(TwaTestContracts.EXTRA_SESSION_ID, 21);
        forwardExtrasRo.putInt(
                TwaTestContracts.EXTRA_CLIENT_MODE, LaunchHandlerClientMode.NAVIGATE_EXISTING);
        ArrayList<Uri> roList = new ArrayList<>(Collections.singletonList(thirdPartyReadUri));
        forwardExtrasRo.putParcelableArrayList(TwaTestContracts.EXTRA_FILE_URIS, roList);
        forwardExtrasRo.putInt(
                TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS,
                Intent.FLAG_GRANT_READ_URI_PERMISSION);

        Intent tpReadIntent =
                TwaCujTestRule.createThirdPartyForwardIntent(
                        Intent.ACTION_VIEW,
                        Collections.singletonList("ro.txt"),
                        Collections.singletonList("secret-ro-data"),
                        roList,
                        forwardExtrasRo,
                        /* resetFiles= */ true,
                        /* omitGrant= */ false,
                        /* grantWrite= */ false);
        CustomTabActivity activity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        tpReadIntent, Collections.emptySet(), "mode=ro");
        TwaCujTestRule.waitForVerifiedTwa(activity);

        WebContents wcRo = TwaCujTestRule.requireWebContents(activity);
        TwaCujTestRule.waitForLaunchConsumerReady(wcRo);
        JSONObject roObj =
                TwaCujTestRule.runAsyncJsOp(wcRo, "window.__inspectFile(\"attempted-write\");");
        assertEquals(1, roObj.getInt("count"));
        assertEquals("secret-ro-data", roObj.getString("initialText"));
        assertTrue(
                "Expected read-only denial, got " + roObj,
                roObj.getString("writeStatus").startsWith("DENIED:"));
        ApplicationTestUtils.finishActivity(activity);

        // 2. Read-and-write three-UID launch (third-party app -> TWA client app -> Chrome) writes
        // back through IPC.
        Bundle forwardExtrasRw = new Bundle();
        forwardExtrasRw.putString(TwaTestContracts.EXTRA_LAUNCH_URL, editorUrl + "?mode=rw");
        forwardExtrasRw.putInt(TwaTestContracts.EXTRA_SESSION_ID, 23);
        ArrayList<Uri> rwList = new ArrayList<>(Collections.singletonList(thirdPartyWriteUri));
        forwardExtrasRw.putParcelableArrayList(TwaTestContracts.EXTRA_FILE_URIS, rwList);
        forwardExtrasRw.putInt(
                TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS,
                Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);

        Intent tpWriteIntent =
                TwaCujTestRule.createThirdPartyForwardIntent(
                        Intent.ACTION_VIEW,
                        Collections.singletonList("rw.txt"),
                        Collections.singletonList("before-edit"),
                        rwList,
                        forwardExtrasRw,
                        /* resetFiles= */ false,
                        /* omitGrant= */ false,
                        /* grantWrite= */ true);
        CustomTabActivity rwActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        tpWriteIntent, Collections.emptySet(), "mode=rw");
        TwaCujTestRule.waitForVerifiedTwa(rwActivity);

        WebContents wcRw = TwaCujTestRule.requireWebContents(rwActivity);
        TwaCujTestRule.waitForLaunchConsumerReady(wcRw);
        JSONObject rwObj =
                TwaCujTestRule.runAsyncJsOp(wcRw, "window.__inspectFile(\"after-edit-from-twa\");");
        assertEquals(1, rwObj.getInt("count"));
        assertEquals("before-edit", rwObj.getString("initialText"));
        assertEquals("WRITABLE", rwObj.getString("writeStatus"));
        assertEquals("after-edit-from-twa", rwObj.getString("afterWriteText"));
        ApplicationTestUtils.finishActivity(rwActivity);

        // 3. Three-UID confused-deputy boundary: Chrome holds OS read permission for
        // secret_fh.txt while the TWA client app does not -> Chrome still strips file handles.
        Uri secretFhUri = TwaCujTestRule.buildThirdPartyUri("secret_fh.txt");
        ArrayList<Uri> secretFhList = new ArrayList<>(Collections.singletonList(secretFhUri));
        Bundle forwardExtrasDenied = new Bundle();
        forwardExtrasDenied.putString(
                TwaTestContracts.EXTRA_LAUNCH_URL, editorUrl + "?mode=denied");
        forwardExtrasDenied.putInt(TwaTestContracts.EXTRA_SESSION_ID, 24);
        forwardExtrasDenied.putParcelableArrayList(TwaTestContracts.EXTRA_FILE_URIS, secretFhList);
        forwardExtrasDenied.putInt(TwaTestContracts.EXTRA_CLIP_DATA_GRANT_FLAGS, 0);

        Intent tpDeniedIntent =
                TwaCujTestRule.createThirdPartyForwardIntent(
                        Intent.ACTION_VIEW,
                        Collections.singletonList("secret_fh.txt"),
                        Collections.singletonList("secret-fh-bytes"),
                        secretFhList,
                        forwardExtrasDenied,
                        /* resetFiles= */ false,
                        /* omitGrant= */ true,
                        /* grantWrite= */ false);
        tpDeniedIntent.putExtra(TwaTestContracts.TP_EXTRA_GRANT_READ_TO_CHROME_ONLY, true);
        mTwaRule.trackChromeGrantedUris(secretFhUri);

        CustomTabActivity deniedActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        tpDeniedIntent, Collections.emptySet(), "mode=denied");
        try {
            TwaCujTestRule.waitForVerifiedTwa(deniedActivity);
            // Prove Chrome genuinely holds OS read permission while the TWA client app did not.
            assertEquals("secret-fh-bytes", TwaCujTestRule.readUriContent(context, secretFhUri));

            WebContents wcDenied = TwaCujTestRule.requireWebContents(deniedActivity);
            TwaCujTestRule.waitForLaunchConsumerReady(wcDenied);
            JSONObject deniedObj =
                    TwaCujTestRule.runAsyncJsOp(wcDenied, "window.__inspectFile(null);");
            assertEquals(0, deniedObj.getInt("count"));
        } finally {
            ApplicationTestUtils.finishActivity(deniedActivity);
            mTwaRule.revokeThirdPartyChromeGrantsAndVerify(context, secretFhUri);
        }
    }

    @Test
    @LargeTest
    public void testThreeUidWebShareTargetMultipartPostAndDeniedGrant() throws Exception {
        ConcurrentHttpsTestServer webServer = mTwaRule.requireWebServer();
        String bootstrapUrl =
                webServer.setHtmlResponse(
                        "/bootstrap.html", "<!doctype html><html><body>bootstrap</body></html>");
        String shareActionUrl =
                webServer.setHtmlResponse(
                        "/share-target", "<!doctype html><html><body>share-received</body></html>");
        String deniedShareActionUrl =
                webServer.setHtmlResponse(
                        "/share-target-denied",
                        "<!doctype html><html><body>share-denied-check</body></html>");

        ShareTarget shareTarget =
                TwaCujTestRule.buildMultipartPostShareTarget(shareActionUrl, "shared_files");
        Bundle config = new Bundle();
        config.putString(TwaTestContracts.KEY_BOOTSTRAP_URL, bootstrapUrl);
        config.putBundle(TwaTestContracts.KEY_SHARE_TARGET, shareTarget.toBundle());
        TwaCujTestRule.configureTwaControl(config);

        // 1. Authorized three-UID multipart share (third-party app -> TWA client app -> Chrome)
        // -> POST /share-target.
        Uri sharedFileUri = TwaCujTestRule.buildThirdPartyUri("attachment.txt");
        Bundle forwardExtras = new Bundle();
        forwardExtras.putInt(TwaTestContracts.EXTRA_SESSION_ID, 31);
        Intent shareIntent =
                TwaCujTestRule.createThirdPartyForwardIntent(
                        Intent.ACTION_SEND,
                        Collections.singletonList("attachment.txt"),
                        Collections.singletonList("3-uid-share-payload-991"),
                        Collections.singletonList(sharedFileUri),
                        forwardExtras,
                        /* resetFiles= */ true,
                        /* omitGrant= */ false,
                        /* grantWrite= */ false);
        shareIntent.putExtra(Intent.EXTRA_SUBJECT, "Hello Share Title");
        shareIntent.putExtra(Intent.EXTRA_TEXT, "Hello Share Body");

        CustomTabActivity shareActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        shareIntent, Collections.emptySet(), "/share-target");
        TwaCujTestRule.waitForVerifiedTwa(shareActivity);

        String postBody = mTwaRule.waitForPostRequestBody("/share-target");
        assertTrue("POST body missing title:\n" + postBody, postBody.contains("Hello Share Title"));
        assertTrue("POST body missing text:\n" + postBody, postBody.contains("Hello Share Body"));
        assertTrue(
                "POST body missing form field shared_files:\n" + postBody,
                postBody.contains("name=\"shared_files\""));
        assertTrue(
                "POST body missing uploaded file bytes:\n" + postBody,
                postBody.contains("3-uid-share-payload-991"));
        ApplicationTestUtils.finishActivity(shareActivity);

        // 2. Denied/omitted grant share: the third-party app grants Chrome directly while
        // omitting any grant to the TWA client app, and the TWA client app skips the ClipData
        // grant -> Chrome must NOT upload the third-party app's unauthorized private file bytes.
        ShareTarget deniedShareTarget =
                TwaCujTestRule.buildMultipartPostShareTarget(deniedShareActionUrl, "shared_files");
        Bundle deniedConfig = new Bundle();
        deniedConfig.putString(TwaTestContracts.KEY_BOOTSTRAP_URL, bootstrapUrl);
        deniedConfig.putBundle(TwaTestContracts.KEY_SHARE_TARGET, deniedShareTarget.toBundle());
        TwaCujTestRule.configureTwaControl(deniedConfig);

        Uri secretUri = TwaCujTestRule.buildThirdPartyUri("secret_ungranted.txt");
        Bundle deniedForwardExtras = new Bundle();
        deniedForwardExtras.putInt(TwaTestContracts.EXTRA_SESSION_ID, 32);
        deniedForwardExtras.putBoolean(TwaTestContracts.EXTRA_SKIP_SHARE_CLIP_GRANT, true);
        deniedForwardExtras.putString(TwaTestContracts.EXTRA_LAUNCH_URL, bootstrapUrl);
        deniedForwardExtras.putBundle(
                TwaTestContracts.EXTRA_SHARE_TARGET_BUNDLE, deniedShareTarget.toBundle());
        deniedForwardExtras.putBundle(
                TwaTestContracts.EXTRA_SHARE_DATA_BUNDLE,
                new ShareData(
                                "Denied Share Title",
                                "Denied Share Body",
                                new ArrayList<>(Collections.singletonList(secretUri)))
                        .toBundle());
        // Dispatch via ACTION_VIEW (not ACTION_SEND) so Android does not auto-migrate EXTRA_STREAM
        // into a URI read grant to the TWA client app when the third-party app intentionally
        // omits grants.
        Intent deniedShareIntent =
                TwaCujTestRule.createThirdPartyForwardIntent(
                        Intent.ACTION_VIEW,
                        Collections.singletonList("secret_ungranted.txt"),
                        Collections.singletonList("forbidden-share-bytes-777"),
                        Collections.singletonList(secretUri),
                        deniedForwardExtras,
                        /* resetFiles= */ false,
                        /* omitGrant= */ true,
                        /* grantWrite= */ false);
        deniedShareIntent.putExtra(TwaTestContracts.TP_EXTRA_GRANT_READ_TO_CHROME_ONLY, true);
        mTwaRule.trackChromeGrantedUris(secretUri);

        Context context = ApplicationProvider.getApplicationContext();
        CustomTabActivity deniedActivity =
                TwaCujTestRule.launchIntentAndWaitForActivity(
                        deniedShareIntent, Collections.emptySet(), TwaCujTestRule.HOST_EXAMPLE);
        try {
            // Prove Chrome genuinely holds OS read permission while the TWA client app did not.
            assertEquals(
                    "forbidden-share-bytes-777", TwaCujTestRule.readUriContent(context, secretUri));

            String deniedBody = mTwaRule.waitForPostRequestBody("/share-target-denied");
            TwaCujTestRule.waitForVerifiedTwa(deniedActivity);
            assertTrue(
                    "Denied share POST missing Denied Share Body:\n" + deniedBody,
                    deniedBody.contains("Denied Share Body"));
            assertFalse(
                    "Unauthorized file payload leaked:\n" + deniedBody,
                    deniedBody.contains("forbidden-share-bytes-777"));
            assertFalse(
                    "Unauthorized filename leaked:\n" + deniedBody,
                    deniedBody.contains("secret_ungranted.txt"));
        } finally {
            ApplicationTestUtils.finishActivity(deniedActivity);
            mTwaRule.revokeThirdPartyChromeGrantsAndVerify(context, secretUri);
        }
    }
}
