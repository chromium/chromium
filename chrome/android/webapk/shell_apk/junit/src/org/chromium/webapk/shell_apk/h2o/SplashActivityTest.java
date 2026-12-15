// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.webapk.shell_apk.h2o;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.Application;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.view.ViewGroup;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowActivity;
import org.robolectric.shadows.ShadowActivityManager;
import org.robolectric.shadows.ShadowApplication;
import org.robolectric.shadows.ShadowPackageManager;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.components.webapk.lib.common.WebApkMetaDataKeys;
import org.chromium.webapk.lib.common.WebApkCommonUtils;
import org.chromium.webapk.shell_apk.HostBrowserUtils.PackageNameAndComponentName;
import org.chromium.webapk.shell_apk.LaunchHostBrowserSelector;
import org.chromium.webapk.shell_apk.WebApkSharedPreferences;
import org.chromium.webapk.test.WebApkTestHelper;

import java.io.InputStream;
import java.util.Arrays;

/** Tests for {@link SplashActivity}. */
@RunWith(BaseRobolectricTestRunner.class)
public final class SplashActivityTest {
    public static final String BROWSER_PACKAGE_NAME = "com.google.android.apps.chrome";

    private static final int MODERN_BROWSER_VERSION = 10000;

    // Theme colors in the WebAPK metadata format. #000080 and #FFFFFF.
    private static final String DARK_COLOR = "4278190208L";
    private static final String LIGHT_COLOR = "4294967295L";

    // Mirrors of hidden constants in android.app.ActivityOptions.
    private static final String KEY_ANIM_TYPE = "android:activity.animType";
    private static final String KEY_ANIM_ENTER_RES_ID = "android:activity.animEnterRes";
    private static final String KEY_ANIM_EXIT_RES_ID = "android:activity.animExitRes";
    private static final int ANIM_CUSTOM = 1;

    private LaunchHostBrowserSelector.Callback mLaunchHostBrowserSelectorCallback;
    private boolean mLaunchHostBrowserSelectorDialogNeeded;

    private ShadowActivityManager mShadowActivityManager;
    private ShadowApplication mShadowApplication;
    private ShadowPackageManager mShadowPackageManager;

    @Before
    public void setUp() {
        Context appContext = ApplicationProvider.getApplicationContext();
        ActivityManager activityManager =
                (ActivityManager) appContext.getSystemService(Context.ACTIVITY_SERVICE);
        mShadowActivityManager = Shadows.shadowOf(activityManager);
        mShadowApplication = shadowOf((Application) ApplicationProvider.getApplicationContext());
        mShadowPackageManager = Shadows.shadowOf(appContext.getPackageManager());

        mLaunchHostBrowserSelectorDialogNeeded = false;
        LaunchHostBrowserSelector.setMockForTesting(
                (callback) -> {
                    if (!mLaunchHostBrowserSelectorDialogNeeded) {
                        callback.onBrowserSelected(
                                new PackageNameAndComponentName(BROWSER_PACKAGE_NAME),
                                /* dialogShown= */ false);
                        return;
                    }
                    mLaunchHostBrowserSelectorCallback = callback;
                });

        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.START_URL, "https://pwa.rocks/");
        metadata.putBoolean(WebApkMetaDataKeys.IS_ARC_CHROMEOS, false);
        WebApkTestHelper.registerWebApkWithMetaData(appContext.getPackageName(), metadata, null);

        // Install browser.
        mShadowPackageManager.addPackage(
                newPackageInfo(BROWSER_PACKAGE_NAME, MODERN_BROWSER_VERSION));
    }

    @After
    public void tearDown() {
        LaunchHostBrowserSelector.setMockForTesting(null);
    }

    // Test common cases that SplashActivity:
    // - Does not finish itself when the WebAPK is launched from the app list.
    // - Finishes itself when the user backs out of the activity stacked on top.
    @Test
    public void testNormalLaunch() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(
                splashActivityController.get().getTaskId(), splashActivityController.get());

        // ActivityController#visible() attaches the activity to the window.
        splashActivityController.create(null).visible().resume();
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mShadowApplication.getNextStartedActivity());
        assertFalse(splashActivityController.get().isFinishing());

        splashActivityController.get().onActivityResult(0, 0, null);
        splashActivityController.pause().resume();
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(splashActivityController.get().isFinishing());
    }

    // Test that SplashActivity finishes itself when:
    // - the user backs out of the activity stacked on top
    // AND
    // - the activity is recreated because it was previously killed by the Android OS due to memory
    //   pressure.
    @Test
    public void testWebApkKilledByOomFinishOnBack() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(
                splashActivityController.get().getTaskId(), splashActivityController.get());

        splashActivityController.create(new Bundle()).visible();
        splashActivityController.get().onActivityResult(0, 0, null);
        splashActivityController.resume();
        RobolectricUtil.runAllBackgroundAndUi();
        assertNull(mShadowApplication.getNextStartedActivity());
        assertTrue(splashActivityController.get().isFinishing());
    }

    // Test that SplashActivity does not finish itself when:
    // - the choose-host-browser dialog is up
    // AND
    // - the activity is recreated because it was previously killed by the Android OS due to memory
    //   pressure.
    @Test
    public void testWebApkKilledByOomHostBrowserNotSelected() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(
                splashActivityController.get().getTaskId(), splashActivityController.get());
        mLaunchHostBrowserSelectorDialogNeeded = true;

        splashActivityController.create(new Bundle()).visible();
        // Dialog shown, LaunchHostBrowserSelector callback called after Activity#onResume()
        splashActivityController.resume();
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mLaunchHostBrowserSelectorCallback);
        mLaunchHostBrowserSelectorCallback.onBrowserSelected(
                new PackageNameAndComponentName(BROWSER_PACKAGE_NAME), /* dialogShown= */ true);
        mLaunchHostBrowserSelectorCallback = null;
        RobolectricUtil.runAllBackgroundAndUi();
        assertNotNull(mShadowApplication.getNextStartedActivity());
        assertFalse(splashActivityController.get().isFinishing());
    }

    // Test that SplashActivity does not finish itself when:
    // - the WebAPK is launched from Android Recents on Android O+
    // AND
    // - the activity is recreated because it was previously killed by the Android OS due to memory
    //   pressure.
    // On pre-O, the activity stacked on top of SplashActivity is recreated but SplashActivity isn't
    // when the user taps the WebAPK in Android recents.
    @Test
    public void testWebApkKilledByOomRecreatedViaRecentsAndroidOPlus() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(splashActivityController.get().getTaskId(), new Activity());

        splashActivityController.create(new Bundle()).visible().resume();
        RobolectricUtil.runAllBackgroundAndUi();
        assertNull(mShadowApplication.getNextStartedActivity());
        assertFalse(splashActivityController.get().isFinishing());
        assertFalse(splashActivityController.get().hasScreenshotForTesting());
    }

    // Test that SplashActivity does not finish itself when:
    // - the WebAPK is launched from a deep link.
    // AND
    // - the WebAPK is already running, but SplashActivity is not running because it was killed by
    //   the Android OS due to memory pressure.
    @Test
    public void testDeepLink() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(splashActivityController.get().getTaskId(), new Activity());

        splashActivityController.create(new Bundle()).visible();
        splashActivityController.newIntent(new Intent());
        splashActivityController.get().onActivityResult(0, 0, null);
        splashActivityController.resume();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mShadowApplication.getNextStartedActivity());
        assertFalse(splashActivityController.get().isFinishing());
    }

    /**
     * Test that SplashActivity does not finish itself when it receives onActivityResult() prior to
     * onNewIntent().
     */
    @Test
    public void testActivityResultBeforeNewIntent() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(splashActivityController.get().getTaskId(), new Activity());

        splashActivityController.create(new Bundle()).visible();
        splashActivityController.get().onActivityResult(0, 0, null);
        splashActivityController.newIntent(new Intent());
        splashActivityController.resume();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mShadowApplication.getNextStartedActivity());
        assertFalse(splashActivityController.get().isFinishing());
    }

    // The theme color tests below run pre-Android S. On Android S+, the full-window splash makes
    // the status bar transparent and picks its icon color for the splash background color instead;
    // see testAndroidSFullWindowSplashStatusBarUsesBackgroundColor().

    /**
     * Test that SplashActivity sets the correct dark theme color when the system is in night mode
     * and the dark theme color is valid.
     */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.R, qualifiers = "night")
    public void testSplashScreenStatusBarWhenNightModeAndValidDarkThemeColor() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(splashActivityController.get().getTaskId(), new Activity());

        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.DARK_THEME_COLOR, "4280295456L");
        splashActivityController.get().updateStatusBar(metadata);
        assertEquals(
                Color.parseColor("#202020"),
                splashActivityController.get().getWindow().getStatusBarColor());
        // The icon color must follow the dark status bar color (light icons), not the default
        // white light-mode color (dark icons).
        int systemUiVisibility =
                splashActivityController
                        .get()
                        .getWindow()
                        .getDecorView()
                        .getRootView()
                        .getSystemUiVisibility();
        assertEquals(0, systemUiVisibility & View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR);
    }

    /**
     * Test that SplashActivity sets the light theme color when the system is in night mode and the
     * dark theme color is invalid.
     */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.R, qualifiers = "night")
    public void testSplashScreenStatusBarWhenNightModeAndiInvalidDarkThemeColor() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(splashActivityController.get().getTaskId(), new Activity());

        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.THEME_COLOR, "4286611584L");
        metadata.putString(WebApkMetaDataKeys.DARK_THEME_COLOR, "");
        splashActivityController.get().updateStatusBar(metadata);
        assertEquals(
                Color.parseColor("#808080"),
                splashActivityController.get().getWindow().getStatusBarColor());
    }

    /**
     * Test that SplashActivity sets the light theme color when the system is in night mode and the
     * dark theme color is missing.
     */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.R, qualifiers = "night")
    public void testSplashScreenStatusBarWhenNightModeAndMissingDarkThemeColor() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(splashActivityController.get().getTaskId(), new Activity());

        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.THEME_COLOR, "4286611584L");
        splashActivityController.get().updateStatusBar(metadata);
        assertEquals(
                Color.parseColor("#808080"),
                splashActivityController.get().getWindow().getStatusBarColor());
    }

    /**
     * Test that SplashActivity sets the default black theme color when the system is in night mode
     * and both theme colors are invalid.
     */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.R, qualifiers = "night")
    public void testSplashScreenStatusBarWhenNightModeAndAllThemeColorsInvalid() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(splashActivityController.get().getTaskId(), new Activity());

        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.THEME_COLOR, "");
        metadata.putString(WebApkMetaDataKeys.DARK_THEME_COLOR, "");
        splashActivityController.get().updateStatusBar(metadata);
        assertEquals(
                Color.parseColor("#000000"),
                splashActivityController.get().getWindow().getStatusBarColor());
    }

    /**
     * Test that on Android S+, SplashActivity screenshots its own splash view and launches the host
     * browser right after its first layout, without waiting for the OS splash screen.
     */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.S)
    public void testAndroidSLaunchesWithoutWaitingForOsSplashScreen() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(
                splashActivityController.get().getTaskId(), splashActivityController.get());

        splashActivityController.create(null).visible().resume();
        // Robolectric never calls the OS splash screen's exit animation listener, and
        // runAllBackgroundAndUi() only runs non-delayed tasks, so the launch must wait for neither.
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mShadowApplication.getNextStartedActivity());
        assertNull(mShadowApplication.getNextStartedActivity());

        // The screenshot covers SplashActivity's splash view.
        ViewGroup contentView = splashActivityController.get().findViewById(android.R.id.content);
        View splashView = contentView.getChildAt(0);
        SharedPreferences prefs =
                WebApkSharedPreferences.getPrefs(ApplicationProvider.getApplicationContext());
        assertEquals(
                splashView.getWidth(), prefs.getInt(WebApkSharedPreferences.PREF_SPLASH_WIDTH, -1));
        assertEquals(
                splashView.getHeight(),
                prefs.getInt(WebApkSharedPreferences.PREF_SPLASH_HEIGHT, -1));
        assertFalse(splashActivityController.get().hasScreenshotForTesting());
    }

    /**
     * Test that on Android S+, onNewIntent() re-captures SplashActivity's splash view after layout
     * so that the relaunch uses the updated window dimensions (e.g. after a freeform window resize)
     * and clears the screenshot upon handoff.
     */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.S)
    public void testNewIntentRecapturesSplashAfterWindowResize() throws Exception {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(
                splashActivityController.get().getTaskId(), splashActivityController.get());

        splashActivityController.create(null).visible().resume();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mShadowApplication.getNextStartedActivity());
        ViewGroup contentView = splashActivityController.get().findViewById(android.R.id.content);
        View splashView = contentView.getChildAt(0);
        int initialWidth = splashView.getWidth();
        int initialHeight = splashView.getHeight();

        // Simulate a freeform window resize to dimensions distinct from the initial layout.
        splashActivityController.get().getWindow().setLayout(612, 834);

        splashActivityController.pause();
        splashActivityController.newIntent(new Intent());
        splashActivityController.resume();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mShadowApplication.getNextStartedActivity());
        assertNull(mShadowApplication.getNextStartedActivity());
        assertNotEquals(initialWidth, splashView.getWidth());
        assertNotEquals(initialHeight, splashView.getHeight());
        SharedPreferences prefs =
                WebApkSharedPreferences.getPrefs(ApplicationProvider.getApplicationContext());
        assertEquals(
                splashView.getWidth(), prefs.getInt(WebApkSharedPreferences.PREF_SPLASH_WIDTH, -1));
        assertEquals(
                splashView.getHeight(),
                prefs.getInt(WebApkSharedPreferences.PREF_SPLASH_HEIGHT, -1));

        Robolectric.setupContentProvider(
                SplashContentProvider.class,
                ApplicationProvider.getApplicationContext().getPackageName()
                        + ".SplashContentProvider");
        Uri uri =
                Uri.parse(
                        WebApkCommonUtils.generateSplashContentProviderUri(
                                ApplicationProvider.getApplicationContext().getPackageName()));
        try (InputStream stream =
                ApplicationProvider.getApplicationContext()
                        .getContentResolver()
                        .openInputStream(uri)) {
            RobolectricUtil.runAllBackgroundAndUi();
            assertNotNull(stream);
            byte[] buf = new byte[128];
            assertTrue(stream.read(buf) > 0);
        }

        assertFalse(splashActivityController.get().hasScreenshotForTesting());
    }

    /**
     * Test that on Android S+, the host browser is launched with a custom animation that has no
     * animation resources (instead of FLAG_ACTIVITY_NO_ANIMATION).
     */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.S)
    public void testAndroidSLaunchUsesNoOpCustomAnimation() {
        ShadowActivity.IntentForResult launch = launchAndGetHostBrowserIntentForResult();
        assertEquals(0, launch.intent.getFlags() & Intent.FLAG_ACTIVITY_NO_ANIMATION);
        assertNotNull(launch.options);
        assertEquals(ANIM_CUSTOM, launch.options.getInt(KEY_ANIM_TYPE));
        assertEquals(0, launch.options.getInt(KEY_ANIM_ENTER_RES_ID));
        assertEquals(0, launch.options.getInt(KEY_ANIM_EXIT_RES_ID));
    }

    /** Test that pre-Android S, the host browser is launched with FLAG_ACTIVITY_NO_ANIMATION. */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.R)
    public void testPreSLaunchUsesNoAnimationFlag() {
        ShadowActivity.IntentForResult launch = launchAndGetHostBrowserIntentForResult();
        assertEquals(
                Intent.FLAG_ACTIVITY_NO_ANIMATION,
                launch.intent.getFlags() & Intent.FLAG_ACTIVITY_NO_ANIMATION);
        assertNull(launch.options);
    }

    /**
     * Test that when a new intent arrives while the splash screenshot is still being encoded, the
     * host browser is launched only once.
     */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.S)
    public void testNewIntentWhileEncodingSplashLaunchesHostBrowserOnce() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(
                splashActivityController.get().getTaskId(), splashActivityController.get());

        // visible() runs the first layout and resume() starts encoding the screenshot. Do not run
        // the encoding task yet.
        splashActivityController.create(null).visible().resume();
        assertTrue(RobolectricUtil.getPausedExecutor().hasQueuedTasks());
        assertNull(mShadowApplication.getNextStartedActivity());

        // Android pauses the activity before it delivers the new intent.
        splashActivityController.pause();
        splashActivityController.newIntent(new Intent());
        splashActivityController.resume();
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(mShadowApplication.getNextStartedActivity());
        assertNull(mShadowApplication.getNextStartedActivity());
    }

    /**
     * Test that on Android S+, with the full-window splash, the status bar is transparent and its
     * icon color is picked for the splash background color instead of the theme color.
     */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.S)
    public void testAndroidSFullWindowSplashStatusBarUsesBackgroundColor() {
        ActivityController<SplashActivity> controller =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        controller.create(null);

        // The dark theme color needs light icons. The light splash background color (#C8C8C8)
        // needs dark icons.
        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.THEME_COLOR, DARK_COLOR);
        controller.get().updateStatusBar(metadata);

        assertEquals(Color.TRANSPARENT, controller.get().getWindow().getStatusBarColor());
        assertTrue(usesDarkStatusBarIcons(controller.get()));
    }

    /**
     * Test that on Android S+ in night mode, with the full-window splash, the status bar is
     * transparent and its icon color is picked for the dark splash background color instead of the
     * dark theme color.
     */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.S, qualifiers = "night")
    public void testAndroidSFullWindowSplashStatusBarUsesDarkBackgroundColor() {
        ActivityController<SplashActivity> controller =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        controller.create(null);

        // The light dark theme color needs dark icons. The dark splash background color (#202020)
        // needs light icons.
        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.DARK_THEME_COLOR, LIGHT_COLOR);
        controller.get().updateStatusBar(metadata);

        assertEquals(Color.TRANSPARENT, controller.get().getWindow().getStatusBarColor());
        assertFalse(usesDarkStatusBarIcons(controller.get()));

        // WebAPKs minted without -night resources inflate a light splash background in dark mode.
        // Status bar icons must follow that view background rather than system night mode.
        ViewGroup contentView = controller.get().findViewById(android.R.id.content);
        contentView.getChildAt(0).setBackgroundColor(Color.WHITE);
        controller.get().updateStatusBar(metadata);
        assertTrue(usesDarkStatusBarIcons(controller.get()));
    }

    /** Test that pre-Android S, the status bar uses the theme color. */
    @Test
    @Config(sdk = android.os.Build.VERSION_CODES.R)
    public void testPreSSplashStatusBarUsesThemeColor() {
        ActivityController<SplashActivity> controller =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        controller.create(null);

        Bundle metadata = new Bundle();
        metadata.putString(WebApkMetaDataKeys.THEME_COLOR, DARK_COLOR);
        controller.get().updateStatusBar(metadata);

        assertEquals(Color.rgb(0, 0, 0x80), controller.get().getWindow().getStatusBarColor());
        assertFalse(usesDarkStatusBarIcons(controller.get()));
    }

    /** Returns whether the activity's status bar uses dark icons. */
    private static boolean usesDarkStatusBarIcons(Activity activity) {
        int systemUiVisibility =
                activity.getWindow().getDecorView().getRootView().getSystemUiVisibility();
        return (systemUiVisibility & View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR) != 0;
    }

    /** Launches SplashActivity and returns the intent that it used to launch the host browser. */
    private ShadowActivity.IntentForResult launchAndGetHostBrowserIntentForResult() {
        ActivityController<SplashActivity> splashActivityController =
                Robolectric.buildActivity(SplashActivity.class, new Intent());
        setAppTaskTopActivity(
                splashActivityController.get().getTaskId(), splashActivityController.get());
        splashActivityController.create(null).visible().resume();
        RobolectricUtil.runAllBackgroundAndUi();

        ShadowActivity.IntentForResult launch =
                shadowOf(splashActivityController.get()).getNextStartedActivityForResult();
        assertNotNull(launch);
        return launch;
    }

    /** Sets {@link ActivityManager#getAppTasks()} to have the passed-in top activity. */
    private void setAppTaskTopActivity(int taskId, Activity topActivity) {
        ActivityManager.RecentTaskInfo recentTaskInfo = new ActivityManager.RecentTaskInfo();
        recentTaskInfo.id = taskId;
        recentTaskInfo.topActivity = topActivity.getComponentName();
        ActivityManager.AppTask appTask = mock(ActivityManager.AppTask.class);
        when(appTask.getTaskInfo()).thenReturn(recentTaskInfo);

        mShadowActivityManager.setAppTasks(Arrays.asList(appTask));
    }

    private static PackageInfo newPackageInfo(String packageName, int version) {
        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = packageName;
        packageInfo.versionName = version + ".";
        packageInfo.applicationInfo = new ApplicationInfo();
        packageInfo.applicationInfo.packageName = packageName;
        packageInfo.applicationInfo.metaData = new Bundle();
        return packageInfo;
    }
}
