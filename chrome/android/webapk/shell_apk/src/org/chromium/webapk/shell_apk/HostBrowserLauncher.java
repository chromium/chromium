// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.webapk.shell_apk;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.webapk.lib.common.WebApkConstants;

/** Contains methods for launching host browser. */
@NullMarked
public class HostBrowserLauncher {
    private static final String TAG = "cr_HostBrowserLauncher";

    /**
     * Launches host browser in WebAPK mode if the browser is WebAPK-compatible. Otherwise, launches
     * the host browser in tabbed mode.
     */
    public static void launch(Activity activity, HostBrowserLauncherParams params) {
        launchBrowserInWebApkModeIfSupported(
                activity,
                params,
                null,
                Intent.FLAG_ACTIVITY_NEW_TASK,
                /* expectResult= */ false,
                /* activityOptions= */ null);
    }

    /**
     * Launches host browser in WebAPK mode if the WebAPK is bound to a host browser via its
     * AndroidManifest. Otherwise, launches a VIEW intent to the default browser, which will launch
     * in WebAPK mode if it supports WebAPKs.
     *
     * @param activityOptions Options from {@link android.app.ActivityOptions#toBundle()} used to
     *     start the host browser activity, or null for the default options.
     */
    public static void launchBrowserInWebApkModeIfSupported(
            Activity activity,
            HostBrowserLauncherParams params,
            @Nullable Bundle extraExtras,
            int flags,
            boolean expectResult,
            @Nullable Bundle activityOptions) {
        ManageDataLauncherActivity.updateSiteSettingsShortcut(
                activity.getApplicationContext(), params);

        Intent intent =
                HostBrowserUtils.getBrowserLaunchIntentWithoutFlagsAndExtras(
                        HostBrowserUtils.isHostBrowserFromManifest(
                                activity.getApplicationContext(),
                                params.getHostBrowserPackageName()),
                        params.getHostBrowserPackageName(),
                        params.getHostBrowserComponentName(),
                        Uri.parse(params.getStartUrl()));
        intent.setFlags(flags);

        Bundle copiedExtras = params.getOriginalIntent().getExtras();
        if (copiedExtras != null) {
            intent.putExtras(copiedExtras);
        }

        // {@link WebApkConstants.EXTRA_RELAUNCH} causes the browser the relaunch the WebAPK. Avoid
        // an infinite relaunch loop by explicity removing the extra and adding it back only if it
        // is in {@link extraExtras}.
        intent.removeExtra(WebApkConstants.EXTRA_RELAUNCH);

        intent.putExtra(WebApkConstants.EXTRA_URL, params.getStartUrl())
                .putExtra(WebApkConstants.EXTRA_SOURCE, params.getSource())
                .putExtra(WebApkConstants.EXTRA_WEBAPK_PACKAGE_NAME, activity.getPackageName())
                .putExtra(WebApkConstants.EXTRA_FORCE_NAVIGATION, params.getForceNavigation());
        if (params.getSelectedShareTargetActivityClassName() != null) {
            intent.putExtra(
                    WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME,
                    params.getSelectedShareTargetActivityClassName());
        } else {
            intent.removeExtra(
                    WebApkConstants.EXTRA_WEBAPK_SELECTED_SHARE_TARGET_ACTIVITY_CLASS_NAME);
        }

        if (extraExtras != null) {
            intent.putExtras(extraExtras);
        }

        // Only pass on the start time if:
        // - The WebAPK is not already running.
        // - No user action was required between launching the webapk and chrome starting up.
        //   See https://crbug.com/40575903
        if (!params.wasDialogShown() && params.getLaunchTimeMs() >= 0) {
            intent.putExtra(WebApkConstants.EXTRA_WEBAPK_LAUNCH_TIME, params.getLaunchTimeMs());
        }

        if (params.getSplashShownTimeMs() >= 0) {
            intent.putExtra(
                    WebApkConstants.EXTRA_NEW_STYLE_SPLASH_SHOWN_TIME,
                    params.getSplashShownTimeMs());
        }

        try {
            if (expectResult) {
                // requestCode is arbitrary.
                activity.startActivityForResult(intent, 0, activityOptions);
            } else {
                activity.startActivity(intent, activityOptions);
            }
        } catch (ActivityNotFoundException e) {
            Log.w(TAG, "Unable to launch browser in WebAPK mode.");
            e.printStackTrace();
        }
    }
}
