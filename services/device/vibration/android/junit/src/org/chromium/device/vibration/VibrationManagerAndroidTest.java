// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.device.vibration;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.media.AudioAttributes;
import android.media.AudioManager;
import android.os.Build;
import android.os.VibrationAttributes;
import android.os.VibrationEffect;
import android.os.Vibrator;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.annotation.Config;

import org.chromium.base.test.BaseRobolectricTestRunner;

/** Unit tests for {@link VibrationManagerAndroid}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(manifest = Config.NONE, sdk = Build.VERSION_CODES.TIRAMISU)
public class VibrationManagerAndroidTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private AudioManager mAudioManager;
    @Mock private Vibrator mVibrator;

    private VibrationManagerAndroid mVibrationManager;

    @Before
    public void setUp() {
        mVibrationManager =
                new VibrationManagerAndroid(
                        mAudioManager, mVibrator, /* hasVibratePermission= */ true);
    }

    @Test
    public void testUsesMediaUsageRegardlessOfDuration() {
        when(mAudioManager.getRingerMode()).thenReturn(AudioManager.RINGER_MODE_NORMAL);

        // 200ms and 1000ms are within Android's touch-feedback window; 1500ms is outside it.
        mVibrationManager.vibrate(200);
        mVibrationManager.vibrate(1000);
        mVibrationManager.vibrate(1500);

        ArgumentCaptor<VibrationAttributes> attributes =
                ArgumentCaptor.forClass(VibrationAttributes.class);
        verify(mVibrator, times(3)).vibrate(any(VibrationEffect.class), attributes.capture());
        for (VibrationAttributes value : attributes.getAllValues()) {
            assertEquals(VibrationAttributes.USAGE_MEDIA, value.getUsage());
        }
        // The deprecated overload carries USAGE_UNKNOWN and must not be used.
        verify(mVibrator, never()).vibrate(anyLong());
    }

    @Test
    public void testClampsDurationBeforeVibrating() {
        when(mAudioManager.getRingerMode()).thenReturn(AudioManager.RINGER_MODE_NORMAL);

        mVibrationManager.vibrate(20000);

        ArgumentCaptor<VibrationEffect> effect = ArgumentCaptor.forClass(VibrationEffect.class);
        verify(mVibrator).vibrate(effect.capture(), any(VibrationAttributes.class));
        assertEquals(
                VibrationEffect.createOneShot(10000, VibrationEffect.DEFAULT_AMPLITUDE),
                effect.getValue());
    }

    @Test
    public void testClampsDurationLowerBoundBeforeVibrating() {
        when(mAudioManager.getRingerMode()).thenReturn(AudioManager.RINGER_MODE_NORMAL);

        mVibrationManager.vibrate(0);
        mVibrationManager.vibrate(-500);

        ArgumentCaptor<VibrationEffect> effect = ArgumentCaptor.forClass(VibrationEffect.class);
        verify(mVibrator, times(2)).vibrate(effect.capture(), any(VibrationAttributes.class));
        VibrationEffect expected =
                VibrationEffect.createOneShot(1, VibrationEffect.DEFAULT_AMPLITUDE);
        for (VibrationEffect value : effect.getAllValues()) {
            assertEquals(expected, value);
        }
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S_V2)
    public void testUsesMediaAudioUsageBelowTiramisu() {
        when(mAudioManager.getRingerMode()).thenReturn(AudioManager.RINGER_MODE_NORMAL);

        mVibrationManager.vibrate(200);

        ArgumentCaptor<VibrationEffect> effect = ArgumentCaptor.forClass(VibrationEffect.class);
        ArgumentCaptor<AudioAttributes> attributes = ArgumentCaptor.forClass(AudioAttributes.class);
        verify(mVibrator).vibrate(effect.capture(), attributes.capture());
        assertEquals(200L, effect.getValue().getDuration());
        assertEquals(AudioAttributes.USAGE_MEDIA, attributes.getValue().getUsage());
        verify(mVibrator, never()).vibrate(anyLong());
        verifyNoMoreInteractions(mVibrator);
    }

    @Test
    public void testVibrateNoOpWithoutVibratePermission() {
        when(mAudioManager.getRingerMode()).thenReturn(AudioManager.RINGER_MODE_NORMAL);

        VibrationManagerAndroid managerWithoutPermission =
                new VibrationManagerAndroid(
                        mAudioManager, mVibrator, /* hasVibratePermission= */ false);

        managerWithoutPermission.vibrate(200);

        verifyNoInteractions(mVibrator);
    }

    @Test
    public void testCancelNoOpWithoutVibratePermission() {
        VibrationManagerAndroid managerWithoutPermission =
                new VibrationManagerAndroid(
                        mAudioManager, mVibrator, /* hasVibratePermission= */ false);

        managerWithoutPermission.cancel();

        verifyNoInteractions(mVibrator);
    }

    @Test
    public void testNoOpInSilentRingerMode() {
        when(mAudioManager.getRingerMode()).thenReturn(AudioManager.RINGER_MODE_SILENT);

        mVibrationManager.vibrate(200);

        verifyNoInteractions(mVibrator);
    }

    @Test
    public void testCancelForwardsToVibrator() {
        mVibrationManager.cancel();

        verify(mVibrator).cancel();
    }
}
