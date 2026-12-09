// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.webapk.shell_apk;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.util.Pair;

import org.junit.Assert;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;

import org.chromium.components.webapk.lib.common.WebApkMetaDataKeys;
import org.chromium.webapk.lib.common.WebApkConstants;
import org.chromium.webapk.shell_apk.HostBrowserUtils.PackageNameAndComponentName;
import org.chromium.webapk.shell_apk.h2o.H2OTransparentLauncherActivity;
import org.chromium.webapk.shell_apk.h2o.SplashActivity;
import org.chromium.webapk.test.WebApkTestHelper;

import java.util.ArrayList;

/** Tests for HostBrowserLauncherParams's WebShareTarget parsing. */
@RunWith(RobolectricTestRunner.class)
public class HostBrowserLauncherParamsTest {
    private static final String SHARE_ACTION = "https://www.chromium.org/wst";
    private static final String DEEP_LINK_URL = "https://www.chromium.org/page";

    /**
     * Test that {@link HostBrowserLauncherParams#createGETWebShareTargetUriString()} handles adding
     * query parameters to an action url with different path formats.
     */
    @Test
    public void testCreateWebShareTargetUriStringBasic() {
        ArrayList<Pair<String, String>> params = new ArrayList<>();
        params.add(new Pair<>("title", "mytitle"));
        params.add(new Pair<>("foo", "bar"));

        String uri =
                HostBrowserLauncherParams.createGETWebShareTargetUriString(
                        "https://www.chromium.org/wst", params);
        Assert.assertEquals("https://www.chromium.org/wst?title=mytitle&foo=bar", uri);

        uri =
                HostBrowserLauncherParams.createGETWebShareTargetUriString(
                        "https://www.chromium.org/wst/", params);
        Assert.assertEquals("https://www.chromium.org/wst/?title=mytitle&foo=bar", uri);

        uri =
                HostBrowserLauncherParams.createGETWebShareTargetUriString(
                        "https://www.chromium.org/base/wst.html", params);
        Assert.assertEquals("https://www.chromium.org/base/wst.html?title=mytitle&foo=bar", uri);

        uri =
                HostBrowserLauncherParams.createGETWebShareTargetUriString(
                        "https://www.chromium.org/base/wst.html/", params);
        Assert.assertEquals("https://www.chromium.org/base/wst.html/?title=mytitle&foo=bar", uri);
    }

    /**
     * Test that {@link HostBrowserLauncherParams#createGETWebShareTargetUriString()} skips null
     * names or values.
     */
    @Test
    public void testCreateWebShareTargetUriStringNull() {
        ArrayList<Pair<String, String>> params = new ArrayList<>();
        params.add(new Pair<>(null, "mytitle"));
        params.add(new Pair<>("foo", null));
        params.add(new Pair<>("hello", "world"));
        params.add(new Pair<>(null, null));
        // The baseUrl, shareAction and params are checked to be non-null in
        // HostBrowserLauncherParams#extractShareTarget.
        String uri =
                HostBrowserLauncherParams.createGETWebShareTargetUriString(
                        "https://www.chromium.org/wst", params);
        Assert.assertEquals("https://www.chromium.org/wst?hello=world", uri);
    }

    /**
     * Test that {@link HostBrowserLauncherParams#createGETWebShareTargetUriString()} can handle the
     * case where both values in every pair are null.
     */
    @Test
    public void testCreateWebShareTargetUriStringAllNull() {
        ArrayList<Pair<String, String>> params = new ArrayList<>();
        params.add(new Pair<>(null, null));
        params.add(new Pair<>(null, null));
        String uri =
                HostBrowserLauncherParams.createGETWebShareTargetUriString(
                        "https://www.chromium.org/wst", params);
        Assert.assertEquals("https://www.chromium.org/wst", uri);
    }

    /**
     * Test that {@link HostBrowserLauncherParams#createGETWebShareTargetUriString()} can handle the
     * cases where some keys in all pair are null.
     */
    @Test
    public void testCreateWebShareTargetUriStringAllNullWithSomeElementNotNull() {
        ArrayList<Pair<String, String>> params = new ArrayList<>();
        params.add(new Pair<>("a", null));
        params.add(new Pair<>(null, "b"));
        String uri =
                HostBrowserLauncherParams.createGETWebShareTargetUriString(
                        "https://www.chromium.org/wst", params);
        Assert.assertEquals("https://www.chromium.org/wst", uri);
    }

    /**
     * Test that {@link HostBrowserLauncherParams#createGETWebShareTargetUriString()} handles
     * replacing the query string of an action url with an existing query.
     */
    @Test
    public void testCreateWebShareTargetClearQuery() {
        ArrayList<Pair<String, String>> params = new ArrayList<>();
        params.add(new Pair<>("hello", "world"));
        params.add(new Pair<>("foobar", "baz"));
        String uri =
                HostBrowserLauncherParams.createGETWebShareTargetUriString(
                        "https://www.chromium.org/wst?a=b&c=d", params);
        Assert.assertEquals("https://www.chromium.org/wst?hello=world&foobar=baz", uri);
    }

    /**
     * Test that {@link HostBrowserLauncherParams#createGETWebShareTargetUriString()} escapes
     * characters.
     */
    @Test
    public void testCreateWebShareTargetEscaping() {
        ArrayList<Pair<String, String>> params = new ArrayList<>();
        params.add(new Pair<>("hello", "world !\"#$%&'()*+,-./0?@[\\]^_a`{}~"));
        params.add(new Pair<>("foo bar", "baz"));
        params.add(new Pair<>("a!\"#$%&'()*+,-./0?@[\\]^_a`{}~", "b"));
        String uri =
                HostBrowserLauncherParams.createGETWebShareTargetUriString(
                        "https://www.chromium.org/wst%25%20space", params);
        Assert.assertEquals(
                "https://www.chromium.org/wst%25%20space?hello=world+!%22%23%24%25%26'()*%2B%2C-.%2F0%3F%40%5B%5C%5D%5E_a%60%7B%7D~&foo+bar=baz&a!%22%23%24%25%26'()*%2B%2C-.%2F0%3F%40%5B%5C%5D%5E_a%60%7B%7D~=b",
                uri);
    }

    /**
     * Test that {@link HostBrowserLauncherParams#computeStartUrlForShareTarget()} computes the
     * correct start url for both GET and POST method.
     */
    @Test
    public void testComputeStartUrlForShareTargetMethod() {
        Intent intent = new Intent();
        Bundle metaData = new Bundle();

        String shareAction = "https://www.chromium.org/wst";
        metaData.putString(WebApkMetaDataKeys.SHARE_ACTION, shareAction);
        metaData.putString(WebApkMetaDataKeys.SHARE_METHOD, "GET");
        metaData.putString(WebApkMetaDataKeys.SHARE_PARAM_TITLE, "hello");

        intent.putExtra(Intent.EXTRA_SUBJECT, "world");

        String getUri = HostBrowserLauncherParams.computeStartUrlForShareTarget(metaData, intent);

        metaData.putString(WebApkMetaDataKeys.SHARE_METHOD, "POST");
        String postUri = HostBrowserLauncherParams.computeStartUrlForShareTarget(metaData, intent);

        Assert.assertEquals("https://www.chromium.org/wst?hello=world", getUri);
        Assert.assertEquals(shareAction, postUri);
    }

    /**
     * Test that {@link HostBrowserLauncherParams#createForIntent} ignores {@link
     * WebApkConstants#EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME} on ACTION_VIEW
     * intents.
     */
    @Test
    public void testCreateForIntentActionViewIgnoresShareTargetExtra() {
        registerWebApkWithPostShareTarget();
        String shareActivityClassName =
                WebApkTestHelper.getGeneratedShareTargetActivityClassName(0);

        Intent viewIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(DEEP_LINK_URL));
        viewIntent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                shareActivityClassName);
        H2OTransparentLauncherActivity launcherActivity =
                Robolectric.buildActivity(H2OTransparentLauncherActivity.class, viewIntent).get();
        HostBrowserLauncherParams viewParams = createForIntent(launcherActivity, viewIntent);

        Assert.assertNotNull(viewParams);
        Assert.assertNull(viewParams.getSelectedShareTargetActivityClassName());
        Assert.assertEquals(DEEP_LINK_URL, viewParams.getStartUrl());
        Assert.assertEquals(WebApkConstants.ShortcutSource.EXTERNAL_INTENT, viewParams.getSource());
    }

    /**
     * Test that {@link HostBrowserLauncherParams#createForIntent} uses the resolved component name
     * on ACTION_SEND intents and ignores a mismatched share-target extra.
     */
    @Test
    public void testCreateForIntentActionSendUsesResolvedComponent() {
        String packageName = registerWebApkWithPostShareTarget();
        String shareActivityClassName =
                WebApkTestHelper.getGeneratedShareTargetActivityClassName(0);

        Intent sendIntent = new Intent(Intent.ACTION_SEND);
        sendIntent.setComponent(new ComponentName(packageName, shareActivityClassName));
        sendIntent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                WebApkTestHelper.getGeneratedShareTargetActivityClassName(1));
        H2OTransparentLauncherActivity launcherActivity =
                Robolectric.buildActivity(H2OTransparentLauncherActivity.class, sendIntent).get();
        HostBrowserLauncherParams sendParams = createForIntent(launcherActivity, sendIntent);

        Assert.assertNotNull(sendParams);
        Assert.assertEquals(
                shareActivityClassName, sendParams.getSelectedShareTargetActivityClassName());
        Assert.assertEquals(SHARE_ACTION, sendParams.getStartUrl());
        Assert.assertEquals(
                WebApkConstants.ShortcutSource.WEBAPK_SHARE_TARGET, sendParams.getSource());
    }

    /**
     * Test that {@link HostBrowserLauncherParams#createForIntent} returns null on ACTION_SEND
     * intents without a component.
     */
    @Test
    public void testCreateForIntentActionSendWithoutComponentReturnsNull() {
        registerWebApkWithPostShareTarget();
        String shareActivityClassName =
                WebApkTestHelper.getGeneratedShareTargetActivityClassName(0);

        Intent sendWithoutComponent = new Intent(Intent.ACTION_SEND);
        sendWithoutComponent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                shareActivityClassName);
        H2OTransparentLauncherActivity launcherActivity =
                Robolectric.buildActivity(
                                H2OTransparentLauncherActivity.class, sendWithoutComponent)
                        .get();

        Assert.assertNull(createForIntent(launcherActivity, sendWithoutComponent));
    }

    /**
     * Test that {@link HostBrowserLauncherParams#createForIntent} returns null on
     * ACTION_SEND_MULTIPLE intents without a component.
     */
    @Test
    public void testCreateForIntentActionSendMultipleWithoutComponentReturnsNull() {
        registerWebApkWithPostShareTarget();
        String shareActivityClassName =
                WebApkTestHelper.getGeneratedShareTargetActivityClassName(0);

        Intent sendMultipleWithoutComponent = new Intent(Intent.ACTION_SEND_MULTIPLE);
        sendMultipleWithoutComponent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                shareActivityClassName);
        H2OTransparentLauncherActivity launcherActivity =
                Robolectric.buildActivity(
                                H2OTransparentLauncherActivity.class, sendMultipleWithoutComponent)
                        .get();

        Assert.assertNull(createForIntent(launcherActivity, sendMultipleWithoutComponent));
    }

    /**
     * Test that {@link HostBrowserLauncherParams#createForIntent} returns null on ACTION_SEND
     * intents targeting a component without share metadata.
     */
    @Test
    public void testCreateForIntentActionSendToNonShareComponentReturnsNull() {
        String packageName = registerWebApkWithPostShareTarget();
        String shareActivityClassName =
                WebApkTestHelper.getGeneratedShareTargetActivityClassName(0);

        Intent sendToNonShareComponent = new Intent(Intent.ACTION_SEND);
        sendToNonShareComponent.setComponent(
                new ComponentName(packageName, H2OTransparentLauncherActivity.class.getName()));
        sendToNonShareComponent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                shareActivityClassName);
        H2OTransparentLauncherActivity launcherActivity =
                Robolectric.buildActivity(
                                H2OTransparentLauncherActivity.class, sendToNonShareComponent)
                        .get();

        Assert.assertNull(createForIntent(launcherActivity, sendToNonShareComponent));
    }

    /**
     * Test that {@link HostBrowserLauncherParams#createForIntent} accepts {@link
     * WebApkConstants#EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME} on internal {@link
     * SplashActivity} forwards.
     */
    @Test
    public void testCreateForIntentSplashActivityAcceptsShareTargetExtra() {
        registerWebApkWithPostShareTarget();
        String shareActivityClassName =
                WebApkTestHelper.getGeneratedShareTargetActivityClassName(0);

        Intent viewIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(DEEP_LINK_URL));
        viewIntent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                shareActivityClassName);
        SplashActivity splashActivity =
                Robolectric.buildActivity(SplashActivity.class, viewIntent).get();
        HostBrowserLauncherParams splashShareParams = createForIntent(splashActivity, viewIntent);

        Assert.assertNotNull(splashShareParams);
        Assert.assertEquals(
                shareActivityClassName,
                splashShareParams.getSelectedShareTargetActivityClassName());
        Assert.assertEquals(SHARE_ACTION, splashShareParams.getStartUrl());
        Assert.assertEquals(
                WebApkConstants.ShortcutSource.WEBAPK_SHARE_TARGET, splashShareParams.getSource());
    }

    private static String registerWebApkWithPostShareTarget() {
        String packageName = RuntimeEnvironment.getApplication().getPackageName();
        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.START_URL, "https://www.chromium.org/");
        Bundle shareMetadata = new Bundle();
        shareMetadata.putString(WebApkMetaDataKeys.SHARE_ACTION, SHARE_ACTION);
        shareMetadata.putString(WebApkMetaDataKeys.SHARE_METHOD, "POST");
        WebApkTestHelper.registerWebApkWithMetaData(
                packageName, metadata, new Bundle[] {shareMetadata});
        return packageName;
    }

    private static HostBrowserLauncherParams createForIntent(Context context, Intent intent) {
        return HostBrowserLauncherParams.createForIntent(
                context,
                intent,
                new PackageNameAndComponentName("com.android.chrome"),
                /* dialogShown= */ false,
                /* launchTimeMs= */ -1,
                /* splashShownTimeMs= */ -1);
    }
}
