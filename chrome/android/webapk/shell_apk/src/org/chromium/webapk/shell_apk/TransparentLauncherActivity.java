// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.webapk.shell_apk;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Bundle;
import android.os.SystemClock;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.webapk.lib.common.WebApkConstants;
import org.chromium.webapk.shell_apk.HostBrowserUtils.PackageNameAndComponentName;

/** UI-less activity which launches host browser. */
@NullMarked
public class TransparentLauncherActivity extends Activity {
    @Override
    protected void onCreate(@Nullable Bundle savedInstanceState) {
        long activityStartTimeMs = SystemClock.elapsedRealtime();
        super.onCreate(savedInstanceState);
        Intent intent = getIntent();
        if (supportsBringToFront()
                && intent != null
                && WebApkConstants.ACTION_BRING_TO_FRONT.equals(intent.getAction())) {
            // Always consume ACTION_BRING_TO_FRONT so malformed or incomplete intents cannot fall
            // through to host browser selection or relaunch START_URL.
            if (WebApkUtils.isBringToFrontIntent(intent, WebApkConstants.ACTION_BRING_TO_FRONT)
                    && isBringToFrontCallerAuthorized()) {
                WebApkUtils.bringExistingTaskToFront(this);
            }
            finish();
            overridePendingTransition(0, 0);
            return;
        }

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
                                                TransparentLauncherActivity.this,
                                                getIntent(),
                                                hostBrowserPackageNameAndComponentName,
                                                dialogShown,
                                                activityStartTimeMs,
                                                /* splashShownTimeMs= */ -1);

                                onHostBrowserSelected(params);
                                finish();
                            }
                        });
    }

    protected boolean supportsBringToFront() {
        return false;
    }

    private boolean isBringToFrontCallerAuthorized() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            return true;
        }
        String launchedFromPackage = getLaunchedFromPackage();
        if (launchedFromPackage == null) {
            return false;
        }
        String hostBrowser = HostBrowserUtils.getHostBrowserFromManifest(this);
        if (hostBrowser != null) {
            return launchedFromPackage.equals(hostBrowser);
        }
        // Unbound WebAPKs (and bound WebAPKs whose manifest host was uninstalled) do not pin a
        // single browser and may run in a resolver-picked or prior default browser. This check is
        // best-effort filtering rather than strong caller authentication: any app can declare a
        // host-less http ACTION_VIEW + CATEGORY_BROWSABLE + CATEGORY_DEFAULT filter matching
        // getQueryInstalledBrowsersIntent(), though impact is low because ACTION_BRING_TO_FRONT
        // only calls moveTaskToFront() without forwarding data, extras, or URI grants.
        Intent browserIntent =
                WebApkUtils.getQueryInstalledBrowsersIntent().setPackage(launchedFromPackage);
        return getPackageManager().resolveActivity(browserIntent, PackageManager.MATCH_DEFAULT_ONLY)
                != null;
    }

    protected void onHostBrowserSelected(@Nullable HostBrowserLauncherParams params) {
        if (params != null) {
            WebApkUtils.grantUriPermissionToHostBrowserIfShare(getApplicationContext(), params);
            HostBrowserLauncher.launch(this, params);
        }
    }
}
