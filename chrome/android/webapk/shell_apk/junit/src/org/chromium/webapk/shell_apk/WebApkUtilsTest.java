// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.webapk.shell_apk;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.content.ClipData;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.net.Uri;
import android.os.BadParcelableException;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;
import android.view.View;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.components.webapk.lib.common.WebApkMetaDataKeys;
import org.chromium.webapk.lib.common.WebApkConstants;
import org.chromium.webapk.test.WebApkTestHelper;

import java.util.ArrayList;
import java.util.Arrays;

/** Tests for WebApkUtils. */
@RunWith(RobolectricTestRunner.class)
public class WebApkUtilsTest {
    protected static final String WEBAPK_PACKAGE_NAME = "org.chromium.test";

    private Context mContext;
    private ShadowPackageManager mPackageManager;

    @Before
    public void setUp() {
        mContext = RuntimeEnvironment.getApplication();
        mPackageManager = Shadows.shadowOf(mContext.getPackageManager());
    }

    /**
     * Test that MainActivity appends the start URL as a paramater if |loggedIntentUrlParam| in
     * WebAPK metadata is set and {@link intentStartUrl} is outside of the scope specified in the
     * manifest meta data.
     */
    @Test
    public void testLoggedIntentUrlParamWhenRewriteOutOfScope() {
        final String intentStartUrl = "https://maps.google.com/page?a=A";
        final String manifestStartUrl = "https://www.google.com/maps";
        final String manifestScope = "https://www.google.com";
        final String expectedRewrittenStartUrl =
                "https://www.google.com/maps?originalUrl=https%3A%2F%2Fmaps.google.com%2Fpage%3Fa%3DA";
        final String browserPackageName = "browser.support.webapks";

        Bundle bundle = new Bundle();
        bundle.putString(WebApkMetaDataKeys.START_URL, manifestStartUrl);
        bundle.putString(WebApkMetaDataKeys.SCOPE, manifestScope);
        bundle.putString(WebApkMetaDataKeys.RUNTIME_HOST, browserPackageName);
        bundle.putString(WebApkMetaDataKeys.LOGGED_INTENT_URL_PARAM, "originalUrl");

        Assert.assertEquals(
                expectedRewrittenStartUrl,
                WebApkUtils.rewriteIntentUrlIfNecessary(intentStartUrl, bundle));
    }

    /**
     * Test that MainActivity appends the start URL as a paramater if |loggedIntentUrlParam| in
     * WebAPK metadata is set and {@link intentStartUrl} is in the scope specified in the manifest
     * meta data.
     */
    @Test
    public void testLoggedIntentUrlParamWhenRewriteInScope() {
        final String intentStartUrl = "https://www.google.com/maps/search/A";
        final String manifestStartUrl = "https://www.google.com/maps?force=qVTs2FOxxTmHHo79-pwa";
        final String manifestScope = "https://www.google.com";
        final String expectedRewrittenStartUrl =
                "https://www.google.com/maps?force=qVTs2FOxxTmHHo79-pwa&intent="
                        + "https%3A%2F%2Fwww.google.com%2Fmaps%2Fsearch%2FA";
        final String browserPackageName = "browser.support.webapks";

        Bundle bundle = new Bundle();
        bundle.putString(WebApkMetaDataKeys.START_URL, manifestStartUrl);
        bundle.putString(WebApkMetaDataKeys.SCOPE, manifestScope);
        bundle.putString(WebApkMetaDataKeys.RUNTIME_HOST, browserPackageName);
        bundle.putString(WebApkMetaDataKeys.LOGGED_INTENT_URL_PARAM, "intent");

        Assert.assertEquals(
                expectedRewrittenStartUrl,
                WebApkUtils.rewriteIntentUrlIfNecessary(intentStartUrl, bundle));
    }

    /**
     * Tests that {@link WebApkUtils#isInstalled} returns false for an installed but disabled app.
     */
    @Test
    public void testReturnFalseForInstalledButDisabledApp() {
        String packageName = "com.chrome.beta";
        PackageInfo info = new PackageInfo();
        info.packageName = packageName;
        info.applicationInfo = new ApplicationInfo();
        info.applicationInfo.enabled = false;
        mPackageManager.installPackage(info);

        Assert.assertFalse(WebApkUtils.isInstalled(mContext.getPackageManager(), packageName));
    }

    // Window bar colors cannot be set when edge-to-edge is enforced (Android 16+).
    /** Test status bar is always black in Automotive devices. */
    @Test
    @Config(sdk = Build.VERSION_CODES.Q)
    public void testStatusBarBlackInAutomotive() {
        // Create an "automotive" Activity.
        mPackageManager.setSystemFeature(PackageManager.FEATURE_AUTOMOTIVE, true);
        Activity testActivity = Robolectric.buildActivity(Activity.class).setup().get();
        View rootView = testActivity.getWindow().getDecorView().getRootView();

        WebApkUtils.setStatusBarColor(testActivity, Color.RED);
        WebApkUtils.setStatusBarIconColor(rootView, false, testActivity);

        // No matter what color the status bar is being set on other form factors, it should always
        // be black on automotive devices.
        assertEquals(
                "Status bar should always be black in automotive devices.",
                Color.BLACK,
                testActivity.getWindow().getStatusBarColor());
        assertNotEquals(
                "Status bar should NOT use dark icons in automotive devices.",
                View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR,
                rootView.getSystemUiVisibility() & View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR);

        testActivity.finish();
    }

    /**
     * Tests that {@link WebApkUtils#grantUriPermissionToHostBrowserIfShare} catches {@link
     * SecurityException} when granting URI permission fails (e.g. when the sending app omits {@link
     * Intent#FLAG_GRANT_READ_URI_PERMISSION}) and continues granting permissions for remaining
     * URIs.
     */
    @Test
    public void testGrantUriPermissionToHostBrowserIfShareCatchesSecurityException() {
        Context spyContext = spy(mContext);
        Uri ungrantedUri = Uri.parse("content://com.example.provider/ungranted");
        Uri grantedUri = Uri.parse("content://com.example.provider/granted");
        doThrow(new SecurityException("No permission"))
                .when(spyContext)
                .grantUriPermission(
                        anyString(), eq(ungrantedUri), eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));

        String shareActivityClassName =
                WebApkTestHelper.getGeneratedShareTargetActivityClassName(0);
        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.START_URL, "https://pwa.rocks/");
        Bundle shareMetadata = new Bundle();
        shareMetadata.putString(WebApkMetaDataKeys.SHARE_ACTION, "https://pwa.rocks/share");
        shareMetadata.putString(WebApkMetaDataKeys.SHARE_METHOD, "POST");
        WebApkTestHelper.registerWebApkWithMetaData(
                mContext.getPackageName(), metadata, new Bundle[] {shareMetadata});

        // Test single ungranted URI in ACTION_SEND.
        Intent sendIntent = new Intent(Intent.ACTION_SEND);
        sendIntent.setComponent(
                new ComponentName(mContext.getPackageName(), shareActivityClassName));
        sendIntent.putExtra(Intent.EXTRA_STREAM, ungrantedUri);
        HostBrowserLauncherParams sendParams =
                HostBrowserLauncherParams.createForIntent(
                        spyContext,
                        sendIntent,
                        new HostBrowserUtils.PackageNameAndComponentName("com.chrome.beta"),
                        /* dialogShown= */ false,
                        /* launchTimeMs= */ -1,
                        /* splashShownTimeMs= */ -1);
        WebApkUtils.grantUriPermissionToHostBrowserIfShare(spyContext, sendParams);

        // Test multiple URIs in ACTION_SEND_MULTIPLE (including null and ungranted URI).
        Intent sendMultipleIntent = new Intent(Intent.ACTION_SEND_MULTIPLE);
        sendMultipleIntent.setComponent(
                new ComponentName(mContext.getPackageName(), shareActivityClassName));
        ArrayList<Uri> streamUris = new ArrayList<>(Arrays.asList(null, ungrantedUri, grantedUri));
        sendMultipleIntent.putParcelableArrayListExtra(Intent.EXTRA_STREAM, streamUris);
        HostBrowserLauncherParams sendMultipleParams =
                HostBrowserLauncherParams.createForIntent(
                        spyContext,
                        sendMultipleIntent,
                        new HostBrowserUtils.PackageNameAndComponentName("com.chrome.beta"),
                        /* dialogShown= */ false,
                        /* launchTimeMs= */ -1,
                        /* splashShownTimeMs= */ -1);
        WebApkUtils.grantUriPermissionToHostBrowserIfShare(spyContext, sendMultipleParams);

        verify(spyContext)
                .grantUriPermission(
                        eq("com.chrome.beta"),
                        eq(grantedUri),
                        eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));
    }

    /** Also drops duplicates and nulls. */
    @Test
    public void testGetReadableSharedUrisFiltersUnreadable() {
        Context spyContext = spy(mContext);
        Uri readable = Uri.parse("content://com.example.provider/readable");
        Uri unreadable = Uri.parse("content://com.example.provider/unreadable");
        doReturn(PackageManager.PERMISSION_GRANTED)
                .when(spyContext)
                .checkUriPermission(
                        eq(readable),
                        eq(Process.myPid()),
                        eq(Process.myUid()),
                        eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));
        doReturn(PackageManager.PERMISSION_DENIED)
                .when(spyContext)
                .checkUriPermission(
                        eq(unreadable),
                        eq(Process.myPid()),
                        eq(Process.myUid()),
                        eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));

        Intent intent = new Intent(Intent.ACTION_SEND_MULTIPLE);
        intent.putParcelableArrayListExtra(
                Intent.EXTRA_STREAM,
                new ArrayList<>(Arrays.asList(null, readable, unreadable, readable)));

        assertEquals(
                Arrays.asList(readable), WebApkUtils.getReadableSharedUris(spyContext, intent));
    }

    @Test
    public void testGetReadableSharedUrisSingleStream() {
        Context spyContext = spy(mContext);
        Uri readable = Uri.parse("content://com.example.provider/readable");
        doReturn(PackageManager.PERMISSION_GRANTED)
                .when(spyContext)
                .checkUriPermission(
                        eq(readable),
                        eq(Process.myPid()),
                        eq(Process.myUid()),
                        eq(Intent.FLAG_GRANT_READ_URI_PERMISSION));

        Intent intent = new Intent(Intent.ACTION_SEND);
        intent.putExtra(Intent.EXTRA_STREAM, readable);

        assertEquals(
                Arrays.asList(readable), WebApkUtils.getReadableSharedUris(spyContext, intent));
    }

    @Test
    public void testAttachAndDetachUrisWithReadGrant() {
        Uri first = Uri.parse("content://com.example.provider/first");
        Uri second = Uri.parse("content://com.example.provider/second");
        Intent intent = new Intent();

        WebApkUtils.attachUrisWithReadGrant(intent, Arrays.asList(first, second));

        ClipData clipData = intent.getClipData();
        Assert.assertNotNull(clipData);
        assertEquals(2, clipData.getItemCount());
        assertEquals(first, clipData.getItemAt(0).getUri());
        assertEquals(second, clipData.getItemAt(1).getUri());
        Assert.assertNotEquals(0, intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION);

        WebApkUtils.detachUrisWithReadGrant(intent);

        Assert.assertNull(intent.getClipData());
        assertEquals(0, intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION);
    }

    @Test
    public void testAttachUrisWithReadGrantEmpty() {
        Intent intent = new Intent();

        WebApkUtils.attachUrisWithReadGrant(intent, new ArrayList<>());

        Assert.assertNull(intent.getClipData());
        assertEquals(0, intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION);
    }

    @Test
    public void testAttachUrisWithReadGrantSkipsNullEntries() {
        Uri first = Uri.parse("content://com.example.provider/first");
        Uri second = Uri.parse("content://com.example.provider/second");
        Intent intent = new Intent();

        WebApkUtils.attachUrisWithReadGrant(intent, Arrays.asList(null, first, null, second));

        ClipData clipData = intent.getClipData();
        Assert.assertNotNull(clipData);
        assertEquals(2, clipData.getItemCount());
        assertEquals(first, clipData.getItemAt(0).getUri());
        assertEquals(second, clipData.getItemAt(1).getUri());
        Assert.assertNotEquals(0, intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION);
    }

    @Test
    public void testAttachUrisWithReadGrantAllNull() {
        Intent intent = new Intent();

        WebApkUtils.attachUrisWithReadGrant(intent, Arrays.asList(null, null));

        Assert.assertNull(intent.getClipData());
        assertEquals(0, intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION);
    }

    @Test
    public void testIsBringToFrontIntent() {
        String action = WebApkConstants.ACTION_BRING_TO_FRONT;
        Assert.assertFalse(WebApkUtils.isBringToFrontIntent(null, null));
        Assert.assertFalse(WebApkUtils.isBringToFrontIntent(null, action));
        Assert.assertFalse(WebApkUtils.isBringToFrontIntent(new Intent(), null));

        Intent falseExtra = new Intent();
        falseExtra.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, false);
        Assert.assertFalse(WebApkUtils.isBringToFrontIntent(falseExtra, null));

        Intent validLegacy = new Intent();
        validLegacy.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true);
        Assert.assertTrue(WebApkUtils.isBringToFrontIntent(validLegacy, null));
        Assert.assertFalse(WebApkUtils.isBringToFrontIntent(validLegacy, action));

        Intent validAction = new Intent(action);
        validAction.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true);
        Assert.assertTrue(WebApkUtils.isBringToFrontIntent(validAction, action));
        Assert.assertFalse(WebApkUtils.isBringToFrontIntent(validAction, null));

        Intent withWrongAction = new Intent(Intent.ACTION_VIEW);
        withWrongAction.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true);
        Assert.assertFalse(WebApkUtils.isBringToFrontIntent(withWrongAction, null));
        Assert.assertFalse(WebApkUtils.isBringToFrontIntent(withWrongAction, action));

        Intent withData = new Intent(action);
        withData.setData(Uri.parse("https://pwa.rocks/"));
        withData.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true);
        Assert.assertFalse(WebApkUtils.isBringToFrontIntent(withData, action));

        Intent withBrowsable = new Intent(action);
        withBrowsable.addCategory(Intent.CATEGORY_BROWSABLE);
        withBrowsable.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true);
        Assert.assertFalse(WebApkUtils.isBringToFrontIntent(withBrowsable, action));

        Intent malformed =
                new Intent(action) {
                    @Override
                    public boolean getBooleanExtra(String name, boolean defaultValue) {
                        throw new BadParcelableException("malformed");
                    }
                };
        Assert.assertFalse(WebApkUtils.isBringToFrontIntent(malformed, action));
    }
}
