// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chromecast.shell;

import android.app.Application;
import android.content.Context;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ApkInfo;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.PackageUtils;
import org.chromium.base.PathUtils;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.library_loader.LibraryProcessType;
import org.chromium.build.annotations.UsedByReflection;

/**
 * Entry point for the Android cast shell application. Handles initialization of information that
 * needs to be shared across the main activity and the child services created.
 */
@UsedByReflection("Used by mediashell main Application")
public class CastBrowserApplication extends Application {
    private static final String TAG = "CastBrowserApplicatn";
    private static final String PRIVATE_DATA_DIRECTORY_SUFFIX = "cast_shell";

    @UsedByReflection("Used by mediashell main Application")
    public static void initialize(Application application) {
        Log.d(TAG, "initialize");
        ContextUtils.initApplicationContext(application);
        if (!ContextUtils.isIsolatedProcess() && !ApkInfo.isInitializedForTesting()) {
            PackageInfo packageInfo = getBrowserPackageInfo(application);
            if (packageInfo != null) {
                ApkInfo.setBrowserPackageInfo(packageInfo);
            }
        }
        LibraryLoader.getInstance()
                .setLibraryProcessType(
                        isBrowserProcess()
                                ? LibraryProcessType.PROCESS_BROWSER
                                : LibraryProcessType.PROCESS_CHILD);

        PathUtils.setPrivateDataDirectorySuffix(PRIVATE_DATA_DIRECTORY_SUFFIX);
        ApplicationStatus.initialize(application);
    }

    @Override
    protected void attachBaseContext(Context base) {
        super.attachBaseContext(base);
        initialize(this);
    }

    @VisibleForTesting
    static PackageInfo getBrowserPackageInfo(Application application) {
        PackageInfo packageInfo = PackageUtils.getPackageInfo(application.getPackageName(), 0);
        if (packageInfo != null) {
            // PackageManager.getPackageInfo(..., 0) omits fields such as sharedLibraryFiles.
            // Preserve the process's loaded ApplicationInfo so ApkInfo.getBrowserApplicationInfo()
            // matches Context.getApplicationInfo() in child processes.
            ApplicationInfo appInfo = application.getApplicationInfo();
            if (appInfo != null) {
                packageInfo.applicationInfo = appInfo;
            }
        }
        return packageInfo;
    }

    // Returns true if this is the main browser process; otherwise false for sandboxed and
    // privileged processes.
    private static boolean isBrowserProcess() {
        return ContextUtils.getProcessName().contains("cast_browser_process");
    }
}
