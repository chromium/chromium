// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.sync.ui;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.TimeUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.concurrent.TimeUnit;

/**
 * Tracks the last time the sync error message was shown and decides whether that was long enough
 * ago to show the message again.
 */
@NullMarked
public class SyncErrorMessageImpressionTracker {
    @VisibleForTesting
    public static final long MINIMAL_DURATION_BETWEEN_UI_MS =
            TimeUnit.MILLISECONDS.convert(24, TimeUnit.HOURS);

    @VisibleForTesting
    public static final long MINIMAL_DURATION_TO_PWM_ERROR_UI_MS =
            TimeUnit.MILLISECONDS.convert(30, TimeUnit.MINUTES);

    public static boolean canShowNow(Profile profile) {
        PrefService prefService = UserPrefs.get(profile);
        long lastShownTime = prefService.getLong(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME);

        // Since the password manager error and the sync error can be related,
        // the sync error should be shown only if at least MINIMAL_DURATION_TO_PWM_ERROR_UI_MS
        // have passed since the last password manager error. This condition is mirrored
        // for the password manager error.
        long currentTime = TimeUtils.currentTimeMillis();
        long upmErrorShownTime =
                Long.valueOf(prefService.getString(Pref.UPM_ERROR_UI_SHOWN_TIMESTAMP));
        return currentTime - lastShownTime > MINIMAL_DURATION_BETWEEN_UI_MS
                && currentTime - upmErrorShownTime > MINIMAL_DURATION_TO_PWM_ERROR_UI_MS;
    }

    public static void updateLastShownTime(Profile profile) {
        UserPrefs.get(profile)
                .setLong(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME, TimeUtils.currentTimeMillis());
    }

    public static void resetLastShownTime(Profile profile) {
        UserPrefs.get(profile).clearPref(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME);
    }
}
