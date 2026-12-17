// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.webapk.shell_apk.h2o;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.webapk.shell_apk.ManageDataLauncherActivity.SITE_SETTINGS_SHORTCUT_ID;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.ActivityOptions;
import android.app.Application;
import android.content.ClipData;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.hardware.display.DisplayManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.view.Display;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mockito;
import org.robolectric.Robolectric;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowActivity;
import org.robolectric.shadows.ShadowActivityManager;
import org.robolectric.shadows.ShadowApplication;
import org.robolectric.shadows.ShadowDisplayManager;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.components.webapk.lib.common.WebApkMetaDataKeys;
import org.chromium.webapk.lib.common.WebApkConstants;
import org.chromium.webapk.shell_apk.HostBrowserUtils;
import org.chromium.webapk.shell_apk.TestBrowserInstaller;
import org.chromium.webapk.shell_apk.WebApkSharedPreferences;
import org.chromium.webapk.shell_apk.WebApkUtils;
import org.chromium.webapk.test.WebApkTestHelper;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.function.Consumer;
import java.util.stream.Collectors;

/** Tests launching WebAPK. */
@RunWith(BaseRobolectricTestRunner.class)
public final class LaunchTest {
    /** Values based on manifest specified in GN file. */
    private static final String BROWSER_PACKAGE_NAME = "com.google.android.apps.chrome";

    private static final String DEFAULT_START_URL = "https://pwa.rocks/";
    private static final String CATEGORY_LAUNCH_WEBAPK_SITE_SETTINGS =
            "androidx.browser.trusted.category.LaunchWebApkSiteSettings";

    private static String sWebApkPackageName;

    private Context mAppContext;
    private ShadowApplication mShadowApplication;
    private PackageManager mPackageManager;
    private ShadowPackageManager mShadowPackageManager;

    private final TestBrowserInstaller mTestBrowserInstaller = new TestBrowserInstaller();

    // Whether installBrowser() gives the browser a CustomTabsService which handles
    // CATEGORY_LAUNCH_WEBAPK_SITE_SETTINGS.
    private boolean mBrowserSupportsSiteSettings;

    @Before
    public void setUp() {
        mAppContext = ApplicationProvider.getApplicationContext();
        sWebApkPackageName = mAppContext.getPackageName();
        mShadowApplication = shadowOf((Application) mAppContext);
        mPackageManager = mAppContext.getPackageManager();
        mShadowPackageManager = Shadows.shadowOf(mPackageManager);
    }

    // Test launching via a deep link on Android N+.
    // Check:
    // 1) That the host browser was launched.
    // 2) Which activities were launched between the activity which handled
    // the intent and the host browser getting launched.
    @Test
    public void testDeepLink() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ false);

        final String deepLinkUrl = "https://pwa.rocks/deep.html";

        Intent launchIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(deepLinkUrl));
        launchIntent.setPackage(sWebApkPackageName);

        ArrayList<Intent> launchedIntents;
        launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ false,
                        launchIntent,
                        H2OTransparentLauncherActivity.class);
        Assert.assertEquals(5, launchedIntents.size());
        assertIntentComponentClassNameEquals(H2OMainActivity.class, launchedIntents.get(0));
        Assert.assertEquals(BROWSER_PACKAGE_NAME, launchedIntents.get(1).getPackage());
        Assert.assertNull(launchedIntents.get(1).getSelector());
        assertIntentComponentClassNameEquals(
                H2OTransparentLauncherActivity.class, launchedIntents.get(2));
        assertIntentComponentClassNameEquals(SplashActivity.class, launchedIntents.get(3));
        assertIntentIsForBrowserLaunch(launchedIntents.get(4), deepLinkUrl);
        assertOnlyEnabledMainIntentHandler(H2OOpaqueMainActivity.class);

        launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ true,
                        launchIntent,
                        H2OTransparentLauncherActivity.class);
        Assert.assertEquals(2, launchedIntents.size());
        assertIntentComponentClassNameEquals(SplashActivity.class, launchedIntents.get(0));
        assertIntentIsForBrowserLaunch(launchedIntents.get(1), deepLinkUrl);
        assertOnlyEnabledMainIntentHandler(H2OOpaqueMainActivity.class);
    }

    // Test launching via a deep link on Android N+ for an unbound WebAPK.
    // Check:
    // 1) That the host browser was launched.
    // 2) Which activities were launched between the activity which handled
    // the intent and the host browser getting launched.
    @Test
    public void testUnboundDeepLink() {
        registerWebApkWithoutHostBrowser(/* isArcChromeOs= */ false);

        final String deepLinkUrl = "https://pwa.rocks/deep.html";

        Intent launchIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(deepLinkUrl));
        launchIntent.setPackage(sWebApkPackageName);

        ArrayList<Intent> launchedIntents;
        launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ false,
                        launchIntent,
                        H2OTransparentLauncherActivity.class);
        Assert.assertEquals(5, launchedIntents.size());
        assertIntentComponentClassNameEquals(H2OMainActivity.class, launchedIntents.get(0));
        Assert.assertEquals(
                BROWSER_PACKAGE_NAME, launchedIntents.get(1).getComponent().getPackageName());
        assertIntentHasBrowserSelector(launchedIntents.get(1));
        assertIntentComponentClassNameEquals(
                H2OTransparentLauncherActivity.class, launchedIntents.get(2));
        assertIntentComponentClassNameEquals(SplashActivity.class, launchedIntents.get(3));
        assertIntentIsForBrowserLaunchWithViewAction(launchedIntents.get(4), deepLinkUrl);
        assertOnlyEnabledMainIntentHandler(H2OOpaqueMainActivity.class);

        launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ true,
                        launchIntent,
                        H2OTransparentLauncherActivity.class);
        Assert.assertEquals(2, launchedIntents.size());
        assertIntentComponentClassNameEquals(SplashActivity.class, launchedIntents.get(0));
        assertIntentIsForBrowserLaunchWithViewAction(launchedIntents.get(1), deepLinkUrl);
        assertOnlyEnabledMainIntentHandler(H2OOpaqueMainActivity.class);
    }

    /** Test that the host browser is launched as a result of a main launch intent. */
    @Test
    public void testMainIntent() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ false);

        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);

        ArrayList<Intent> launchedIntents;
        launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ false,
                        launchIntent,
                        H2OMainActivity.class);
        Assert.assertEquals(4, launchedIntents.size());
        Assert.assertEquals(BROWSER_PACKAGE_NAME, launchedIntents.get(0).getPackage());
        Assert.assertNull(launchedIntents.get(0).getSelector());
        assertIntentComponentClassNameEquals(
                H2OTransparentLauncherActivity.class, launchedIntents.get(1));
        assertIntentComponentClassNameEquals(SplashActivity.class, launchedIntents.get(2));
        assertIntentIsForBrowserLaunch(launchedIntents.get(3), DEFAULT_START_URL);
        assertOnlyEnabledMainIntentHandler(H2OOpaqueMainActivity.class);

        launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ true,
                        launchIntent,
                        H2OOpaqueMainActivity.class);
        Assert.assertEquals(2, launchedIntents.size());
        assertIntentComponentClassNameEquals(SplashActivity.class, launchedIntents.get(0));
        assertIntentIsForBrowserLaunch(launchedIntents.get(1), DEFAULT_START_URL);
        assertOnlyEnabledMainIntentHandler(H2OOpaqueMainActivity.class);
    }

    /**
     * Test that the default browser is launched as a result of a main launch intent on an unbound
     * WebAPK.
     */
    @Test
    public void testUnboundMainIntent() {
        registerWebApkWithoutHostBrowser(/* isArcChromeOs= */ false);

        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);

        ArrayList<Intent> launchedIntents;
        launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ false,
                        launchIntent,
                        H2OMainActivity.class);
        Assert.assertEquals(4, launchedIntents.size());
        Assert.assertEquals(
                BROWSER_PACKAGE_NAME, launchedIntents.get(0).getComponent().getPackageName());
        assertIntentHasBrowserSelector(launchedIntents.get(0));
        assertIntentComponentClassNameEquals(
                H2OTransparentLauncherActivity.class, launchedIntents.get(1));
        assertIntentComponentClassNameEquals(SplashActivity.class, launchedIntents.get(2));
        assertIntentIsForBrowserLaunchWithViewAction(launchedIntents.get(3), DEFAULT_START_URL);
        assertOnlyEnabledMainIntentHandler(H2OOpaqueMainActivity.class);

        launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ true,
                        launchIntent,
                        H2OOpaqueMainActivity.class);
        Assert.assertEquals(2, launchedIntents.size());
        assertIntentComponentClassNameEquals(SplashActivity.class, launchedIntents.get(0));
        assertIntentIsForBrowserLaunchWithViewAction(launchedIntents.get(1), DEFAULT_START_URL);
        assertOnlyEnabledMainIntentHandler(H2OOpaqueMainActivity.class);
    }

    /**
     * Tests that the target share activity is propagated to the host browser launch intent in the
     * scenario where there are several hops between the share intent getting handled and the
     * browser getting launched.
     */
    @Test
    public void testTargetShareActivityPreserved() {
        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.START_URL, DEFAULT_START_URL);
        Bundle[] shareMetadata = new Bundle[2];
        for (int i = 0; i < shareMetadata.length; ++i) {
            shareMetadata[i] = new Bundle();
            shareMetadata[i].putString(WebApkMetaDataKeys.SHARE_ACTION, "https://pwa.rocks/share");
        }
        WebApkTestHelper.registerWebApkWithMetaData(sWebApkPackageName, metadata, shareMetadata);

        final String shareActivityClassName =
                WebApkTestHelper.getGeneratedShareTargetActivityClassName(1);
        Intent launchIntent = new Intent(Intent.ACTION_SEND);
        launchIntent.setComponent(new ComponentName(sWebApkPackageName, shareActivityClassName));
        launchIntent.putExtra(Intent.EXTRA_TEXT, "subject_value");

        ArrayList<Intent> launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ true,
                        launchIntent,
                        H2OTransparentLauncherActivity.class);
        Assert.assertTrue(launchedIntents.size() > 1);

        Intent browserLaunchIntent = launchedIntents.get(launchedIntents.size() - 1);
        Assert.assertEquals(
                shareActivityClassName,
                browserLaunchIntent.getStringExtra(
                        WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME));

        launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ false,
                        launchIntent,
                        H2OTransparentLauncherActivity.class);
        Assert.assertEquals(2, launchedIntents.size());
        assertIntentComponentClassNameEquals(SplashActivity.class, launchedIntents.get(0));
        browserLaunchIntent = launchedIntents.get(1);
        Assert.assertEquals(
                shareActivityClassName,
                browserLaunchIntent.getStringExtra(
                        WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME));
        assertOnlyEnabledMainIntentHandler(H2OMainActivity.class);
    }

    /**
     * Tests that an ACTION_VIEW intent carrying
     * EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME is treated as a standard deep link and
     * clears the extra before forwarding to SplashActivity and the host browser.
     */
    @Test
    public void testViewIntentIgnoresShareTargetExtra() {
        final String shareActivityClassName = registerWebApkWithShareTarget();
        final String deepLinkUrl = "https://pwa.rocks/deep.html";
        final Uri sharedUri = Uri.parse("content://com.example.provider/shared.jpg");

        Intent launchIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(deepLinkUrl));
        launchIntent.setPackage(sWebApkPackageName);
        launchIntent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                shareActivityClassName);
        launchIntent.putExtra(Intent.EXTRA_SUBJECT, "sample_title");
        launchIntent.putExtra(Intent.EXTRA_TEXT, "sample_text");
        launchIntent.putExtra(Intent.EXTRA_STREAM, sharedUri);

        for (boolean opaqueMainActivityInitiallyEnabled : new boolean[] {false, true}) {
            ArrayList<Intent> launchedIntents =
                    launchAndCheckBrowserLaunched(
                            opaqueMainActivityInitiallyEnabled,
                            launchIntent,
                            H2OTransparentLauncherActivity.class);
            Assert.assertTrue(launchedIntents.size() > 1);
            for (Intent launched : launchedIntents) {
                assertFalse(
                        launched.hasExtra(
                                WebApkConstants
                                        .EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME));
            }

            Intent splashIntent = launchedIntents.get(launchedIntents.size() - 2);
            assertIntentComponentClassNameEquals(SplashActivity.class, splashIntent);
            Assert.assertNull(splashIntent.getClipData());
            assertFalse((splashIntent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);

            Intent browserLaunchIntent = launchedIntents.get(launchedIntents.size() - 1);
            assertIntentIsForBrowserLaunchWithViewAction(browserLaunchIntent, deepLinkUrl);
            Assert.assertEquals(
                    WebApkConstants.ShortcutSource.EXTERNAL_INTENT,
                    browserLaunchIntent.getIntExtra(
                            WebApkConstants.EXTRA_SOURCE, WebApkConstants.ShortcutSource.UNKNOWN));
        }
    }

    /**
     * Tests that an ACTION_MAIN intent carrying
     * EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME is treated as a standard main launch
     * and clears the extra before forwarding to SplashActivity and the host browser.
     */
    @Test
    public void testMainIntentIgnoresShareTargetExtra() {
        final String shareActivityClassName = registerWebApkWithShareTarget();

        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);
        launchIntent.putExtra(
                WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                shareActivityClassName);
        launchIntent.putExtra(Intent.EXTRA_TEXT, "sample_text");

        ArrayList<Intent> launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ false,
                        launchIntent,
                        H2OMainActivity.class);
        Assert.assertTrue(launchedIntents.size() > 1);
        for (Intent launched : launchedIntents) {
            assertFalse(
                    launched.hasExtra(
                            WebApkConstants
                                    .EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME));
        }
        Intent browserLaunchIntent = launchedIntents.get(launchedIntents.size() - 1);
        assertIntentIsForBrowserLaunchWithViewAction(browserLaunchIntent, DEFAULT_START_URL);
        Assert.assertEquals(
                WebApkConstants.ShortcutSource.UNKNOWN,
                browserLaunchIntent.getIntExtra(WebApkConstants.EXTRA_SOURCE, -1));

        launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ true,
                        launchIntent,
                        H2OOpaqueMainActivity.class);
        Assert.assertTrue(launchedIntents.size() > 1);
        for (Intent launched : launchedIntents) {
            assertFalse(
                    launched.hasExtra(
                            WebApkConstants
                                    .EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME));
        }
        Intent splashIntent = launchedIntents.get(0);
        assertIntentComponentClassNameEquals(SplashActivity.class, splashIntent);
        browserLaunchIntent = launchedIntents.get(launchedIntents.size() - 1);
        assertIntentIsForBrowserLaunchWithViewAction(browserLaunchIntent, DEFAULT_START_URL);
        Assert.assertEquals(
                WebApkConstants.ShortcutSource.UNKNOWN,
                browserLaunchIntent.getIntExtra(WebApkConstants.EXTRA_SOURCE, -1));
    }

    /**
     * Tests that a shared file's read grant reaches {@link SplashActivity} when driven through the
     * real activity chain, from the share target activity to the host browser launch, and that a
     * WebAPK activity still holds it when the host browser is launched. Robolectric's {@link
     * Context#checkUriPermission} treats every URI as readable, so the file provider does not
     * actually need to be registered in the test.
     */
    @Test
    public void testShareWithFileEndToEnd() {
        final Uri sharedUri = Uri.parse("content://com.example.provider/shared.jpg");
        final String shareActivityClassName = registerWebApkWithShareTarget();
        Intent launchIntent = createShareIntent(shareActivityClassName, sharedUri);
        List<Activity> launchedActivities = new ArrayList<>();

        ArrayList<Intent> launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ true,
                        launchIntent,
                        H2OTransparentLauncherActivity.class,
                        /* beforeActivityLaunch= */ intent -> {},
                        launchedActivities);
        Assert.assertTrue(launchedIntents.size() > 1);

        // The first hop is from the share target activity to SplashActivity.
        Intent splashIntent = launchedIntents.get(0);
        assertIntentComponentClassNameEquals(SplashActivity.class, splashIntent);
        assertClipDataUris(splashIntent, sharedUri);
        assertTrue((splashIntent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
        Assert.assertEquals(sharedUri, splashIntent.getParcelableExtra(Intent.EXTRA_STREAM));

        // The last hop is the host browser launch; it must record the share path was taken.
        Intent browserLaunchIntent = launchedIntents.get(launchedIntents.size() - 1);
        Assert.assertEquals(
                shareActivityClassName,
                browserLaunchIntent.getStringExtra(
                        WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME));

        // The host browser checks that the WebAPK can read the file, which needs a running WebAPK
        // activity to hold the read grant.
        assertTrue(anyRunningActivityHoldsReadGrant(launchedActivities, sharedUri));
    }

    /**
     * Tests the behavior before the read grant was passed on: if the grant is removed from the
     * {@link SplashActivity} intent, no running WebAPK activity holds a read grant for the file
     * when the host browser is launched, so the host browser would drop the file.
     */
    @Test
    public void testShareWithFileEndToEndFailsWithoutGrantInSplashActivity() {
        final Uri sharedUri = Uri.parse("content://com.example.provider/shared.jpg");
        final String shareActivityClassName = registerWebApkWithShareTarget();
        Intent launchIntent = createShareIntent(shareActivityClassName, sharedUri);
        List<Activity> launchedActivities = new ArrayList<>();

        ArrayList<Intent> launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ true,
                        launchIntent,
                        H2OTransparentLauncherActivity.class,
                        /* beforeActivityLaunch= */ intent -> {
                            if (SplashActivity.class
                                    .getName()
                                    .equals(intent.getComponent().getClassName())) {
                                WebApkUtils.detachUrisWithReadGrant(intent);
                            }
                        },
                        launchedActivities);

        // The chain still reached SplashActivity and the host browser, without the grant.
        Intent splashIntent = launchedIntents.get(0);
        assertIntentComponentClassNameEquals(SplashActivity.class, splashIntent);
        Assert.assertNull(splashIntent.getClipData());
        Assert.assertTrue(
                intentIsForBrowser(
                        launchedIntents.get(launchedIntents.size() - 1), BROWSER_PACKAGE_NAME));
        // The share target activity, which got the sharing app's grant, has finished.
        assertTrue(launchedActivities.get(0).isFinishing());

        assertFalse(anyRunningActivityHoldsReadGrant(launchedActivities, sharedUri));
    }

    /**
     * Tests that a shared file's read grant is passed on to {@link SplashActivity}, so that the
     * WebAPK can still read the file after the activity which received the share has finished.
     */
    @Test
    public void testShareGrantPassedToSplashActivity() {
        final Uri sharedUri = Uri.parse("content://com.example.provider/shared.jpg");
        ArrayList<Intent> startedIntents = new ArrayList<>();
        Activity activity = createTestActivityForShare(startedIntents, sharedUri);
        Intent shareIntent = new Intent(Intent.ACTION_SEND);
        shareIntent.putExtra(Intent.EXTRA_STREAM, sharedUri);

        launchSplashActivityForShare(activity, shareIntent);

        Assert.assertEquals(1, startedIntents.size());
        Intent splashIntent = startedIntents.get(0);
        assertIntentComponentClassNameEquals(SplashActivity.class, splashIntent);
        assertClipDataUris(splashIntent, sharedUri);
        assertTrue((splashIntent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
    }

    /** Tests that the read grants for several shared files are passed on, in order. */
    @Test
    public void testShareGrantPassedToSplashActivityForSeveralFiles() {
        final Uri firstUri = Uri.parse("content://com.example.provider/first.jpg");
        final Uri secondUri = Uri.parse("content://com.example.provider/second.jpg");
        ArrayList<Intent> startedIntents = new ArrayList<>();
        Activity activity = createTestActivityForShare(startedIntents, firstUri, secondUri);
        Intent shareIntent = new Intent(Intent.ACTION_SEND_MULTIPLE);
        shareIntent.putParcelableArrayListExtra(
                Intent.EXTRA_STREAM, new ArrayList<>(List.of(firstUri, secondUri)));

        launchSplashActivityForShare(activity, shareIntent);

        Assert.assertEquals(1, startedIntents.size());
        assertClipDataUris(startedIntents.get(0), firstUri, secondUri);
        assertTrue((startedIntents.get(0).getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
    }

    /**
     * Tests that a shared file the WebAPK cannot read is not attached with a read grant, which
     * would make the whole launch fail, while the shared file list itself is passed on unchanged.
     */
    @Test
    public void testUnreadableSharedUriNotPassedToSplashActivity() {
        final Uri readableUri = Uri.parse("content://com.example.provider/readable.jpg");
        final Uri unreadableUri = Uri.parse("content://com.example.provider/unreadable.jpg");
        ArrayList<Intent> startedIntents = new ArrayList<>();
        Activity activity = createTestActivityForShare(startedIntents, readableUri);
        ArrayList<Uri> sharedUris = new ArrayList<>(List.of(readableUri, unreadableUri));
        Intent shareIntent = new Intent(Intent.ACTION_SEND_MULTIPLE);
        shareIntent.putParcelableArrayListExtra(Intent.EXTRA_STREAM, sharedUris);

        launchSplashActivityForShare(activity, shareIntent);

        Assert.assertEquals(1, startedIntents.size());
        Intent splashIntent = startedIntents.get(0);
        assertClipDataUris(splashIntent, readableUri);
        Assert.assertEquals(
                sharedUris, splashIntent.getParcelableArrayListExtra(Intent.EXTRA_STREAM));
    }

    /** Tests that no read grant is attached to {@link SplashActivity} for non-share launches. */
    @Test
    public void testNoGrantPassedToSplashActivityForNonShareLaunch() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ false);
        Intent launchIntent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("https://pwa.rocks/deep.html"));
        launchIntent.setPackage(sWebApkPackageName);

        ArrayList<Intent> launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ true,
                        launchIntent,
                        H2OTransparentLauncherActivity.class);

        Intent splashIntent = launchedIntents.get(0);
        assertIntentComponentClassNameEquals(SplashActivity.class, splashIntent);
        Assert.assertNull(splashIntent.getClipData());
        assertFalse((splashIntent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
    }

    /**
     * Tests that if passing on the read grant fails, {@link SplashActivity} is still launched
     * without it.
     */
    @Test
    public void testShareLaunchesSplashActivityWithoutGrantIfGrantFails() {
        final Uri sharedUri = Uri.parse("content://com.example.provider/shared.jpg");
        ArrayList<Intent> startedIntents = new ArrayList<>();
        TestLaunchActivity activity = createTestActivityForShare(startedIntents, sharedUri);
        activity.mThrowOnClipData = true;
        Intent shareIntent = new Intent(Intent.ACTION_SEND);
        shareIntent.putExtra(Intent.EXTRA_STREAM, sharedUri);

        launchSplashActivityForShare(activity, shareIntent);

        Assert.assertEquals(2, startedIntents.size());
        Assert.assertNotNull(startedIntents.get(0).getClipData());
        Intent retryIntent = startedIntents.get(1);
        Assert.assertNull(retryIntent.getClipData());
        assertFalse((retryIntent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
        // Dropping the grant flag must not clobber the other launch flags.
        assertTrue((retryIntent.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0);
        Assert.assertEquals(sharedUri, retryIntent.getParcelableExtra(Intent.EXTRA_STREAM));
    }

    /**
     * Tests that a share launch failure is not swallowed when no read grant was attached, since
     * launching again without grants could not change the outcome.
     */
    @Test
    public void testShareLaunchFailureWithoutGrantIsNotRetried() {
        final Uri unreadableUri = Uri.parse("content://com.example.provider/unreadable.jpg");
        ArrayList<Intent> startedIntents = new ArrayList<>();
        // No readable URIs: every checkUriPermission() call is denied.
        TestLaunchActivity activity = createTestActivityForShare(startedIntents);
        activity.mAlwaysThrowSecurityException = true;
        Intent shareIntent = new Intent(Intent.ACTION_SEND);
        shareIntent.putExtra(Intent.EXTRA_STREAM, unreadableUri);

        Assert.assertThrows(
                SecurityException.class, () -> launchSplashActivityForShare(activity, shareIntent));
        Assert.assertEquals(1, startedIntents.size());
    }

    /** Tests that a launch failure unrelated to a read grant is not swallowed. */
    @Test
    public void testNonShareLaunchFailureIsNotRetried() {
        ArrayList<Intent> startedIntents = new ArrayList<>();
        TestLaunchActivity activity = createTestActivityForShare(startedIntents);
        activity.mAlwaysThrowSecurityException = true;
        Intent intentToCopy = new Intent(Intent.ACTION_VIEW);
        ComponentName splashComponent =
                new ComponentName(sWebApkPackageName, SplashActivity.class.getName());

        Assert.assertThrows(
                SecurityException.class,
                () ->
                        H2OLauncher.copyIntentExtrasAndLaunch(
                                activity,
                                intentToCopy,
                                /* selectedShareTargetActivity= */ null,
                                /* launchTimeMs= */ -1,
                                splashComponent));
        Assert.assertEquals(1, startedIntents.size());
    }

    /**
     * Tests that the EXTRA_SOURCE intent extra in the launch intent is propagated to the host
     * browser launch intent in the scenario where there are several activity hops between the deep
     * link getting handled and the host browser getting launched.
     */
    @Test
    public void testSourcePropagated() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ false);

        final String deepLinkUrl = "https://pwa.rocks/deep_link.html";
        final int source = 2;

        Intent launchIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(deepLinkUrl));
        launchIntent.setPackage(sWebApkPackageName);
        launchIntent.putExtra(WebApkConstants.EXTRA_SOURCE, source);

        ArrayList<Intent> launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ true,
                        launchIntent,
                        H2OTransparentLauncherActivity.class);
        Assert.assertTrue(launchedIntents.size() > 1);

        Intent browserLaunchIntent = launchedIntents.get(launchedIntents.size() - 1);
        Assert.assertEquals(
                source, browserLaunchIntent.getIntExtra(WebApkConstants.EXTRA_SOURCE, -1));
    }

    /**
     * Check that the WebAPK does not propagate the {@link EXTRA_RELAUNCH} extra. When the host
     * browser relaunches the WebAPK, the host browser might copy over all of the extras and not
     * remove the relaunch intent. Check that this scenario does not yield an infinite loop.
     */
    @Test
    public void testDoesNotPropagateRelaunchDirective() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ false);

        final String deepLinkUrl = "https://pwa.rocks/deep_link.html";

        Intent launchIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(deepLinkUrl));
        launchIntent.setPackage(sWebApkPackageName);
        launchIntent.putExtra(WebApkConstants.EXTRA_RELAUNCH, true);

        ArrayList<Intent> launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ true,
                        launchIntent,
                        H2OTransparentLauncherActivity.class);
        Assert.assertTrue(launchedIntents.size() > 1);

        Intent browserLaunchIntent = launchedIntents.get(launchedIntents.size() - 1);
        Assert.assertFalse(browserLaunchIntent.hasExtra(WebApkConstants.EXTRA_RELAUNCH));
    }

    /**
     * Test that WebAPK does not keep asking the host browser to relaunch the WebAPK if changing the
     * enabled component is slow.
     */
    @Test
    public void testDoesNotLoopIfEnablingInitialSplashActivityIsSlow() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ false);

        // InitialSplashActivity is disabled. Host browser is compatible with SplashActivity.
        changeWebApkActivityEnabledSetting(
                mPackageManager,
                H2OOpaqueMainActivity.class,
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED);
        changeWebApkActivityEnabledSetting(
                mPackageManager,
                H2OMainActivity.class,
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED);
        installBrowser(BROWSER_PACKAGE_NAME);

        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);

        // WebAPK requested host browser to relaunch WebAPK recently. The WebAPK should not ask
        // the host browser to relaunch it again.
        {
            SharedPreferences.Editor editor = WebApkSharedPreferences.getPrefs(mAppContext).edit();
            editor.putLong(
                    WebApkSharedPreferences.PREF_REQUEST_HOST_BROWSER_RELAUNCH_TIMESTAMP,
                    System.currentTimeMillis() - 1);
            editor.apply();

            buildActivityFully(H2OMainActivity.class, launchIntent);
            Intent startedActivityIntent = mShadowApplication.getNextStartedActivity();
            Assert.assertEquals(BROWSER_PACKAGE_NAME, startedActivityIntent.getPackage());
            Assert.assertFalse(startedActivityIntent.hasExtra(WebApkConstants.EXTRA_RELAUNCH));
        }

        // WebAPK requested host browser to relaunch WebAPK a long time ago. The WebAPK should ask
        // the host browser to relaunch it.
        {
            SharedPreferences.Editor editor = WebApkSharedPreferences.getPrefs(mAppContext).edit();
            editor.putLong(WebApkSharedPreferences.PREF_REQUEST_HOST_BROWSER_RELAUNCH_TIMESTAMP, 1);
            editor.apply();

            buildActivityFully(H2OMainActivity.class, launchIntent);
            Intent startedActivityIntent = mShadowApplication.getNextStartedActivity();
            Assert.assertEquals(BROWSER_PACKAGE_NAME, startedActivityIntent.getPackage());
            Assert.assertTrue(startedActivityIntent.hasExtra(WebApkConstants.EXTRA_RELAUNCH));
        }
    }

    /**
     * Test that H2OMainActivity is always used as the entry point when the host browser is
     * org.chromium.arc.intent_helper.
     */
    @Test
    public void testLaunchWithArcIntentHelperHostBrowser() {
        registerWebApkWithCustomHostBrowser(
                /* isArcChromeOs= */ false, HostBrowserUtils.ARC_INTENT_HELPER_BROWSER);

        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);

        changeWebApkActivityEnabledSetting(
                mPackageManager,
                H2OOpaqueMainActivity.class,
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED);
        changeWebApkActivityEnabledSetting(
                mPackageManager,
                H2OMainActivity.class,
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED);
        installBrowser(HostBrowserUtils.ARC_INTENT_HELPER_BROWSER);
        ArrayList<Intent> launchedIntents =
                runActivityChain(
                        launchIntent,
                        H2OOpaqueMainActivity.class,
                        HostBrowserUtils.ARC_INTENT_HELPER_BROWSER);

        // The entry point should have been switched to H2OMainActivity.
        Assert.assertFalse(isWebApkActivityEnabled(mPackageManager, H2OOpaqueMainActivity.class));
        Assert.assertTrue(isWebApkActivityEnabled(mPackageManager, H2OMainActivity.class));

        Assert.assertTrue(!launchedIntents.isEmpty());
        assertIntentIsForCustomBrowserLaunch(
                launchedIntents.get(launchedIntents.size() - 1),
                HostBrowserUtils.ARC_INTENT_HELPER_BROWSER,
                DEFAULT_START_URL);
    }

    // Test launching old-style WebAPK via deep link:
    // Check that:
    // 1) Chrome is launched.
    // 2) No activities have been enabled/disabled.
    @Test
    public void testDeepLinkOldStyle() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ true);

        final String deepLinkUrl = "https://pwa.rocks/deep.html";
        Intent launchIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(deepLinkUrl));
        launchIntent.setPackage(sWebApkPackageName);

        ArrayList<Intent> launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ false,
                        launchIntent,
                        H2OTransparentLauncherActivity.class);
        Assert.assertEquals(1, launchedIntents.size());
        assertIntentIsForBrowserLaunch(launchedIntents.get(0), deepLinkUrl);
        assertOnlyEnabledMainIntentHandler(H2OMainActivity.class);
    }

    // Test launching old-style WebAPK via main intent.
    // Check that:
    // 1) Chrome is launched.
    // 2) No activities have been enabled/disabled.
    @Test
    public void testMainIntentOldStyle() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ true);

        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);

        ArrayList<Intent> launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ false,
                        launchIntent,
                        H2OMainActivity.class);
        Assert.assertEquals(1, launchedIntents.size());
        assertIntentIsForBrowserLaunch(launchedIntents.get(0), DEFAULT_START_URL);
        assertOnlyEnabledMainIntentHandler(H2OMainActivity.class);
    }

    // Test launching unbound old-style WebAPK via deep link:
    // Check that:
    // 1) Chrome is launched.
    // 2) No activities have been enabled/disabled.
    @Test
    public void testDeepLinkOldStyleUnbound() {
        registerWebApkWithoutHostBrowser(/* isArcChromeOs= */ true);

        final String deepLinkUrl = "https://pwa.rocks/deep.html";
        Intent launchIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(deepLinkUrl));
        launchIntent.setPackage(sWebApkPackageName);

        ArrayList<Intent> launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ false,
                        launchIntent,
                        H2OTransparentLauncherActivity.class);
        Assert.assertEquals(1, launchedIntents.size());
        assertIntentIsForBrowserLaunchWithViewAction(launchedIntents.get(0), deepLinkUrl);
        assertOnlyEnabledMainIntentHandler(H2OMainActivity.class);
    }

    // Test launching unbound old-style WebAPK via main intent.
    // Check that:
    // 1) Chrome is launched.
    // 2) No activities have been enabled/disabled.
    @Test
    public void testMainIntentOldStyleUnbound() {
        registerWebApkWithoutHostBrowser(/* isArcChromeOs= */ true);

        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);

        ArrayList<Intent> launchedIntents =
                launchAndCheckBrowserLaunched(
                        /* opaqueMainActivityInitiallyEnabled= */ false,
                        launchIntent,
                        H2OMainActivity.class);
        Assert.assertEquals(1, launchedIntents.size());
        assertIntentIsForBrowserLaunchWithViewAction(launchedIntents.get(0), DEFAULT_START_URL);
        assertOnlyEnabledMainIntentHandler(H2OMainActivity.class);
    }

    /**
     * Test {@link H2OOpaqueMainActivity#checkComponentEnabled()} when component enabled setting is
     * default
     */
    @Test
    public void testCheckH2OOpaqueMainActivityEnabled() {
        changeWebApkActivityEnabledSetting(
                mPackageManager,
                H2OOpaqueMainActivity.class,
                PackageManager.COMPONENT_ENABLED_STATE_DEFAULT);
        Assert.assertFalse(
                H2OOpaqueMainActivity.checkComponentEnabled(
                        RuntimeEnvironment.getApplication(), /* isNewStyleWebApk= */ false));
        Assert.assertTrue(
                H2OOpaqueMainActivity.checkComponentEnabled(
                        RuntimeEnvironment.getApplication(), /* isNewStyleWebApk= */ true));
    }

    /**
     * Test {@link H2OMainActivity#checkComponentEnabled()} when component enabled setting is
     * default.
     */
    @Test
    public void testCheckH2OMainActivityEnabled() {
        changeWebApkActivityEnabledSetting(
                mPackageManager,
                H2OMainActivity.class,
                PackageManager.COMPONENT_ENABLED_STATE_DEFAULT);
        Assert.assertTrue(
                H2OMainActivity.checkComponentEnabled(
                        RuntimeEnvironment.getApplication(), /* isNewStyleWebApk= */ false));
        Assert.assertFalse(
                H2OMainActivity.checkComponentEnabled(
                        RuntimeEnvironment.getApplication(), /* isNewStyleWebApk= */ true));
    }

    public static class TestH2OOpaqueMainActivity extends H2OOpaqueMainActivity {
        public ActivityManager mActivityManager;
        public Display mDisplay;

        @Override
        public Object getSystemService(String name) {
            if (Context.ACTIVITY_SERVICE.equals(name) && mActivityManager != null) {
                return mActivityManager;
            }
            return super.getSystemService(name);
        }

        @Override
        public Display getDisplay() {
            if (mDisplay != null) {
                return mDisplay;
            }
            return super.getDisplay();
        }
    }

    public static class TestH2OTransparentLauncherActivity extends H2OTransparentLauncherActivity {
        ActivityManager mActivityManager;
        String mLaunchedFromPackage;

        @Override
        public Object getSystemService(String name) {
            if (Context.ACTIVITY_SERVICE.equals(name) && mActivityManager != null) {
                return mActivityManager;
            }
            return super.getSystemService(name);
        }

        @Override
        public String getLaunchedFromPackage() {
            return mLaunchedFromPackage;
        }
    }

    private void assertBringToFrontMovesTaskAndFinishes(
            ActivityController<? extends Activity> controller,
            ActivityManager activityManagerMock) {
        Activity activity = controller.get();
        int taskId = activity.getTaskId();

        controller.create();

        Assert.assertTrue(activity.isFinishing());
        Mockito.verify(activityManagerMock).moveTaskToFront(taskId, 0);
        Assert.assertNull(mShadowApplication.getNextStartedActivity());
    }

    /**
     * Tests that {@link H2OOpaqueMainActivity} passes its secondary display ID when launching
     * {@link SplashActivity}.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testOpaqueMainActivityPreservesSecondaryDisplayId() {
        int secondaryDisplayId = ShadowDisplayManager.addDisplay("");
        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);

        ActivityController<H2OOpaqueMainActivity> controller =
                Robolectric.buildActivity(
                        H2OOpaqueMainActivity.class,
                        launchIntent,
                        ActivityOptions.makeBasic()
                                .setLaunchDisplayId(secondaryDisplayId)
                                .toBundle());
        controller.create();

        ShadowActivity.IntentForResult started =
                shadowOf(controller.get()).getNextStartedActivityForResult();
        Assert.assertNotNull(started);
        assertIntentComponentClassNameEquals(SplashActivity.class, started.intent);
        assertLaunchDisplayId(secondaryDisplayId, started.options);
    }

    /**
     * Tests that {@link H2OOpaqueMainActivity} explicitly passes {@link Display#DEFAULT_DISPLAY}
     * when launched on the default display so an existing task or persisted display on an external
     * monitor does not hijack the launch.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testOpaqueMainActivityPreservesDefaultDisplayId() {
        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);

        // Robolectric only attaches a display context when launchDisplayId != DEFAULT_DISPLAY,
        // whereas Android always attaches the default display to activities launched on display 0.
        Display defaultDisplay =
                mAppContext
                        .getSystemService(DisplayManager.class)
                        .getDisplay(Display.DEFAULT_DISPLAY);
        ActivityController<TestH2OOpaqueMainActivity> controller =
                Robolectric.buildActivity(TestH2OOpaqueMainActivity.class, launchIntent);
        controller.get().mDisplay = defaultDisplay;
        controller.create();

        ShadowActivity.IntentForResult started =
                shadowOf(controller.get()).getNextStartedActivityForResult();
        Assert.assertNotNull(started);
        assertIntentComponentClassNameEquals(SplashActivity.class, started.intent);
        assertLaunchDisplayId(Display.DEFAULT_DISPLAY, started.options);
    }

    /**
     * Tests that {@link H2OTransparentLauncherActivity} preserves its secondary display ID when
     * launching {@link SplashActivity} for a deep link.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testTransparentLauncherActivityPreservesSecondaryDisplayId() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ false);
        changeEnabledActivity(H2OOpaqueMainActivity.class);
        installBrowser(BROWSER_PACKAGE_NAME);

        int secondaryDisplayId = ShadowDisplayManager.addDisplay("");
        Intent launchIntent =
                new Intent(Intent.ACTION_VIEW, Uri.parse("https://pwa.rocks/deep.html"));
        launchIntent.setPackage(sWebApkPackageName);

        ActivityController<H2OTransparentLauncherActivity> controller =
                Robolectric.buildActivity(
                        H2OTransparentLauncherActivity.class,
                        launchIntent,
                        ActivityOptions.makeBasic()
                                .setLaunchDisplayId(secondaryDisplayId)
                                .toBundle());
        controller.create();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();

        ShadowActivity.IntentForResult started =
                shadowOf(controller.get()).getNextStartedActivityForResult();
        Assert.assertNotNull(started);
        assertIntentComponentClassNameEquals(SplashActivity.class, started.intent);
        assertLaunchDisplayId(secondaryDisplayId, started.options);
    }

    /**
     * Tests that if {@code startActivity()} rejects {@code launchDisplayId} with a {@link
     * SecurityException}, non-share launches fall back to launching without display options.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testNonShareLaunchFallsBackWithoutDisplayOptionsOnSecurityException() {
        int secondaryDisplayId = ShadowDisplayManager.addDisplay("");
        ArrayList<Intent> startedIntents = new ArrayList<>();
        ArrayList<Bundle> startedOptions = new ArrayList<>();
        TestLaunchActivity activity =
                createTestActivityOnDisplay(secondaryDisplayId, startedIntents, startedOptions);
        activity.mThrowOnLaunchOptions = true;
        Intent intentToCopy = new Intent(Intent.ACTION_VIEW);
        ComponentName splashComponent =
                new ComponentName(sWebApkPackageName, SplashActivity.class.getName());

        H2OLauncher.copyIntentExtrasAndLaunch(
                activity,
                intentToCopy,
                /* selectedShareTargetActivity= */ null,
                /* launchTimeMs= */ -1,
                splashComponent);

        Assert.assertEquals(2, startedIntents.size());
        assertLaunchDisplayId(secondaryDisplayId, startedOptions.get(0));
        Assert.assertNull(startedOptions.get(1));
    }

    /**
     * Tests that if {@code startActivity()} rejects {@code launchDisplayId} on a share launch, it
     * retries without display options before stripping shared URI read grants.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testShareLaunchRetriesWithoutDisplayOptionsBeforeStrippingGrants() {
        int secondaryDisplayId = ShadowDisplayManager.addDisplay("");
        final Uri sharedUri = Uri.parse("content://com.example.provider/shared.jpg");
        ArrayList<Intent> startedIntents = new ArrayList<>();
        ArrayList<Bundle> startedOptions = new ArrayList<>();
        TestLaunchActivity activity =
                createTestActivityOnDisplay(
                        secondaryDisplayId, startedIntents, startedOptions, sharedUri);
        activity.mThrowOnLaunchOptions = true;
        Intent shareIntent = new Intent(Intent.ACTION_SEND);
        shareIntent.putExtra(Intent.EXTRA_STREAM, sharedUri);

        launchSplashActivityForShare(activity, shareIntent);

        Assert.assertEquals(2, startedIntents.size());
        assertLaunchDisplayId(secondaryDisplayId, startedOptions.get(0));
        assertClipDataUris(startedIntents.get(0), sharedUri);
        Assert.assertNull(startedOptions.get(1));
        assertClipDataUris(startedIntents.get(1), sharedUri);
        assertTrue((startedIntents.get(1).getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
    }

    /**
     * Tests that if a share launch fails even after dropping display options, it strips shared URI
     * read grants and launches without display options.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testShareLaunchWithDisplayOptionsStripsGrantsIfRetryFails() {
        int secondaryDisplayId = ShadowDisplayManager.addDisplay("");
        final Uri sharedUri = Uri.parse("content://com.example.provider/shared.jpg");
        ArrayList<Intent> startedIntents = new ArrayList<>();
        ArrayList<Bundle> startedOptions = new ArrayList<>();
        TestLaunchActivity activity =
                createTestActivityOnDisplay(
                        secondaryDisplayId, startedIntents, startedOptions, sharedUri);
        activity.mThrowOnClipData = true;
        Intent shareIntent = new Intent(Intent.ACTION_SEND);
        shareIntent.putExtra(Intent.EXTRA_STREAM, sharedUri);

        launchSplashActivityForShare(activity, shareIntent);

        Assert.assertEquals(3, startedIntents.size());
        assertLaunchDisplayId(secondaryDisplayId, startedOptions.get(0));
        assertClipDataUris(startedIntents.get(0), sharedUri);
        Assert.assertNull(startedOptions.get(1));
        assertClipDataUris(startedIntents.get(1), sharedUri);
        Assert.assertNull(startedOptions.get(2));
        Assert.assertNull(startedIntents.get(2).getClipData());
        assertFalse(
                (startedIntents.get(2).getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
    }

    /**
     * Tests that sending a bring-to-front intent to H2OOpaqueMainActivity correctly calls
     * moveTaskToFront() on ActivityManager and finishes immediately.
     */
    @Test
    public void testH2OOpaqueMainActivityBringToFront() {
        Intent launchIntent = new Intent();
        launchIntent.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true);

        ActivityManager activityManagerMock = Mockito.mock(ActivityManager.class);

        ActivityController<TestH2OOpaqueMainActivity> controller =
                Robolectric.buildActivity(TestH2OOpaqueMainActivity.class, launchIntent);
        controller.get().mActivityManager = activityManagerMock;

        assertBringToFrontMovesTaskAndFinishes(controller, activityManagerMock);
    }

    /**
     * Tests that sending a bring-to-front intent from the WebAPK's host browser to
     * H2OTransparentLauncherActivity calls moveTaskToFront() and finishes immediately.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testH2OTransparentLauncherActivityBringToFront() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ false);
        installBrowser(BROWSER_PACKAGE_NAME);

        Intent launchIntent = new Intent(WebApkConstants.ACTION_BRING_TO_FRONT);
        launchIntent.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true);

        ActivityManager activityManagerMock = Mockito.mock(ActivityManager.class);

        ActivityController<TestH2OTransparentLauncherActivity> controller =
                Robolectric.buildActivity(TestH2OTransparentLauncherActivity.class, launchIntent);
        controller.get().mActivityManager = activityManagerMock;
        controller.get().mLaunchedFromPackage = BROWSER_PACKAGE_NAME;

        assertBringToFrontMovesTaskAndFinishes(controller, activityManagerMock);
    }

    /**
     * Tests that bring-to-front on Android < 14 (where getLaunchedFromPackage() is unavailable)
     * calls moveTaskToFront() and finishes immediately.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testH2OTransparentLauncherActivityBringToFront_PreU() {
        Intent launchIntent = new Intent(WebApkConstants.ACTION_BRING_TO_FRONT);
        launchIntent.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true);

        ActivityManager activityManagerMock = Mockito.mock(ActivityManager.class);

        ActivityController<TestH2OTransparentLauncherActivity> controller =
                Robolectric.buildActivity(TestH2OTransparentLauncherActivity.class, launchIntent);
        controller.get().mActivityManager = activityManagerMock;

        assertBringToFrontMovesTaskAndFinishes(controller, activityManagerMock);
    }

    private void assertBringToFrontIgnored(Intent launchIntent, String callerPackage) {
        ActivityManager activityManagerMock = Mockito.mock(ActivityManager.class);
        ActivityController<TestH2OTransparentLauncherActivity> controller =
                Robolectric.buildActivity(TestH2OTransparentLauncherActivity.class, launchIntent);
        controller.get().mActivityManager = activityManagerMock;
        controller.get().mLaunchedFromPackage = callerPackage;
        controller.create();

        Assert.assertTrue(controller.get().isFinishing());
        Mockito.verify(activityManagerMock, Mockito.never())
                .moveTaskToFront(Mockito.anyInt(), Mockito.anyInt());
        Assert.assertNull(mShadowApplication.getNextStartedActivity());
    }

    /**
     * Tests that on API 34+, H2OTransparentLauncherActivity rejects ACTION_BRING_TO_FRONT when the
     * caller does not share its identity or is a different installed browser on a bound WebAPK.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testH2OTransparentLauncherActivityBringToFront_UnauthorizedCallerIgnored() {
        final String otherBrowser = "com.example.otherbrowser";
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ false);
        installBrowser(BROWSER_PACKAGE_NAME);
        installBrowser(otherBrowser);

        for (String callerPackage : new String[] {null, otherBrowser}) {
            Intent launchIntent = new Intent(WebApkConstants.ACTION_BRING_TO_FRONT);
            launchIntent.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true);
            assertBringToFrontIgnored(launchIntent, callerPackage);
        }
    }

    /**
     * Tests that on API 34+, an unbound WebAPK (or a bound WebAPK whose manifest host browser is
     * uninstalled) accepts ACTION_BRING_TO_FRONT from any installed browser, even when it is not
     * the current default browser, while still rejecting non-browser callers.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testH2OTransparentLauncherActivityBringToFront_UnboundOrUninstalledHost() {
        final String nonDefaultBrowser = "com.example.otherbrowser";
        mTestBrowserInstaller.setInstalledModernBrowsers(
                BROWSER_PACKAGE_NAME, new String[] {nonDefaultBrowser});

        for (boolean isUnbound : new boolean[] {true, false}) {
            if (isUnbound) {
                registerWebApkWithoutHostBrowser(/* isArcChromeOs= */ false);
            } else {
                registerWebApkWithCustomHostBrowser(
                        /* isArcChromeOs= */ false, "com.example.uninstalled");
            }

            Intent launchIntent = new Intent(WebApkConstants.ACTION_BRING_TO_FRONT);
            launchIntent.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true);
            ActivityManager activityManagerMock = Mockito.mock(ActivityManager.class);
            ActivityController<TestH2OTransparentLauncherActivity> controller =
                    Robolectric.buildActivity(
                            TestH2OTransparentLauncherActivity.class, launchIntent);
            controller.get().mActivityManager = activityManagerMock;
            controller.get().mLaunchedFromPackage = nonDefaultBrowser;
            assertBringToFrontMovesTaskAndFinishes(controller, activityManagerMock);
        }

        assertBringToFrontIgnored(
                new Intent(WebApkConstants.ACTION_BRING_TO_FRONT)
                        .putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true),
                "com.example.notabrowser");
    }

    /**
     * Tests that a null-action intent with EXTRA_BRING_TO_FRONT does not trigger bring-to-front on
     * H2OTransparentLauncherActivity (which requires ACTION_BRING_TO_FRONT) and instead falls
     * through to the normal launch flow even from the authorized host browser.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testH2OTransparentLauncherActivityBringToFront_NullActionIgnored() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ false);
        installBrowser(BROWSER_PACKAGE_NAME);
        changeEnabledActivity(H2OOpaqueMainActivity.class);

        Intent launchIntent = new Intent();
        launchIntent.putExtra(WebApkConstants.EXTRA_BRING_TO_FRONT, true);

        ActivityManager activityManagerMock = Mockito.mock(ActivityManager.class);
        ActivityController<TestH2OTransparentLauncherActivity> controller =
                Robolectric.buildActivity(TestH2OTransparentLauncherActivity.class, launchIntent);
        controller.get().mActivityManager = activityManagerMock;
        controller.get().mLaunchedFromPackage = BROWSER_PACKAGE_NAME;
        controller.create();

        Mockito.verify(activityManagerMock, Mockito.never())
                .moveTaskToFront(Mockito.anyInt(), Mockito.anyInt());
        Intent started = mShadowApplication.getNextStartedActivity();
        Assert.assertNotNull(started);
        assertIntentComponentClassNameEquals(SplashActivity.class, started);
    }

    /**
     * Tests that an invalid ACTION_BRING_TO_FRONT intent finishes immediately without reordering
     * tasks or falling through into a WebAPK launch.
     */
    @Test
    @Config(sdk = Build.VERSION_CODES.UPSIDE_DOWN_CAKE)
    public void testH2OTransparentLauncherActivityBringToFront_InvalidActionIntentConsumed() {
        registerWebApkWithDefaultHostBrowser(/* isArcChromeOs= */ false);
        installBrowser(BROWSER_PACKAGE_NAME);
        changeEnabledActivity(H2OOpaqueMainActivity.class);

        assertBringToFrontIgnored(
                new Intent(WebApkConstants.ACTION_BRING_TO_FRONT), BROWSER_PACKAGE_NAME);
    }

    /**
     * Tests that we add site settings shortcuts both when opaque main activity is enabled and when
     * it is not enabled.
     */
    @Test
    public void testAddsSiteSettings() {
        registerApkForSiteSettings(/* enableInMetadata= */ true, /* addCategory= */ true);

        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);

        launchAndCheckBrowserLaunched(
                /* opaqueMainActivityInitiallyEnabled= */ false,
                launchIntent,
                H2OMainActivity.class);

        ShortcutManager shortcutManager = mAppContext.getSystemService(ShortcutManager.class);
        assertTrue(containsSiteSettingsDynamicShortcut(shortcutManager));

        shortcutManager.removeAllDynamicShortcuts();

        launchAndCheckBrowserLaunched(
                /* opaqueMainActivityInitiallyEnabled= */ true,
                launchIntent,
                H2OOpaqueMainActivity.class);
        assertTrue(containsSiteSettingsDynamicShortcut(shortcutManager));
    }

    /** Tests that no shortcut is added if the current version of Chrome does not support it. */
    @Test
    public void testDoesNotAddSiteSettingsIfCategoryMissing() {
        registerApkForSiteSettings(/* enableInMetadata= */ true, /* addCategory= */ false);

        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);

        launchAndCheckBrowserLaunched(
                /* opaqueMainActivityInitiallyEnabled= */ false,
                launchIntent,
                H2OMainActivity.class);

        ShortcutManager shortcutManager = mAppContext.getSystemService(ShortcutManager.class);
        assertFalse(containsSiteSettingsDynamicShortcut(shortcutManager));
    }

    /** Tests that no shortcut is added if the feature is disabled in the metadata of the WebAPK. */
    @Test
    public void testDoesNotAddSiteSettingsIfDisabledInMetadata() {
        registerApkForSiteSettings(/* enableInMetadata= */ false, /* addCategory= */ true);

        Intent launchIntent = new Intent(Intent.ACTION_MAIN);
        launchIntent.setPackage(sWebApkPackageName);

        launchAndCheckBrowserLaunched(
                /* opaqueMainActivityInitiallyEnabled= */ false,
                launchIntent,
                H2OMainActivity.class);

        ShortcutManager shortcutManager = mAppContext.getSystemService(ShortcutManager.class);
        assertFalse(containsSiteSettingsDynamicShortcut(shortcutManager));
    }

    private static boolean containsSiteSettingsDynamicShortcut(ShortcutManager shortcutManager) {
        List<String> shortcutIDs =
                shortcutManager.getDynamicShortcuts().stream()
                        .map(ShortcutInfo::getId)
                        .collect(Collectors.toList());
        return shortcutIDs.contains(SITE_SETTINGS_SHORTCUT_ID);
    }

    /** Checks the name of the intent's component class name. */
    private static void assertIntentComponentClassNameEquals(Class expectedClass, Intent intent) {
        Assert.assertEquals(expectedClass.getName(), intent.getComponent().getClassName());
    }

    /** Checks that the passed in intent launches the host browser with the given URL. */
    private static void assertIntentIsForBrowserLaunch(Intent intent, String expectedStartUrl) {
        assertIntentIsForCustomBrowserLaunch(intent, BROWSER_PACKAGE_NAME, expectedStartUrl);
    }

    /** Checks that the passed in intent launches the given host browser with the given URL. */
    private static void assertIntentIsForCustomBrowserLaunch(
            Intent intent, String browserPackage, String expectedStartUrl) {
        assertIntentIsForCustomBrowserLaunchWithCustomAction(
                intent, browserPackage, expectedStartUrl, HostBrowserUtils.ACTION_START_WEBAPK);
    }

    private static void assertIntentIsForBrowserLaunchWithViewAction(
            Intent intent, String expectedStartUrl) {
        assertIntentIsForCustomBrowserLaunchWithCustomAction(
                intent, BROWSER_PACKAGE_NAME, expectedStartUrl, Intent.ACTION_VIEW);
    }

    private static void assertIntentIsForCustomBrowserLaunchWithCustomAction(
            Intent intent, String browserPackage, String expectedStartUrl, String action) {
        Assert.assertTrue(intentIsForBrowser(intent, browserPackage));
        Assert.assertEquals(action, intent.getAction());
        Assert.assertEquals(expectedStartUrl, intent.getStringExtra(WebApkConstants.EXTRA_URL));
        Assert.assertTrue(intent.hasExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME));
        Assert.assertNotEquals(
                "", intent.getStringExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME));
    }

    /**
     * Checks that the passed-in intent contains a Selector which will restrict the set of potential
     * intent receivers down to actual browsers, and not WebAPKs.
     */
    private static void assertIntentHasBrowserSelector(Intent intent) {
        Intent selector = intent.getSelector();
        Assert.assertNotNull(selector);

        Intent queryBrowsersIntent = WebApkUtils.getQueryInstalledBrowsersIntent();
        Assert.assertEquals(selector.getAction(), queryBrowsersIntent.getAction());
        Assert.assertEquals(selector.getCategories(), queryBrowsersIntent.getCategories());
        Assert.assertEquals(selector.getData(), queryBrowsersIntent.getData());
    }

    private static void registerWebApkWithDefaultHostBrowser(boolean isArcChromeOs) {
        registerWebApkWithCustomHostBrowser(isArcChromeOs, BROWSER_PACKAGE_NAME);
    }

    private static void registerWebApkWithoutHostBrowser(boolean isArcChromeOs) {
        registerWebApkWithCustomHostBrowser(isArcChromeOs, null);
    }

    /** Registers a WebAPK with one share target and returns the share activity's class name. */
    private static String registerWebApkWithShareTarget() {
        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.START_URL, DEFAULT_START_URL);
        Bundle[] shareMetadata = new Bundle[1];
        shareMetadata[0] = new Bundle();
        shareMetadata[0].putString(WebApkMetaDataKeys.SHARE_ACTION, "https://pwa.rocks/share");
        WebApkTestHelper.registerWebApkWithMetaData(sWebApkPackageName, metadata, shareMetadata);
        return WebApkTestHelper.getGeneratedShareTargetActivityClassName(0);
    }

    /**
     * Returns a share intent for `uri`, with the read grant the sharing app would attach (the
     * platform copies EXTRA_STREAM into ClipData for ACTION_SEND).
     */
    private static Intent createShareIntent(String shareActivityClassName, Uri uri) {
        Intent intent = new Intent(Intent.ACTION_SEND);
        intent.setComponent(new ComponentName(sWebApkPackageName, shareActivityClassName));
        intent.putExtra(Intent.EXTRA_STREAM, uri);
        intent.setClipData(ClipData.newRawUri("", uri));
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        return intent;
    }

    /**
     * Returns whether any of the activities that are still running holds a read grant for `uri`.
     * This mirrors the platform: a grant from ClipData with FLAG_GRANT_READ_URI_PERMISSION belongs
     * to the activity that received it and is released when that activity finishes.
     */
    private static boolean anyRunningActivityHoldsReadGrant(List<Activity> activities, Uri uri) {
        for (Activity activity : activities) {
            if (activity.isFinishing()) continue;
            Intent intent = activity.getIntent();
            ClipData clipData = intent.getClipData();
            if ((intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) == 0
                    || clipData == null) {
                continue;
            }
            for (int i = 0; i < clipData.getItemCount(); i++) {
                if (uri.equals(clipData.getItemAt(i).getUri())) return true;
            }
        }
        return false;
    }

    public static class TestLaunchActivity extends Activity {
        public final Set<Uri> mReadableUris = new HashSet<>();
        public List<Intent> mStartedIntents = new ArrayList<>();
        public List<Bundle> mStartedOptions = new ArrayList<>();
        public boolean mThrowOnClipData;
        public boolean mThrowOnLaunchOptions;
        public boolean mAlwaysThrowSecurityException;

        @Override
        public int checkUriPermission(Uri uri, int pid, int uid, int modeFlags) {
            if ((modeFlags & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0
                    && mReadableUris.contains(uri)) {
                return PackageManager.PERMISSION_GRANTED;
            }
            return PackageManager.PERMISSION_DENIED;
        }

        @Override
        public void startActivity(Intent intent, Bundle options) {
            mStartedIntents.add(new Intent(intent));
            mStartedOptions.add(options);
            if (mAlwaysThrowSecurityException
                    || (mThrowOnLaunchOptions && options != null)
                    || (mThrowOnClipData && intent.getClipData() != null)) {
                throw new SecurityException();
            }
        }
    }

    /**
     * Returns a test activity for which only `readableUris` pass the WebAPK's read check, and which
     * records a copy of each started activity intent in `startedIntents`.
     */
    private static TestLaunchActivity createTestActivityForShare(
            List<Intent> startedIntents, Uri... readableUris) {
        TestLaunchActivity activity =
                Robolectric.buildActivity(TestLaunchActivity.class).create().get();
        activity.mStartedIntents = startedIntents;
        for (Uri uri : readableUris) {
            activity.mReadableUris.add(uri);
        }
        return activity;
    }

    private static TestLaunchActivity createTestActivityOnDisplay(
            int displayId,
            List<Intent> startedIntents,
            List<Bundle> startedOptions,
            Uri... readableUris) {
        TestLaunchActivity activity =
                Robolectric.buildActivity(
                                TestLaunchActivity.class,
                                /* intent= */ null,
                                ActivityOptions.makeBasic()
                                        .setLaunchDisplayId(displayId)
                                        .toBundle())
                        .create()
                        .get();
        activity.mStartedIntents = startedIntents;
        activity.mStartedOptions = startedOptions;
        for (Uri uri : readableUris) {
            activity.mReadableUris.add(uri);
        }
        return activity;
    }

    /** Runs the hop from the activity which received `shareIntent` to {@link SplashActivity}. */
    private static void launchSplashActivityForShare(Activity activity, Intent shareIntent) {
        H2OLauncher.copyIntentExtrasAndLaunch(
                activity,
                shareIntent,
                /* selectedShareTargetActivity= */ "ShareActivity0",
                /* launchTimeMs= */ -1,
                new ComponentName(sWebApkPackageName, SplashActivity.class.getName()));
    }

    /**
     * Checks that {@code options} matches {@link ActivityOptions#setLaunchDisplayId} for {@code
     * expectedDisplayId}.
     */
    private static void assertLaunchDisplayId(int expectedDisplayId, Bundle options) {
        Assert.assertNotNull(options);
        Bundle expectedOptions =
                ActivityOptions.makeBasic().setLaunchDisplayId(expectedDisplayId).toBundle();
        Assert.assertEquals(expectedOptions.keySet(), options.keySet());
        for (String key : expectedOptions.keySet()) {
            Assert.assertEquals(expectedOptions.get(key), options.get(key));
        }
    }

    /** Checks that `intent`'s ClipData holds exactly `expectedUris`, in order. */
    private static void assertClipDataUris(Intent intent, Uri... expectedUris) {
        ClipData clipData = intent.getClipData();
        Assert.assertNotNull(clipData);
        Assert.assertEquals(expectedUris.length, clipData.getItemCount());
        for (int i = 0; i < expectedUris.length; i++) {
            Assert.assertEquals(expectedUris[i], clipData.getItemAt(i).getUri());
        }
    }

    private static void registerWebApkWithCustomHostBrowser(
            boolean isArcChromeOs, String browserPackageName) {
        Bundle metadata = new Bundle();
        metadata.putBoolean(WebApkMetaDataKeys.IS_ARC_CHROMEOS, isArcChromeOs);
        metadata.putString(WebApkMetaDataKeys.START_URL, DEFAULT_START_URL);
        if (browserPackageName != null) {
            metadata.putString(WebApkMetaDataKeys.RUNTIME_HOST, browserPackageName);
        }
        WebApkTestHelper.registerWebApkWithMetaData(sWebApkPackageName, metadata, null);
    }

    private void registerApkForSiteSettings(boolean enableInMetadata, boolean addCategory) {
        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.START_URL, DEFAULT_START_URL);
        metadata.putBoolean(WebApkMetaDataKeys.ENABLE_SITE_SETTINGS_SHORTCUT, enableInMetadata);
        WebApkTestHelper.registerWebApkWithMetaData(sWebApkPackageName, metadata, null);

        // launchAndCheckBrowserLaunched() reinstalls the browser package, which would drop a
        // service added here, so installBrowser() adds the service.
        mBrowserSupportsSiteSettings = addCategory;
    }

    /** Adds a CustomTabsService which handles CATEGORY_LAUNCH_WEBAPK_SITE_SETTINGS. */
    private void addSiteSettingsCustomTabsService(String browserPackageName) {
        ComponentName service = new ComponentName(browserPackageName, "TestCustomTabsService");
        mShadowPackageManager.addServiceIfNotPresent(service);
        IntentFilter filter =
                new IntentFilter("android.support.customtabs.action.CustomTabsService");
        filter.addCategory(CATEGORY_LAUNCH_WEBAPK_SITE_SETTINGS);
        mShadowPackageManager.addIntentFilterForService(service, filter);
    }

    /**
     * Launches WebAPK with the given intent and configuration. Tests that the host browser is
     * launched and which activities are enabled after the browser launch.
     *
     * @param opaqueMainActivityInitiallyEnabled Whether H2OOpaqueActivity is enabled at the
     *     beginning of the test case.
     * @param launchIntent Intent to launch.
     * @param launchActivity Activity which should receive the launch intent.
     * @return List of launched activity intents (including the host browser launch intent).
     */
    private ArrayList<Intent> launchAndCheckBrowserLaunched(
            boolean opaqueMainActivityInitiallyEnabled,
            Intent launchIntent,
            Class<? extends Activity> launchActivity) {
        return launchAndCheckBrowserLaunched(
                opaqueMainActivityInitiallyEnabled,
                launchIntent,
                launchActivity,
                /* beforeActivityLaunch= */ intent -> {},
                /* launchedActivities= */ new ArrayList<>());
    }

    /**
     * Same as above, but runs `beforeActivityLaunch` on each intent in the chain before its
     * activity is created, and collects the created activities in `launchedActivities`.
     */
    private ArrayList<Intent> launchAndCheckBrowserLaunched(
            boolean opaqueMainActivityInitiallyEnabled,
            Intent launchIntent,
            Class<? extends Activity> launchActivity,
            Consumer<Intent> beforeActivityLaunch,
            List<Activity> launchedActivities) {
        changeEnabledActivity(
                opaqueMainActivityInitiallyEnabled
                        ? H2OOpaqueMainActivity.class
                        : H2OMainActivity.class);

        installBrowser(BROWSER_PACKAGE_NAME);

        return runActivityChain(
                launchIntent,
                launchActivity,
                BROWSER_PACKAGE_NAME,
                beforeActivityLaunch,
                launchedActivities);
    }

    /**
     * Sets the passed-in activity to be enabled and disables the other activities which handle the
     * main intent.
     */
    private void changeEnabledActivity(Class<? extends Activity> selectedActivityClass) {
        boolean enableOpaqueActivity =
                selectedActivityClass.getName().equals(H2OOpaqueMainActivity.class.getName());
        changeWebApkActivityEnabledSetting(
                mPackageManager,
                H2OOpaqueMainActivity.class,
                enableOpaqueActivity
                        ? PackageManager.COMPONENT_ENABLED_STATE_ENABLED
                        : PackageManager.COMPONENT_ENABLED_STATE_DISABLED);
        changeWebApkActivityEnabledSetting(
                mPackageManager,
                H2OMainActivity.class,
                enableOpaqueActivity
                        ? PackageManager.COMPONENT_ENABLED_STATE_DISABLED
                        : PackageManager.COMPONENT_ENABLED_STATE_ENABLED);
    }

    /** Checks that the passed-in activity is the only enabled main intent handler. */
    private void assertOnlyEnabledMainIntentHandler(
            Class<? extends Activity> expectedEnabledActivity) {
        boolean expectedOpaqueActivityEnabled =
                expectedEnabledActivity.getName().equals(H2OOpaqueMainActivity.class.getName());
        Assert.assertEquals(
                expectedOpaqueActivityEnabled,
                isWebApkActivityEnabled(mPackageManager, H2OOpaqueMainActivity.class));
        Assert.assertEquals(
                !expectedOpaqueActivityEnabled,
                isWebApkActivityEnabled(mPackageManager, H2OMainActivity.class));
    }

    /** Changes whether the passed in WebAPK activity is enabled. */
    private static void changeWebApkActivityEnabledSetting(
            PackageManager packageManager, Class<? extends Activity> activity, int enabledSetting) {
        ComponentName component = new ComponentName(sWebApkPackageName, activity.getName());
        packageManager.setComponentEnabledSetting(
                component, enabledSetting, PackageManager.DONT_KILL_APP);
    }

    /** Returns whether the passed in WebAPK activity is enabled. */
    private static boolean isWebApkActivityEnabled(
            PackageManager packageManager, Class<? extends Activity> activity) {
        ComponentName component = new ComponentName(sWebApkPackageName, activity.getName());
        int enabledSetting = packageManager.getComponentEnabledSetting(component);
        return (enabledSetting == PackageManager.COMPONENT_ENABLED_STATE_ENABLED);
    }

    /**
     * Launches activity with the given intent. Runs till the browser package is launched. Returns
     * the chain of launched activities (including the browser launch).
     */
    private ArrayList<Intent> runActivityChain(
            Intent launchIntent, Class<? extends Activity> launchActivity, String browserPackage) {
        return runActivityChain(
                launchIntent,
                launchActivity,
                browserPackage,
                /* beforeActivityLaunch= */ intent -> {},
                /* launchedActivities= */ new ArrayList<>());
    }

    /**
     * Same as above, but runs `beforeActivityLaunch` on each intent before its activity is created,
     * and collects the created activities in `launchedActivities`.
     */
    @SuppressWarnings("unchecked")
    private ArrayList<Intent> runActivityChain(
            Intent launchIntent,
            Class<? extends Activity> launchActivity,
            String browserPackage,
            Consumer<Intent> beforeActivityLaunch,
            List<Activity> launchedActivities) {
        ArrayList<Intent> activityIntentChain = new ArrayList<>();

        // Android modifies the intent when the intent is used to launch an activity. Clone the
        // intent so as not to affect test cases which use the same intent.
        launchedActivities.add(buildActivityFully(launchActivity, (Intent) launchIntent.clone()));
        for (; ; ) {
            Intent startedActivityIntent = mShadowApplication.getNextStartedActivity();
            if (startedActivityIntent == null) break;

            activityIntentChain.add(startedActivityIntent);

            if (intentIsForBrowser(startedActivityIntent, browserPackage)) {
                if (!startedActivityIntent.hasExtra(WebApkConstants.EXTRA_RELAUNCH)) break;

                // Emulate host browser relaunch behaviour.
                String startUrl = startedActivityIntent.getStringExtra(WebApkConstants.EXTRA_URL);
                Intent relaunchIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(startUrl));
                relaunchIntent.setComponent(
                        new ComponentName(
                                sWebApkPackageName,
                                H2OTransparentLauncherActivity.class.getName()));
                Bundle startedActivityExtras = startedActivityIntent.getExtras();
                if (startedActivityExtras != null) {
                    relaunchIntent.putExtras(startedActivityExtras);
                }
                relaunchIntent.setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
                mAppContext.startActivity(relaunchIntent);
                RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
                continue;
            }

            Class<? extends Activity> startedActivityClass = null;
            try {
                startedActivityClass =
                        (Class<? extends Activity>)
                                Class.forName(startedActivityIntent.getComponent().getClassName());
            } catch (ClassNotFoundException e) {
                throw new RuntimeException(e);
            }
            beforeActivityLaunch.accept(startedActivityIntent);
            launchedActivities.add(buildActivityFully(startedActivityClass, startedActivityIntent));
        }
        return activityIntentChain;
    }

    private static boolean intentIsForBrowser(Intent intent, String browserPackage) {
        return browserPackage.equals(intent.getPackage())
                || (intent.getComponent() != null
                        && browserPackage.equals(intent.getComponent().getPackageName()));
    }

    private static Activity buildActivityFully(
            Class<? extends Activity> activityClass, Intent intent) {
        ActivityController<? extends Activity> controller =
                Robolectric.buildActivity(activityClass, intent);
        setAppTaskTopActivity(controller.get().getTaskId(), controller.get());
        controller.create().start().resume().visible();
        RobolectricUtil.runAllBackgroundAndUiIncludingDelayed();
        return controller.get();
    }

    /** Installs browser with the given package name and version. */
    private void installBrowser(String browserPackageName) {
        mTestBrowserInstaller.uninstallBrowser(browserPackageName);
        mTestBrowserInstaller.installModernBrowser(browserPackageName);
        if (mBrowserSupportsSiteSettings) {
            addSiteSettingsCustomTabsService(browserPackageName);
        }
    }

    private static void setAppTaskTopActivity(int taskId, Activity topActivity) {
        ActivityManager.RecentTaskInfo recentTaskInfo = new ActivityManager.RecentTaskInfo();
        recentTaskInfo.id = taskId;
        recentTaskInfo.topActivity = topActivity.getComponentName();
        ActivityManager.AppTask appTask = Mockito.mock(ActivityManager.AppTask.class);
        Mockito.when(appTask.getTaskInfo()).thenReturn(recentTaskInfo);

        ArrayList<ActivityManager.AppTask> appTasks = new ArrayList<>();
        appTasks.add(appTask);

        ActivityManager activityManager =
                (ActivityManager)
                        RuntimeEnvironment.getApplication()
                                .getSystemService(Context.ACTIVITY_SERVICE);
        ShadowActivityManager shadowActivityManager = Shadows.shadowOf(activityManager);
        shadowActivityManager.setAppTasks(appTasks);
    }
}
