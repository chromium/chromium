// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.device.vibration;

import android.content.Context;
import android.content.pm.PackageManager;
import android.media.AudioAttributes;
import android.media.AudioManager;
import android.os.Build;
import android.os.VibrationAttributes;
import android.os.VibrationEffect;
import android.os.Vibrator;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;

/** Android implementation details for device::VibrationManagerAndroid. */
@JNINamespace("device")
@NullMarked
public class VibrationManagerAndroid {
    private static final String TAG = "VibrationManager";

    private static final long MINIMUM_VIBRATION_DURATION_MS = 1; // 1 millisecond
    private static final long MAXIMUM_VIBRATION_DURATION_MS = 10000; // 10 seconds

    private final AudioManager mAudioManager;
    private final Vibrator mVibrator;
    private final boolean mHasVibratePermission;

    public VibrationManagerAndroid() {
        Context appContext = ContextUtils.getApplicationContext();
        mAudioManager = (AudioManager) appContext.getSystemService(Context.AUDIO_SERVICE);
        mVibrator = (Vibrator) appContext.getSystemService(Context.VIBRATOR_SERVICE);
        // TODO(mvanouwerkerk): What happens if permission is revoked? Handle this better.
        mHasVibratePermission =
                appContext.checkCallingOrSelfPermission(android.Manifest.permission.VIBRATE)
                        == PackageManager.PERMISSION_GRANTED;
        if (!mHasVibratePermission) {
            Log.w(TAG, "Failed to use vibrate API, requires VIBRATE permission.");
        }
    }

    @VisibleForTesting
    VibrationManagerAndroid(
            AudioManager audioManager, Vibrator vibrator, boolean hasVibratePermission) {
        mAudioManager = audioManager;
        mVibrator = vibrator;
        mHasVibratePermission = hasVibratePermission;
    }

    @CalledByNative
    static VibrationManagerAndroid getInstance() {
        return new VibrationManagerAndroid();
    }

    @CalledByNative
    public void vibrate(long milliseconds) {
        // Though the Blink implementation already sanitizes vibration times, don't
        // trust any values passed from the client.
        long sanitizedMilliseconds =
                Math.max(
                        MINIMUM_VIBRATION_DURATION_MS,
                        Math.min(milliseconds, MAXIMUM_VIBRATION_DURATION_MS));

        if (mAudioManager.getRingerMode() != AudioManager.RINGER_MODE_SILENT
                && mHasVibratePermission) {
            vibrateWithMediaUsage(sanitizedMilliseconds);
        }
    }

    private void vibrateWithMediaUsage(long milliseconds) {
        VibrationEffect effect =
                VibrationEffect.createOneShot(milliseconds, VibrationEffect.DEFAULT_AMPLITUDE);
        // Android 13+ reclassifies USAGE_UNKNOWN effects of up to 1000ms as USAGE_TOUCH and drops
        // them when touch feedback is disabled. Web vibrations are page content rather than touch
        // feedback, so tag every duration as media.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            VibrationAttributes attributes =
                    new VibrationAttributes.Builder()
                            .setUsage(VibrationAttributes.USAGE_MEDIA)
                            .build();
            mVibrator.vibrate(effect, attributes);
        } else {
            AudioAttributes attributes =
                    new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build();
            mVibrator.vibrate(effect, attributes);
        }
    }

    @CalledByNative
    public void cancel() {
        if (mHasVibratePermission) {
            mVibrator.cancel();
        }
    }
}
