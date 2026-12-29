// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.media;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.content.Context;
import android.content.Intent;
import android.media.AudioAttributes;
import android.media.AudioDeviceInfo;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.os.Build;
import android.os.Looper;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;

import java.util.Arrays;
import java.util.Collections;

/** Tests for {@link AudioManagerAndroid}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AudioManagerAndroidTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private AudioManager mAudioManager;
    @Mock private AudioManagerAndroid.Natives mNativesMock;

    private static AudioDeviceInfo createMockDevice(int type, int... encodings) {
        AudioDeviceInfo device = mock(AudioDeviceInfo.class);
        doReturn(type).when(device).getType();
        if (encodings.length > 0) {
            doReturn(encodings).when(device).getEncodings();
        }
        return device;
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testGetHdmiOutputEncodingFormats_androidT_routedHdmiIgnoresPcmBuiltinSpeaker() {
        AudioDeviceInfo hdmiSink =
                createMockDevice(
                        AudioDeviceInfo.TYPE_HDMI,
                        AudioFormat.ENCODING_PCM_16BIT,
                        AudioFormat.ENCODING_AC3,
                        AudioFormat.ENCODING_E_AC3_JOC);
        doReturn(Collections.singletonList(hdmiSink))
                .when(mAudioManager)
                .getAudioDevicesForAttributes(any(AudioAttributes.class));

        int formats = AudioManagerAndroid.getHdmiOutputEncodingFormats(mAudioManager);

        assertEquals(
                AudioEncodingFormat.PCM_LINEAR
                        | AudioEncodingFormat.BITSTREAM_AC3
                        | AudioEncodingFormat.BITSTREAM_EAC3,
                formats);
        verify(mAudioManager, never()).getDevices(anyInt());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void
            testGetHdmiOutputEncodingFormats_androidT_routedBluetoothWithDolbyHdmiReturnsZero() {
        AudioDeviceInfo bluetoothHeadphones = createMockDevice(AudioDeviceInfo.TYPE_BLUETOOTH_A2DP);
        doReturn(Collections.singletonList(bluetoothHeadphones))
                .when(mAudioManager)
                .getAudioDevicesForAttributes(any(AudioAttributes.class));

        int formats = AudioManagerAndroid.getHdmiOutputEncodingFormats(mAudioManager);

        assertEquals(0, formats);
        verify(mAudioManager, never()).getDevices(anyInt());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void
            testGetHdmiOutputEncodingFormats_androidT_panelTvRoutedToSpeakerWithArcConnectedReturnsZero() {
        AudioDeviceInfo builtinSpeaker = createMockDevice(AudioDeviceInfo.TYPE_BUILTIN_SPEAKER);
        doReturn(Collections.singletonList(builtinSpeaker))
                .when(mAudioManager)
                .getAudioDevicesForAttributes(any(AudioAttributes.class));

        int formats = AudioManagerAndroid.getHdmiOutputEncodingFormats(mAudioManager);

        assertEquals(0, formats);
        verify(mAudioManager, never()).getDevices(anyInt());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testGetHdmiOutputEncodingFormats_androidT_routedHdmiEarcSoundbarSupportsFormats() {
        AudioDeviceInfo hdmiEarcSoundbar =
                createMockDevice(
                        AudioDeviceInfo.TYPE_HDMI_EARC,
                        AudioFormat.ENCODING_PCM_16BIT,
                        AudioFormat.ENCODING_AC3,
                        AudioFormat.ENCODING_E_AC3,
                        AudioFormat.ENCODING_DTS,
                        AudioFormat.ENCODING_DTS_HD,
                        AudioFormat.ENCODING_IEC61937);
        doReturn(Collections.singletonList(hdmiEarcSoundbar))
                .when(mAudioManager)
                .getAudioDevicesForAttributes(any(AudioAttributes.class));

        int formats = AudioManagerAndroid.getHdmiOutputEncodingFormats(mAudioManager);

        assertEquals(
                AudioEncodingFormat.PCM_LINEAR
                        | AudioEncodingFormat.BITSTREAM_AC3
                        | AudioEncodingFormat.BITSTREAM_EAC3
                        | AudioEncodingFormat.BITSTREAM_DTS
                        | AudioEncodingFormat.BITSTREAM_DTS_HD
                        | AudioEncodingFormat.BITSTREAM_IEC61937,
                formats);
        verify(mAudioManager, never()).getDevices(anyInt());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testGetHdmiOutputEncodingFormats_androidT_multipleRoutedHdmiIntersectsFormats() {
        AudioDeviceInfo hdmi1 =
                createMockDevice(
                        AudioDeviceInfo.TYPE_HDMI,
                        AudioFormat.ENCODING_AC3,
                        AudioFormat.ENCODING_E_AC3);
        AudioDeviceInfo hdmi2 =
                createMockDevice(
                        AudioDeviceInfo.TYPE_HDMI_ARC,
                        AudioFormat.ENCODING_AC3,
                        AudioFormat.ENCODING_DTS);
        doReturn(Arrays.asList(hdmi1, hdmi2))
                .when(mAudioManager)
                .getAudioDevicesForAttributes(any(AudioAttributes.class));

        int formats = AudioManagerAndroid.getHdmiOutputEncodingFormats(mAudioManager);

        assertEquals(AudioEncodingFormat.BITSTREAM_AC3, formats);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.TIRAMISU)
    public void testGetHdmiOutputEncodingFormats_androidT_fallbackWhenRoutedQueryThrows() {
        AudioDeviceInfo hdmiArc =
                createMockDevice(
                        AudioDeviceInfo.TYPE_HDMI_ARC,
                        AudioFormat.ENCODING_AC3,
                        AudioFormat.ENCODING_E_AC3);
        doThrow(new RuntimeException("Test failure"))
                .when(mAudioManager)
                .getAudioDevicesForAttributes(any(AudioAttributes.class));
        doReturn(new AudioDeviceInfo[] {hdmiArc})
                .when(mAudioManager)
                .getDevices(AudioManager.GET_DEVICES_OUTPUTS);

        int formats = AudioManagerAndroid.getHdmiOutputEncodingFormats(mAudioManager);

        assertEquals(
                AudioEncodingFormat.BITSTREAM_AC3 | AudioEncodingFormat.BITSTREAM_EAC3, formats);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testGetHdmiOutputEncodingFormats_preAndroidT_bluetoothConnectedReturnsZero() {
        AudioDeviceInfo hdmiSink =
                createMockDevice(
                        AudioDeviceInfo.TYPE_HDMI,
                        AudioFormat.ENCODING_AC3,
                        AudioFormat.ENCODING_E_AC3);
        AudioDeviceInfo bluetoothHeadphones = createMockDevice(AudioDeviceInfo.TYPE_BLUETOOTH_A2DP);
        doReturn(new AudioDeviceInfo[] {hdmiSink, bluetoothHeadphones})
                .when(mAudioManager)
                .getDevices(AudioManager.GET_DEVICES_OUTPUTS);

        int formats = AudioManagerAndroid.getHdmiOutputEncodingFormats(mAudioManager);

        assertEquals(0, formats);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testGetHdmiOutputEncodingFormats_preAndroidT_usbDeviceConnectedReturnsZero() {
        AudioDeviceInfo hdmiSink =
                createMockDevice(
                        AudioDeviceInfo.TYPE_HDMI,
                        AudioFormat.ENCODING_AC3,
                        AudioFormat.ENCODING_E_AC3);
        AudioDeviceInfo usbDac = createMockDevice(AudioDeviceInfo.TYPE_USB_DEVICE);
        doReturn(new AudioDeviceInfo[] {hdmiSink, usbDac})
                .when(mAudioManager)
                .getDevices(AudioManager.GET_DEVICES_OUTPUTS);

        int formats = AudioManagerAndroid.getHdmiOutputEncodingFormats(mAudioManager);

        assertEquals(0, formats);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testGetHdmiOutputEncodingFormats_preAndroidT_usbAccessoryConnectedReturnsZero() {
        AudioDeviceInfo hdmiSink =
                createMockDevice(
                        AudioDeviceInfo.TYPE_HDMI,
                        AudioFormat.ENCODING_AC3,
                        AudioFormat.ENCODING_E_AC3);
        AudioDeviceInfo usbAccessory = createMockDevice(AudioDeviceInfo.TYPE_USB_ACCESSORY);
        doReturn(new AudioDeviceInfo[] {hdmiSink, usbAccessory})
                .when(mAudioManager)
                .getDevices(AudioManager.GET_DEVICES_OUTPUTS);

        int formats = AudioManagerAndroid.getHdmiOutputEncodingFormats(mAudioManager);

        assertEquals(0, formats);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testGetHdmiOutputEncodingFormats_preAndroidT_hdmiAndBuiltinSpeakerReturnsHdmi() {
        AudioDeviceInfo builtinSpeaker = createMockDevice(AudioDeviceInfo.TYPE_BUILTIN_SPEAKER);
        AudioDeviceInfo hdmiArc =
                createMockDevice(
                        AudioDeviceInfo.TYPE_HDMI_ARC,
                        AudioFormat.ENCODING_PCM_16BIT,
                        AudioFormat.ENCODING_AC3,
                        AudioFormat.ENCODING_E_AC3_JOC);
        doReturn(new AudioDeviceInfo[] {builtinSpeaker, hdmiArc})
                .when(mAudioManager)
                .getDevices(AudioManager.GET_DEVICES_OUTPUTS);

        int formats = AudioManagerAndroid.getHdmiOutputEncodingFormats(mAudioManager);

        assertEquals(
                AudioEncodingFormat.PCM_LINEAR
                        | AudioEncodingFormat.BITSTREAM_AC3
                        | AudioEncodingFormat.BITSTREAM_EAC3,
                formats);
    }

    @Test
    @SuppressWarnings("deprecation")
    public void testHdmiAudioPlugReceiver_ignoresInitialStickyBroadcastAndForwardsUpdates() {
        AudioManagerAndroidJni.setInstanceForTesting(mNativesMock);
        Context appContext = ContextUtils.getApplicationContext();

        Intent stickyIntent = new Intent(AudioManager.ACTION_HDMI_AUDIO_PLUG);
        stickyIntent.putExtra(AudioManager.EXTRA_AUDIO_PLUG_STATE, 1);
        appContext.sendStickyBroadcast(stickyIntent);
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        AudioManagerAndroid manager = AudioManagerAndroid.createAudioManagerAndroid();
        manager.init();
        manager.initHdmiAudioPlugReceiver();
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        // Registering the receiver must ignore Android's cached sticky broadcast.
        verify(mNativesMock, never()).onHdmiAudioPlugChanged();

        // Subsequent non-sticky HDMI plug broadcasts must notify native.
        Intent updateIntent = new Intent(AudioManager.ACTION_HDMI_AUDIO_PLUG);
        updateIntent.putExtra(AudioManager.EXTRA_AUDIO_PLUG_STATE, 0);
        appContext.sendBroadcast(updateIntent);
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        verify(mNativesMock, times(1)).onHdmiAudioPlugChanged();

        manager.close();
        appContext.sendBroadcast(updateIntent);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        verify(mNativesMock, times(1)).onHdmiAudioPlugChanged();

        appContext.removeStickyBroadcast(stickyIntent);
    }
}
