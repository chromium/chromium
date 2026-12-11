// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.device_lock;

import android.content.Context;
import android.content.Intent;

import org.chromium.base.ResettersForTesting;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.build.annotations.ServiceImpl;
import org.chromium.components.browser_ui.device_lock.DeviceLockActivityLauncher;
import org.chromium.google_apis.gaia.CoreAccountId;
import org.chromium.ui.base.WindowAndroid;

/**
 * DeviceLockActivityLauncher creates the proper intent and then launches the {@link
 * DeviceLockActivity} in different scenarios.
 */
@NullMarked
@ServiceImpl(DeviceLockActivityLauncher.class)
public class DeviceLockActivityLauncherImpl implements DeviceLockActivityLauncher {
    private static @Nullable DeviceLockActivityLauncher sLauncher;

    /** Singleton instance getter */
    public static DeviceLockActivityLauncher get() {
        if (sLauncher == null) {
            sLauncher = new DeviceLockActivityLauncherImpl();
        }
        return sLauncher;
    }

    public DeviceLockActivityLauncherImpl() {}

    @Override
    public void launchDeviceLockActivity(
            Context context,
            @Nullable CoreAccountId selectedAccountId,
            boolean requireDeviceLockReauthentication,
            WindowAndroid windowAndroid,
            WindowAndroid.IntentCallback callback,
            @Source String source) {
        Intent intent =
                DeviceLockActivity.createIntent(
                        context, selectedAccountId, requireDeviceLockReauthentication, source);
        windowAndroid.showIntent(intent, callback, null);
    }

    public static void setInstanceForTesting(DeviceLockActivityLauncher launcher) {
        @Nullable DeviceLockActivityLauncher oldValue = sLauncher;
        sLauncher = launcher;
        ServiceLoaderUtil.setInstanceForTesting(DeviceLockActivityLauncher.class, launcher);
        ResettersForTesting.register(() -> sLauncher = oldValue);
    }
}
