// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.webapk.shell_apk.h2o;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.Pair;
import android.view.View;
import android.view.ViewTreeObserver;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.webapk.lib.common.WebApkMetaDataKeys;
import org.chromium.webapk.lib.common.WebApkMetaDataUtils;
import org.chromium.webapk.shell_apk.HostBrowserLauncher;
import org.chromium.webapk.shell_apk.HostBrowserLauncherParams;
import org.chromium.webapk.shell_apk.HostBrowserUtils;
import org.chromium.webapk.shell_apk.HostBrowserUtils.PackageNameAndComponentName;
import org.chromium.webapk.shell_apk.LaunchHostBrowserSelector;
import org.chromium.webapk.shell_apk.WebApkUtils;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;

/** Displays splash screen. */
@NullMarked
public class SplashActivity extends Activity {
    /** Task to screenshot and encode splash. */
    @SuppressWarnings("NoAndroidAsyncTaskCheck")
    private android.os.@Nullable AsyncTask mScreenshotSplashTask;

    @IntDef({ActivityResult.NONE, ActivityResult.CANCELED, ActivityResult.IGNORE})
    @Retention(RetentionPolicy.SOURCE)
    private @interface ActivityResult {
        int NONE = 0;
        int CANCELED = 1;
        int IGNORE = 2;
    }

    private SplashUtils.@Nullable Screenshot mScreenshot;

    private @Nullable HostBrowserLauncherParams mParams;
    private @ActivityResult int mResult;
    private @Nullable View mSplashView;
    private ViewTreeObserver.@Nullable OnGlobalLayoutListener mSplashLayoutListener;

    /**
     * Whether the splash spans the full window, including the system and caption bar regions. True
     * on Android S+, where the OS starting window, this activity's splash view and the screenshot
     * sent to the host browser all span the full window. Chrome with crrev.com/c/8411285 shows the
     * screenshot of shell versions 198+ without inset padding.
     */
    private boolean mUseFullWindowSplash;

    private final LaunchTrigger mLaunchTrigger = new LaunchTrigger(this::encodeSplashInBackground);

    @Override
    protected void onCreate(@Nullable Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        mUseFullWindowSplash = Build.VERSION.SDK_INT >= Build.VERSION_CODES.S;

        // With the full-window splash, draw edge-to-edge to match the OS starting window and
        // Chrome's SameTaskWebApkActivity.
        if (mUseFullWindowSplash) {
            getWindow().setDecorFitsSystemWindows(false);
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            // The OS splash screen can go away without an exit animation because this activity's
            // own splash view, which looks the same, is underneath it. The listener is harmless
            // when the OS shows no splash screen or does not hand it over, so register it for every
            // launch, including data intents (shortcuts, deep links).
            SplashUtilsForS.skipSplashScreenExitAnimation(this);
        }
        // On Android O+, if:
        // - Chrome is translucent
        // AND
        // - Both the WebAPK and Chrome have been killed by the Android out-of-memory killer
        // both the SplashActivity and the browser activity are created when the user selects the
        // WebAPK in Android Recents. Inflate the splash view without taking a screenshot or
        // re-launching the host browser.
        boolean isTopActivity =
                new ComponentName(this, SplashActivity.class)
                        .equals(WebApkUtils.fetchTopActivityComponent(this, getTaskId()));
        showSplashScreen(/* screenshotOnLayout= */ isTopActivity);
        if (!isTopActivity) {
            return;
        }

        final long splashAddedToLayoutTimeMs = SystemClock.elapsedRealtime();
        selectHostBrowser(splashAddedToLayoutTimeMs);
    }

    @Override
    public void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (mResult != ActivityResult.IGNORE && resultCode == Activity.RESULT_CANCELED) {
            mResult = ActivityResult.CANCELED;
        }
    }

    @Override
    public void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);

        // Clear flag set by SplashActivity#onActivityResult()
        // The host browser activity is killed - triggering SplashActivity#onActivityResult()
        // - when SplashActivity gets a new intent because SplashActivity has launchMode
        // "singleTask".
        mResult = ActivityResult.IGNORE;

        // The new intent restarts the launch. Cancel any pending encoding task from the previous
        // launch so that it does not launch the host browser too, and re-capture this activity's
        // splash view after layout in case the window was resized.
        cancelScreenshotSplashTask();
        mScreenshot = null;
        mLaunchTrigger.reset();
        View splashView = mSplashView;
        if (splashView != null) {
            listenForSplashLayout(splashView);
            splashView.requestLayout();
        }

        selectHostBrowser(/* splashShownTimeMs= */ -1);
    }

    @Override
    public void onResume() {
        super.onResume();

        // If Activity#onActivityResult() will be called, it will be called prior to the
        // activity being resumed.
        if (mResult == ActivityResult.CANCELED) {
            finish();
            return;
        }

        mResult = ActivityResult.NONE;
        mLaunchTrigger.onWillLaunch();
    }

    @Override
    public void onDestroy() {
        removeSplashLayoutListener();
        mSplashView = null;
        SplashContentProvider.clearCache();
        cancelScreenshotSplashTask();
        mScreenshot = null;
        super.onDestroy();
    }

    private void selectHostBrowser(final long splashShownTimeMs) {
        new LaunchHostBrowserSelector(this)
                .selectHostBrowser(
                        new LaunchHostBrowserSelector.Callback() {
                            @Override
                            public void onBrowserSelected(
                                    @Nullable PackageNameAndComponentName
                                            hostBrowserPackageNameAndComponentName,
                                    boolean dialogShown) {
                                if (hostBrowserPackageNameAndComponentName == null) {
                                    finish();
                                    return;
                                }
                                HostBrowserLauncherParams params =
                                        HostBrowserLauncherParams.createForIntent(
                                                SplashActivity.this,
                                                getIntent(),
                                                hostBrowserPackageNameAndComponentName,
                                                dialogShown,
                                                /* launchTimeMs= */ -1,
                                                splashShownTimeMs);
                                onHostBrowserSelected(params);
                            }
                        });
    }

    private void showSplashScreen(boolean screenshotOnLayout) {
        Bundle metadata = WebApkUtils.readMetaData(this);
        assert metadata != null;

        int orientation =
                WebApkUtils.computeNaturalScreenLockOrientationFromMetaData(this, metadata);
        if (orientation != ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED) {
            setRequestedOrientation(orientation);
        }

        final View splashView;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            splashView = SplashUtilsForS.createSplashView(this);
        } else {
            splashView = SplashUtils.createSplashView(this);
        }
        mSplashView = splashView;
        updateStatusBar(metadata);
        if (screenshotOnLayout) {
            listenForSplashLayout(splashView);
        }
        setContentView(splashView);
    }

    private void listenForSplashLayout(final View splashView) {
        removeSplashLayoutListener();
        ViewTreeObserver.OnGlobalLayoutListener listener =
                new ViewTreeObserver.OnGlobalLayoutListener() {
                    @Override
                    public void onGlobalLayout() {
                        if (splashView.getWidth() == 0 || splashView.getHeight() == 0) {
                            return;
                        }

                        removeSplashLayoutListener();
                        mScreenshot =
                                new SplashUtils.Screenshot(
                                        SplashUtils.screenshotView(
                                                splashView,
                                                mUseFullWindowSplash,
                                                SplashContentProvider.MAX_TRANSFER_SIZE_BYTES),
                                        splashView.getWidth(),
                                        splashView.getHeight());
                        mLaunchTrigger.onSplashScreenReady();
                    }
                };
        mSplashLayoutListener = listener;
        splashView.getViewTreeObserver().addOnGlobalLayoutListener(listener);
    }

    private void removeSplashLayoutListener() {
        View splashView = mSplashView;
        ViewTreeObserver.OnGlobalLayoutListener listener = mSplashLayoutListener;
        if (splashView != null && listener != null) {
            ViewTreeObserver vto = splashView.getViewTreeObserver();
            if (vto.isAlive()) {
                vto.removeOnGlobalLayoutListener(listener);
            }
        }
        mSplashLayoutListener = null;
    }

    boolean hasScreenshotForTesting() {
        return mScreenshot != null;
    }

    /** Cancels the splash encoding task, if any. Cancelled tasks do not launch the host browser. */
    private void cancelScreenshotSplashTask() {
        if (mScreenshotSplashTask != null) {
            mScreenshotSplashTask.cancel(false);
            mScreenshotSplashTask = null;
        }
    }

    /** Sets the the color of the status bar and status bar icons. */
    @VisibleForTesting
    void updateStatusBar(Bundle metadata) {
        if (mUseFullWindowSplash) {
            // The splash is drawn behind the status bar. The OS starting window shows the splash
            // background color there, with dark icons iff that color's luminance is above 0.5
            // (ContrastColorUtil#isColorLight()). Read the splash view's background rather than
            // WebApkUtils#inDarkMode() because WebAPKs minted without -night resources show a light
            // splash screen even in dark mode.
            int backgroundColor = SplashUtilsForS.getBackgroundColor(mSplashView, this);
            WebApkUtils.setStatusBarColor(this, Color.TRANSPARENT);
            WebApkUtils.setStatusBarIconColor(
                    getWindow().getDecorView().getRootView(),
                    Color.luminance(backgroundColor) > 0.5f,
                    this);
            return;
        }

        int statusBarColor =
                (int)
                        WebApkMetaDataUtils.getLongFromMetaData(
                                metadata, WebApkMetaDataKeys.THEME_COLOR, Color.WHITE);
        int defaultDarkStatusBarColor =
                (int)
                        WebApkMetaDataUtils.getLongFromMetaData(
                                metadata, WebApkMetaDataKeys.THEME_COLOR, Color.BLACK);
        int darkStatusBarColor =
                (int)
                        WebApkMetaDataUtils.getLongFromMetaData(
                                metadata,
                                WebApkMetaDataKeys.DARK_THEME_COLOR,
                                defaultDarkStatusBarColor);
        int effectiveStatusBarColor =
                WebApkUtils.inDarkMode(this) ? darkStatusBarColor : statusBarColor;
        WebApkUtils.setStatusBarColor(this, effectiveStatusBarColor);
        boolean needsDarkStatusBarIcons =
                !WebApkUtils.shouldUseLightForegroundOnBackground(effectiveStatusBarColor);
        WebApkUtils.setStatusBarIconColor(
                getWindow().getDecorView().getRootView(), needsDarkStatusBarIcons, this);
    }

    /** Called once the host browser has been selected. */
    private void onHostBrowserSelected(@Nullable HostBrowserLauncherParams params) {
        if (params == null) {
            finish();
            return;
        }

        Context appContext = getApplicationContext();

        if (!HostBrowserUtils.shouldIntentLaunchSplashActivity(params)) {
            HostBrowserLauncher.launch(this, params);
            H2OLauncher.changeEnabledComponentsAndKillShellApk(
                    appContext,
                    new ComponentName(appContext, H2OMainActivity.class),
                    new ComponentName(appContext, H2OOpaqueMainActivity.class));
            finish();
            return;
        }

        mParams = params;
        mLaunchTrigger.onHostBrowserSelected();
    }

    /**
     * Launches the host browser on top of {@link SplashActivity}.
     *
     * @param splashEncoded Encoded splash screenshot.
     * @param encodingFormat The screenshot's encoding format.
     * @param splashWidth The logical width of the area that the screenshot covers.
     * @param splashHeight The logical height of the area that the screenshot covers.
     */
    private void launch(
            byte @Nullable [] splashEncoded,
            Bitmap.CompressFormat encodingFormat,
            int splashWidth,
            int splashHeight) {
        SplashContentProvider.cache(this, splashEncoded, encodingFormat, splashWidth, splashHeight);
        assert mParams != null;
        H2OLauncher.launch(this, mParams);
        mParams = null;
    }

    /** Encodes the splash screenshot on a background thread and then launches. */
    @SuppressWarnings("NoAndroidAsyncTaskCheck")
    private void encodeSplashInBackground() {
        SplashUtils.Screenshot screenshot = mScreenshot;
        mScreenshot = null;
        int splashWidth = screenshot != null ? screenshot.width : 0;
        int splashHeight = screenshot != null ? screenshot.height : 0;
        Bitmap bitmap = screenshot != null ? screenshot.bitmap : null;
        if (bitmap == null) {
            launch(null, Bitmap.CompressFormat.PNG, splashWidth, splashHeight);
            return;
        }

        mScreenshotSplashTask =
                new android.os.AsyncTask<
                        Void, Void, @Nullable Pair<byte[], Bitmap.CompressFormat>>() {
                    @Override
                    protected @Nullable Pair<byte[], Bitmap.CompressFormat> doInBackground(
                            Void... args) {
                        try (ByteArrayOutputStream out = new ByteArrayOutputStream()) {
                            Bitmap.CompressFormat encodingFormat =
                                    SplashUtils.selectBitmapEncoding(
                                            bitmap.getWidth(), bitmap.getHeight());
                            bitmap.compress(encodingFormat, 100, out);
                            return Pair.create(out.toByteArray(), encodingFormat);
                        } catch (IOException e) {
                        }
                        return null;
                    }

                    @Override
                    protected void onPostExecute(
                            @Nullable Pair<byte[], Bitmap.CompressFormat> splashEncoded) {
                        mScreenshotSplashTask = null;
                        launch(
                                (splashEncoded == null) ? null : splashEncoded.first,
                                (splashEncoded == null)
                                        ? Bitmap.CompressFormat.PNG
                                        : splashEncoded.second,
                                splashWidth,
                                splashHeight);
                    }

                    // Do nothing if task was cancelled.
                }.executeOnExecutor(android.os.AsyncTask.THREAD_POOL_EXECUTOR);
    }
}
