// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_browsertests_apk;

import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.os.Build;
import android.view.View;
import android.view.WindowManager;

import org.chromium.base.FileUtils;
import org.chromium.base.PathUtils;
import org.chromium.base.library_loader.LibraryProcessType;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.gtest_apk.NativeTestIntent;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.multiwindow.MultiInstancePersistentStore;
import org.chromium.chrome.browser.tabpersistence.TabStateDirectory;
import org.chromium.content_public.browser.BrowserStartupController;
import org.chromium.content_public.browser.BrowserStartupController.StartupCallback;
import org.chromium.content_public.browser.BrowserStartupController.StartupMetrics;
import org.chromium.native_test.NativeBrowserTest;
import org.chromium.native_test.NativeTest;

import java.io.File;

/** Android activity for running chrome browser tests. */
public class ChromeBrowserTestsActivity extends ChromeTabbedActivity {
    private static final String TAG = "browser_test";

    // Whether the windows and tabs that earlier tests left on record have been cleared. That is
    // done only for the first activity of the test process, not for windows that the test opens
    // or for an activity that is recreated, so that it does not wipe what the test itself made.
    private static boolean sWindowStateCleared;

    private final NativeTest mTest = new NativeTest();
    private boolean mTeardownStarted;

    @Override
    protected void onPreCreate() {
        // The browser keeps track of its windows, and of their tabs, outside the user data dir,
        // so deleting that dir does not make it forget them. A window that a test closed stays on
        // record as a recently closed one, and the next test would take it over instead of
        // starting with a new window, and get its tabs. Forget the windows here, as this activity
        // is given its window before performPreInflationStartup() runs.
        if (!sWindowStateCleared
                && !getIntent().getBooleanExtra(NativeTestIntent.EXTRA_KEEP_USER_DATA_DIR, false)) {
            MultiInstancePersistentStore.resetForTesting();
            File[] tabStateFiles = TabStateDirectory.getOrCreateBaseStateDirectory().listFiles();
            if (tabStateFiles != null) {
                for (File file : tabStateFiles) {
                    FileUtils.recursivelyDeleteFile(file, FileUtils.DELETE_ALL);
                }
            }
            removeLeftoverTasks();
        }
        sWindowStateCleared = true;
        super.onPreCreate();
    }

    /**
     * Removes the Recents tasks that earlier tests in the shard left behind, e.g. for windows they
     * opened in a new task.
     */
    private void removeLeftoverTasks() {
        ActivityManager activityManager =
                (ActivityManager) getSystemService(Context.ACTIVITY_SERVICE);
        int currentTaskId = getTaskId();
        for (ActivityManager.AppTask task : activityManager.getAppTasks()) {
            try {
                ActivityManager.RecentTaskInfo taskInfo = task.getTaskInfo();
                // A task that is being removed may no longer report its info.
                if (taskInfo != null && taskInfo.taskId != currentTaskId) {
                    task.finishAndRemoveTask();
                }
            } catch (IllegalArgumentException e) {
                // The task was already removed.
            }
        }
    }

    @Override
    public void performPreInflationStartup() {
        // These steps for NativeTest are usually performed in onCreate, but we can not
        // override onCreate in this class since a super class marks it as final. The
        // performPreInflationStartup() steps is another early step in initialization of the
        // activity so we do that here.
        mTest.preCreate(this);
        super.performPreInflationStartup();
        // Sets up the command line for tests.
        mTest.postCreate(this);
        // Append things we want for Android-based browser tests. C++ will also append things.
        for (String flag : NativeBrowserTest.BROWSER_TESTS_FLAGS) {
            mTest.appendCommandLineFlags(flag);
        }
        mTest.appendCommandLineFlags(
                "--remote-debugging-socket-name android_browsertests_devtools_remote");

        // Explicitly set the "--user-data-dir" switch to a private data dir
        // so that c++ test won't create the temp dir.
        // This is to keep the private data dir when needed, e.g. PRE tests.
        String userDataDirFlag = "--user-data-dir=" + getPrivateDataDirectory();
        mTest.appendCommandLineFlags(userDataDirFlag);

        if (!mTest.shouldKeepUserDataDir()) {
            NativeBrowserTest.deletePrivateDataDirectory(getPrivateDataDirectory());
        }

        // Replace ContentMain() with running our NativeTest suite.
        BrowserStartupController.getInstance()
                .setContentMainCallbackForTests(
                        () -> {
                            // This jumps into C++ to set up and run the test harness. The test
                            // harness runs ContentMain()-equivalent code, and then waits for
                            // javaStartupTasksComplete() to be called. We delay that until
                            // finishNativeInitialization() is done which marks the end of the
                            // startup tasks posted from C++ in ContentMain()
                            // and then by Java in
                            // BrowserStartupControllerImpl::browserStartupComplete().
                            mTest.postStart(this, false);
                        });
    }

    @Override
    protected void doLayoutInflation() {
        // Delay layout inflation until the C++ test harness has initialized FeatureList and
        // LocalState (including any test fixture overrides in SetUpLocalStatePrefService()).
        // Also avoids inflating the UI entirely when only listing tests (--gtest_list_tests).
        // Keep the window non-focusable until the layout is inflated so WindowManager does not
        // dispatch FocusEvent(hasFocus=true) and trigger a 5s input-dispatch ANR while the UI
        // thread is blocked in pre-inflation setup or in ChromeRenderViewTest tests (which run
        // on the UI thread without completing BrowserStartupController startup).
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
        BrowserStartupController.getInstance()
                .startBrowserProcessesAsync(
                        LibraryProcessType.PROCESS_BROWSER,
                        shouldStartGpuProcess(),
                        startMinimalBrowser(),
                        /* singleProcess= */ false,
                        new StartupCallback() {
                            @Override
                            public void onSuccess(@Nullable StartupMetrics metrics) {
                                if (isActivityFinishingOrDestroyed()) return;
                                getWindow()
                                        .clearFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
                                ChromeBrowserTestsActivity.super.doLayoutInflation();
                            }

                            @Override
                            public void onFailure() {
                                onStartupFailure(null);
                            }
                        });
    }

    /** Tests should not go through the first run process every time. */
    @Override
    protected boolean requiresFirstRunToBeCompleted(Intent intent) {
        return false;
    }

    /**
     * This is the point at which Java initialization tasks are done and tests can be run. While
     * mTest.postStart() runs the test harness, it waits for Java initialization tasks, and this
     * signals that they are done.
     */
    @Override
    public void finishNativeInitialization() {
        super.finishNativeInitialization();
        NativeBrowserTest.setActivityTeardownCallback(
                () -> {
                    mTeardownStarted = true;
                    if (getWindow() != null && getWindow().peekDecorView() != null) {
                        getWindow().peekDecorView().setVisibility(View.GONE);
                    }
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        super.setRecentsScreenshotEnabled(false);
                    }
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                        overrideActivityTransition(OVERRIDE_TRANSITION_CLOSE, 0, 0);
                    }
                    finishAndRemoveTask();
                });
        NativeBrowserTest.javaStartupTasksComplete();
    }

    @Override
    public void setRecentsScreenshotEnabled(boolean enabled) {
        if (mTeardownStarted) {
            return;
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            super.setRecentsScreenshotEnabled(enabled);
        }
    }

    private File getPrivateDataDirectory() {
        return new File(
                PathUtils.getDataDirectory(),
                ChromeBrowserTestsApplication.PRIVATE_DATA_DIRECTORY_SUFFIX);
    }

    @Override
    public void onDestroyInternal() {
        super.onDestroyInternal();
        NativeBrowserTest.activityTeardownComplete();
    }

    @Override
    public void recreate() {
        super.recreate();
        throw new AssertionError(
                "Unexpected call of recreate() in "
                        + TAG
                        + ". See crbug.com/40237216 to fix the issue.");
    }
}
