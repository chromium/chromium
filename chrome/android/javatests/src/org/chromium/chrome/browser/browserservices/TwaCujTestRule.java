// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.browserservices;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import android.app.Activity;
import android.content.ComponentName;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.util.Pair;
import android.view.View;

import androidx.browser.trusted.sharing.ShareTarget;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.runner.lifecycle.Stage;

import org.hamcrest.Matchers;
import org.json.JSONException;
import org.json.JSONObject;
import org.junit.rules.ExternalResource;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.FileUtils;
import org.chromium.base.PackageUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.WarmupManager;
import org.chromium.chrome.browser.app.tabmodel.TabModelOrchestrator;
import org.chromium.chrome.browser.browserservices.ui.controller.CurrentPageVerifier;
import org.chromium.chrome.browser.browserservices.ui.controller.CurrentPageVerifier.VerificationStatus;
import org.chromium.chrome.browser.browserservices.verification.ChromeOriginVerifier;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.webapps.WebappRegistry;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.twa.test.TwaTestContracts;

import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicReference;

/**
 * Shared JUnit {@link ExternalResource} managing the local {@link ConcurrentHttpsTestServer},
 * cross-UID control/grant state, and common verification/DOM helpers for TWA CUJ E2E tests across
 * three distinct Android apps/UIDs:
 *
 * <ul>
 *   <li>Chrome ({@code org.chromium.chrome.tests}, instrumentation target under test)
 *   <li>The TWA client app ({@code org.chromium.twa.test}, {@code JavatestsTwa.apk})
 *   <li>A third-party app ({@code org.chromium.twa.thirdparty}, {@code JavatestsTwaThirdParty.apk})
 * </ul>
 */
@NullMarked
public final class TwaCujTestRule extends ExternalResource {
    public static final String HOST_EXAMPLE = "twa-test.example.com";
    public static final String HOST_OUT_OF_SCOPE = "outofscope.example.net";
    public static final long TIMEOUT_MS = 20000L;
    public static final long SHARE_TIMEOUT_MS = 25000L;

    private final Set<Uri> mChromeGrantedThirdPartyUris = new HashSet<>();
    private @Nullable ConcurrentHttpsTestServer mWebServer;

    @Override
    protected void before() throws Throwable {
        LibraryLoader.getInstance().ensureInitialized();
        finishAllRunningActivities();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ChromeOriginVerifier.clearCachedVerificationsForTesting();
                    InstalledWebappDataRegister.removePackage(TwaTestContracts.TWA_PACKAGE);
                    WebappRegistry.getInstance().getPermissionStore().clearForTesting();
                });

        mChromeGrantedThirdPartyUris.clear();
        mWebServer = ConcurrentHttpsTestServer.startSsl(HOST_EXAMPLE);
        try {
            serveAssetLinksForTwa(mWebServer);
            callTwaControl(TwaTestContracts.METHOD_RESET, null);
        } catch (Throwable t) {
            mWebServer.shutdown();
            mWebServer = null;
            throw t;
        }
    }

    @Override
    protected void after() {
        @Nullable Throwable firstFailure = null;
        try {
            callTwaControl(TwaTestContracts.METHOD_RESET, null);
        } catch (Throwable t) {
            firstFailure = recordCleanupFailure(firstFailure, t);
        }

        try {
            if (!mChromeGrantedThirdPartyUris.isEmpty()) {
                try {
                    revokeThirdPartyChromeGrantsAndVerify(
                            ApplicationProvider.getApplicationContext(),
                            mChromeGrantedThirdPartyUris.toArray(new Uri[0]));
                } finally {
                    mChromeGrantedThirdPartyUris.clear();
                }
            }
        } catch (Throwable t) {
            firstFailure = recordCleanupFailure(firstFailure, t);
        }

        try {
            finishAllRunningActivities();
        } catch (Throwable t) {
            firstFailure = recordCleanupFailure(firstFailure, t);
        }

        try {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        WarmupManager.getInstance().destroySpareTab();
                        ChromeOriginVerifier.clearCachedVerificationsForTesting();
                        InstalledWebappDataRegister.removePackage(TwaTestContracts.TWA_PACKAGE);
                        WebappRegistry.getInstance().getPermissionStore().clearForTesting();
                    });
        } catch (Throwable t) {
            firstFailure = recordCleanupFailure(firstFailure, t);
        }

        try {
            if (mWebServer != null) {
                mWebServer.shutdown();
                mWebServer = null;
            }
        } catch (Throwable t) {
            firstFailure = recordCleanupFailure(firstFailure, t);
        }

        if (firstFailure instanceof RuntimeException re) {
            throw re;
        }
        if (firstFailure instanceof Error err) {
            throw err;
        }
        if (firstFailure != null) {
            throw new RuntimeException("Cleanup failed in TwaCujTestRule", firstFailure);
        }
    }

    private static Throwable recordCleanupFailure(
            @Nullable Throwable firstFailure, Throwable next) {
        if (firstFailure == null) {
            return next;
        }
        firstFailure.addSuppressed(next);
        return firstFailure;
    }

    public ConcurrentHttpsTestServer requireWebServer() {
        ConcurrentHttpsTestServer webServer = mWebServer;
        assertNotNull("ConcurrentHttpsTestServer must be initialized in before()", webServer);
        return webServer;
    }

    public static void serveAssetLinksForTwa(ConcurrentHttpsTestServer webServer) {
        List<String> fingerprints =
                PackageUtils.getCertificateSHA256FingerprintForPackage(
                        TwaTestContracts.TWA_PACKAGE);
        assertNotNull(
                "Expected SHA-256 fingerprint for " + TwaTestContracts.TWA_PACKAGE, fingerprints);
        assertFalse(fingerprints.isEmpty());
        String json =
                "[{"
                        + "\"relation\":[\"delegate_permission/common.handle_all_urls\"],"
                        + "\"target\":{"
                        + "\"namespace\":\"android_app\","
                        + "\"package_name\":\""
                        + TwaTestContracts.TWA_PACKAGE
                        + "\","
                        + "\"sha256_cert_fingerprints\":[\""
                        + fingerprints.get(0)
                        + "\"]"
                        + "}"
                        + "}]";
        webServer.setResponse(
                "/.well-known/assetlinks.json",
                json,
                Collections.singletonList(Pair.create("Content-Type", "application/json")));
    }

    public static String urlWithHost(String url, String host) {
        Uri parsed = Uri.parse(url);
        int port = parsed.getPort();
        String authority = port != -1 ? host + ":" + port : host;
        return parsed.buildUpon().encodedAuthority(authority).toString();
    }

    public static @Nullable Bundle callTwaControl(String method, @Nullable Bundle extras) {
        ContentResolver resolver = ApplicationProvider.getApplicationContext().getContentResolver();
        Uri controlUri = Uri.parse("content://" + TwaTestContracts.TWA_CONTROL_AUTHORITY);
        return resolver.call(controlUri, method, null, extras);
    }

    public static Bundle getTwaControlState() {
        Bundle state = callTwaControl(TwaTestContracts.METHOD_GET_STATE, null);
        assertNotNull("Expected non-null Bundle from TestTwaControlProvider get_state", state);
        return state;
    }

    public static void configureTwaControl(Bundle config) {
        callTwaControl(TwaTestContracts.METHOD_CONFIGURE, config);
    }

    public static Intent createTwaLaunchIntent(String launchUrl, int sessionId) {
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setComponent(
                new ComponentName(
                        TwaTestContracts.TWA_PACKAGE, TwaTestContracts.TWA_LAUNCHER_ACTIVITY));
        intent.putExtra(TwaTestContracts.EXTRA_LAUNCH_URL, launchUrl);
        intent.putExtra(TwaTestContracts.EXTRA_SESSION_ID, sessionId);
        intent.putExtra(TwaTestContracts.EXTRA_FROM_TEST_HARNESS, true);
        return intent;
    }

    public static Intent createThirdPartyForwardIntent(
            String forwardAction,
            List<String> seedNames,
            List<String> seedContents,
            List<Uri> forwardUris,
            Bundle forwardExtras,
            boolean resetFiles,
            boolean omitGrant,
            boolean grantWrite) {
        Intent intent = new Intent(Intent.ACTION_MAIN);
        intent.setComponent(
                new ComponentName(
                        TwaTestContracts.THIRD_PARTY_PACKAGE,
                        TwaTestContracts.THIRD_PARTY_SHARE_ACTIVITY));
        intent.putExtra(TwaTestContracts.TP_EXTRA_RESET_FILES, resetFiles);
        if (!seedNames.isEmpty()) {
            intent.putStringArrayListExtra(
                    TwaTestContracts.TP_EXTRA_SEED_FILE_NAMES, new ArrayList<>(seedNames));
            intent.putStringArrayListExtra(
                    TwaTestContracts.TP_EXTRA_SEED_FILE_CONTENTS, new ArrayList<>(seedContents));
        }
        intent.putExtra(TwaTestContracts.TP_EXTRA_FORWARD_ACTION, forwardAction);
        intent.putParcelableArrayListExtra(
                TwaTestContracts.TP_EXTRA_FORWARD_URIS, new ArrayList<>(forwardUris));
        intent.putExtra(TwaTestContracts.TP_EXTRA_FORWARD_EXTRAS, forwardExtras);
        intent.putExtra(TwaTestContracts.TP_EXTRA_OMIT_GRANT, omitGrant);
        intent.putExtra(TwaTestContracts.TP_EXTRA_GRANT_WRITE, grantWrite);
        return intent;
    }

    public static void launchCrossUidIntent(Intent intent) {
        Context context = ApplicationProvider.getApplicationContext();
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_MULTIPLE_TASK);
        context.startActivity(intent);
    }

    public static CustomTabActivity launchIntentAndWaitForActivity(
            Intent intent, Set<? extends Activity> ignoredActivities, String expectedUrlSubstring) {
        launchCrossUidIntent(intent);
        AtomicReference<@Nullable CustomTabActivity> found = new AtomicReference<>();
        CriteriaHelper.pollUiThread(
                () -> {
                    for (Activity activity : ApplicationStatus.getRunningActivities()) {
                        if (!(activity instanceof CustomTabActivity cta)) continue;
                        if (ignoredActivities.contains(cta)) continue;
                        if (ApplicationStatus.getStateForActivity(cta) != ActivityState.RESUMED) {
                            continue;
                        }
                        Tab tab = cta.getActivityTab();
                        if (tab == null || tab.isLoading() || tab.getWebContents() == null) {
                            continue;
                        }
                        if (tab.getUrl().getSpec().contains(expectedUrlSubstring)) {
                            found.set(cta);
                            return;
                        }
                    }
                    Criteria.checkThat(found.get(), Matchers.notNullValue());
                },
                TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        CustomTabActivity result = found.get();
        assertNotNull(result);
        return result;
    }

    public static void waitForVerifiedTwa(CustomTabActivity activity) throws TimeoutException {
        TrustedWebActivityTestUtil.waitForCurrentPageVerifierToFinish(activity);
        assertEquals(Integer.valueOf(VerificationStatus.SUCCESS), getVerificationStatus(activity));
    }

    public static CustomTabActivity launchVerifiedTwa(String url, int sessionId)
            throws TimeoutException {
        CustomTabActivity activity =
                launchIntentAndWaitForActivity(
                        createTwaLaunchIntent(url, sessionId), Collections.emptySet(), url);
        waitForVerifiedTwa(activity);
        assertTrue(TrustedWebActivityTestUtil.isTrustedWebActivity(activity));
        assertToolbarVisibility(activity, View.GONE);
        return activity;
    }

    public static void assertExitedTwaMode(CustomTabActivity activity) {
        CriteriaHelper.pollUiThread(
                () -> {
                    CurrentPageVerifier.VerificationState state =
                            activity.getCurrentPageVerifier().getState();
                    Criteria.checkThat(
                            state != null ? state.status : null,
                            Matchers.is(VerificationStatus.FAILURE));
                },
                TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        assertToolbarVisibility(activity, View.VISIBLE);
    }

    public static void assertToolbarVisibility(CustomTabActivity activity, int expectedVisibility) {
        CriteriaHelper.pollUiThread(
                () -> {
                    // BaseCustomTabActivity unconditionally inflates custom_tabs_control_container.
                    View controlContainer = activity.findViewById(R.id.control_container);
                    Criteria.checkThat(controlContainer, Matchers.notNullValue());
                    if (controlContainer == null) {
                        return;
                    }
                    if (expectedVisibility == View.VISIBLE) {
                        Criteria.checkThat(
                                TrustedWebActivityTestUtil.isTrustedWebActivity(activity),
                                Matchers.is(false));
                        View toolbar = activity.findViewById(R.id.toolbar);
                        Criteria.checkThat(toolbar, Matchers.notNullValue());
                        if (toolbar == null) {
                            return;
                        }
                        Criteria.checkThat(toolbar.getVisibility(), Matchers.is(View.VISIBLE));
                        Criteria.checkThat(
                                controlContainer.getVisibility(), Matchers.is(View.VISIBLE));
                    } else {
                        Criteria.checkThat(
                                TrustedWebActivityTestUtil.isTrustedWebActivity(activity),
                                Matchers.is(true));
                        Criteria.checkThat(
                                controlContainer.getVisibility(), Matchers.not(View.VISIBLE));
                    }
                },
                TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    public static @Nullable Integer getVerificationStatus(CustomTabActivity activity) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    CurrentPageVerifier.VerificationState state =
                            activity.getCurrentPageVerifier().getState();
                    return state != null ? state.status : null;
                });
    }

    public static WebContents requireWebContents(CustomTabActivity activity) {
        Tab tab = ChromeTabUtils.getActivityTab(activity);
        assertNotNull(tab);
        WebContents wc = ThreadUtils.runOnUiThreadBlocking(tab::getWebContents);
        assertNotNull(wc);
        return wc;
    }

    public static void waitForUrlContains(CustomTabActivity activity, String substring) {
        CriteriaHelper.pollUiThread(
                () -> {
                    Tab tab = activity.getActivityTab();
                    Criteria.checkThat(tab, Matchers.notNullValue());
                    if (tab == null) {
                        return;
                    }
                    Criteria.checkThat(tab.isLoading(), Matchers.is(false));
                    Criteria.checkThat(tab.getUrl().getSpec(), Matchers.containsString(substring));
                },
                TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    public static String buildLaunchQueueHtml(String bodyHtml, String extraScript) {
        return "<!doctype html><html><body><script>"
                + "window.__launches = [];"
                + "window.__files = [];"
                + "window.__ready = false;"
                + "window.__consumerCalls = 0;"
                + "if (window.launchQueue) {"
                + "  window.launchQueue.setConsumer((params) => {"
                + "    window.__consumerCalls++;"
                + "    window.__launches.push(params.targetURL);"
                + "    window.__files = params.files || [];"
                + "    window.__ready = true;"
                + "  });"
                + "}"
                + extraScript
                + "</script>"
                + bodyHtml
                + "</body></html>";
    }

    public static void waitForJsResult(
            WebContents webContents, String jsExpression, String expectedResult) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        String raw =
                                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                        webContents, jsExpression);
                        Criteria.checkThat(raw, Matchers.is(expectedResult));
                    } catch (TimeoutException e) {
                        throw new CriteriaNotSatisfiedException(e);
                    }
                },
                TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    public static void waitForLaunchQueueCount(WebContents webContents, int expectedCount) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        String raw =
                                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                        webContents,
                                        "window.__launches ? window.__launches.length : 0");
                        Criteria.checkThat(Integer.parseInt(raw), Matchers.is(expectedCount));
                    } catch (TimeoutException | NumberFormatException e) {
                        throw new CriteriaNotSatisfiedException(e);
                    }
                },
                TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
    }

    public static void waitForLaunchConsumerReady(WebContents webContents) {
        waitForJsResult(webContents, "Boolean(window.__ready)", "true");
    }

    public static String getLaunchUrlsJson(WebContents webContents) throws TimeoutException {
        return JavaScriptUtils.executeJavaScriptAndWaitForResult(
                webContents, "JSON.stringify(window.__launches)");
    }

    public static JSONObject runAsyncJsOp(WebContents webContents, String jsInvocation)
            throws JSONException, TimeoutException {
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                webContents, "window.__opResult = null; " + jsInvocation);
        AtomicReference<String> jsonRef = new AtomicReference<>("null");
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        String res =
                                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                                        webContents, "window.__opResult");
                        Criteria.checkThat(res, Matchers.not(Matchers.is("null")));
                        jsonRef.set(res);
                    } catch (TimeoutException e) {
                        throw new CriteriaNotSatisfiedException(e);
                    }
                },
                TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        return new JSONObject(jsonRef.get());
    }

    public static ShareTarget buildMultipartPostShareTarget(
            String actionUrl, String fileFieldName) {
        return new ShareTarget(
                actionUrl,
                ShareTarget.METHOD_POST,
                ShareTarget.ENCODING_TYPE_MULTIPART,
                new ShareTarget.Params(
                        "shared_title",
                        "shared_text",
                        Collections.singletonList(
                                new ShareTarget.FileFormField(
                                        fileFieldName, Collections.singletonList("text/plain")))));
    }

    public String waitForPostRequestBody(String path) {
        ConcurrentHttpsTestServer webServer = requireWebServer();
        AtomicReference<byte @Nullable []> bodyRef = new AtomicReference<>();
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    byte @Nullable [] body = webServer.getLastRequestBody(path);
                    Criteria.checkThat(body, Matchers.notNullValue());
                    bodyRef.set(body);
                },
                SHARE_TIMEOUT_MS,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        byte @Nullable [] body = bodyRef.get();
        assertNotNull("Expected captured POST body for " + path, body);
        return new String(body, StandardCharsets.UTF_8);
    }

    public static Uri buildThirdPartyUri(String filename) {
        return Uri.parse("content://" + TwaTestContracts.THIRD_PARTY_AUTHORITY + "/" + filename);
    }

    public void trackChromeGrantedUris(Uri... uris) {
        Collections.addAll(mChromeGrantedThirdPartyUris, uris);
    }

    public void revokeThirdPartyChromeGrantsAndVerify(Context context, Uri... urisToVerify) {
        if (urisToVerify.length == 0) {
            return;
        }
        Intent revokeIntent = new Intent(Intent.ACTION_MAIN);
        revokeIntent.setComponent(
                new ComponentName(
                        TwaTestContracts.THIRD_PARTY_PACKAGE,
                        TwaTestContracts.THIRD_PARTY_SHARE_ACTIVITY));
        revokeIntent.putExtra(TwaTestContracts.TP_EXTRA_REVOKE_CHROME_GRANTS, true);
        revokeIntent.putParcelableArrayListExtra(
                TwaTestContracts.TP_EXTRA_FORWARD_URIS,
                new ArrayList<>(Arrays.asList(urisToVerify)));
        revokeIntent.putExtra(TwaTestContracts.TP_EXTRA_SKIP_FORWARD, true);
        launchCrossUidIntent(revokeIntent);
        ContentResolver resolver = context.getContentResolver();
        for (Uri uri : urisToVerify) {
            CriteriaHelper.pollInstrumentationThread(
                    () -> {
                        boolean denied = false;
                        try (InputStream ignored = resolver.openInputStream(uri)) {
                            denied = false;
                        } catch (SecurityException expected) {
                            denied = true;
                        } catch (IOException e) {
                            throw new CriteriaNotSatisfiedException(e);
                        }
                        Criteria.checkThat(denied, Matchers.is(true));
                    },
                    TIMEOUT_MS,
                    CriteriaHelper.DEFAULT_POLLING_INTERVAL);
            mChromeGrantedThirdPartyUris.remove(uri);
        }
    }

    public static String readUriContent(Context context, Uri uri) throws IOException {
        ContentResolver resolver = context.getContentResolver();
        try (InputStream in = resolver.openInputStream(uri)) {
            assertNotNull("Expected readable InputStream for " + uri, in);
            return new String(FileUtils.readStream(in), StandardCharsets.UTF_8);
        }
    }

    public static void finishAllRunningActivities() {
        List<Activity> activities =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            List<Activity> running = new ArrayList<>();
                            for (Activity activity : ApplicationStatus.getRunningActivities()) {
                                if (ApplicationStatus.getStateForActivity(activity)
                                        != ActivityState.DESTROYED) {
                                    running.add(activity);
                                }
                            }
                            if (running.isEmpty()) {
                                return running;
                            }
                            for (Activity activity : running) {
                                if (activity instanceof ChromeTabbedActivity cta) {
                                    MultiInstanceManager mim =
                                            cta.getMultiInstanceMangerForTesting();
                                    if (mim != null
                                            && mim.getCurrentInstanceId()
                                                    != MultiInstanceManager.INVALID_WINDOW_ID) {
                                        mim.closeWindows(
                                                Collections.singletonList(cta.getWindowId()),
                                                MultiInstanceManager.CloseWindowAppSource.OTHER);
                                    } else {
                                        if (!cta.isFinishing()) {
                                            cta.finishAndRemoveTask();
                                        }
                                        TabModelOrchestrator orchestrator =
                                                cta.getTabModelOrchestratorSupplier().get();
                                        if (orchestrator != null
                                                && orchestrator.areStoresInitialized()) {
                                            TabModelSelector selector =
                                                    orchestrator.getTabModelSelector();
                                            if (selector != null) {
                                                selector.commitAllTabClosures();
                                                TabClosureParams params =
                                                        TabClosureParams.closeAllTabs()
                                                                .uponExit(true)
                                                                .hideTabGroups(true)
                                                                .saveToTabRestoreService(false)
                                                                .build();
                                                selector.getModel(true)
                                                        .getTabRemover()
                                                        .closeTabs(
                                                                params, /* allowDialog= */ false);
                                                selector.getModel(false)
                                                        .getTabRemover()
                                                        .closeTabs(
                                                                params, /* allowDialog= */ false);
                                            }
                                            orchestrator.saveState();
                                        }
                                    }
                                    if (!cta.isFinishing()) {
                                        cta.finishAndRemoveTask();
                                    }
                                }
                            }
                            for (Activity activity : running) {
                                if (!(activity instanceof ChromeTabbedActivity)
                                        && !activity.isFinishing()) {
                                    activity.finishAndRemoveTask();
                                }
                            }
                            return running;
                        });
        for (Activity activity : activities) {
            ApplicationTestUtils.waitForActivityState(activity, Stage.DESTROYED);
        }
    }
}
