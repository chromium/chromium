// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ResolveInfo;
import android.content.pm.ServiceInfo;
import android.media.AudioFormat;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.speech.RecognitionListener;
import android.speech.RecognitionService;
import android.speech.RecognizerIntent;
import android.speech.SpeechRecognizer;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link TtcSpeechRecognizer}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.TIRAMISU)
public class TtcSpeechRecognizerTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TtcSpeechRecognizer.Listener mListener;
    @Mock private SpeechRecognizer mSpeechRecognizer;
    @Mock private TtcAudioPipeWriter mPipeWriter;
    @Mock private ParcelFileDescriptor mReadFd;

    private TtcSpeechRecognizer mRecognizer;

    @Before
    public void setUp() {
        mRecognizer =
                new TtcSpeechRecognizer(mListener, () -> mSpeechRecognizer, () -> mPipeWriter);
    }

    private RecognitionListener startAndCaptureListener() {
        when(mPipeWriter.getReadFd()).thenReturn(mReadFd);
        mRecognizer.start("en-US");
        ArgumentCaptor<RecognitionListener> captor =
                ArgumentCaptor.forClass(RecognitionListener.class);
        verify(mSpeechRecognizer).setRecognitionListener(captor.capture());
        return captor.getValue();
    }

    private static Bundle resultBundle(String text) {
        Bundle bundle = new Bundle();
        bundle.putStringArrayList(
                SpeechRecognizer.RESULTS_RECOGNITION, new ArrayList<>(List.of(text)));
        return bundle;
    }

    @Test
    public void testStartBuildsOnDeviceSegmentedIntentAndForwardsAudio() {
        RecognitionListener sessionListener = startAndCaptureListener();

        ArgumentCaptor<Intent> captor = ArgumentCaptor.forClass(Intent.class);
        verify(mSpeechRecognizer).startListening(captor.capture());

        Intent intent = captor.getValue();
        assertEquals(RecognizerIntent.ACTION_RECOGNIZE_SPEECH, intent.getAction());
        assertEquals("en-US", intent.getStringExtra(RecognizerIntent.EXTRA_LANGUAGE));
        assertTrue(intent.getBooleanExtra(RecognizerIntent.EXTRA_PREFER_OFFLINE, false));
        assertTrue(intent.getBooleanExtra(RecognizerIntent.EXTRA_PARTIAL_RESULTS, false));
        assertEquals(1, intent.getIntExtra(RecognizerIntent.EXTRA_AUDIO_SOURCE_CHANNEL_COUNT, 0));
        assertEquals(
                AudioFormat.ENCODING_PCM_16BIT,
                intent.getIntExtra(RecognizerIntent.EXTRA_AUDIO_SOURCE_ENCODING, 0));
        assertEquals(
                TtcSpeechRecognizer.SAMPLE_RATE_HZ,
                intent.getIntExtra(RecognizerIntent.EXTRA_AUDIO_SOURCE_SAMPLING_RATE, 0));
        assertEquals(
                RecognizerIntent.EXTRA_AUDIO_SOURCE,
                intent.getStringExtra(RecognizerIntent.EXTRA_SEGMENTED_SESSION));
        assertEquals(
                mReadFd,
                intent.getParcelableExtra(
                        RecognizerIntent.EXTRA_AUDIO_SOURCE, ParcelFileDescriptor.class));

        sessionListener.onReadyForSpeech(new Bundle());
        verify(mPipeWriter).closeReadFd();

        byte[] pcm = new byte[] {1, 2, 3, 4};
        when(mPipeWriter.write(pcm)).thenReturn(true);
        mRecognizer.pushAudio(pcm);
        verify(mPipeWriter).write(pcm);
    }

    @Test
    public void testDeliversPartialUnstableAndFinalResults() {
        RecognitionListener sessionListener = startAndCaptureListener();

        Bundle partial = resultBundle("what is ");
        partial.putStringArrayList(
                TtcSpeechRecognizer.EXTRA_UNSTABLE_TEXT, new ArrayList<>(List.of("this")));
        sessionListener.onPartialResults(partial);
        verify(mListener).onHypothesis("what is this", false);

        Bundle markedFinal = resultBundle("what is this");
        markedFinal.putBoolean(TtcSpeechRecognizer.EXTRA_FINAL_RESULT, true);
        sessionListener.onPartialResults(markedFinal);
        verify(mListener).onHypothesis("what is this", true);

        sessionListener.onSegmentResults(resultBundle("and that"));
        verify(mListener).onHypothesis("and that", true);

        // Empty partials are ignored, but empty finals are forwarded so the detector can settle.
        sessionListener.onPartialResults(resultBundle(""));
        verify(mListener, never()).onHypothesis("", false);
        sessionListener.onSegmentResults(resultBundle(""));
        verify(mListener).onHypothesis("", true);

        // Null bundles from OEM services are safely ignored.
        sessionListener.onPartialResults(null);
        sessionListener.onSegmentResults(null);
    }

    @Test
    public void testPipeWriteFailureEndsSessionAndReportsUnavailable() {
        startAndCaptureListener();
        when(mPipeWriter.write(any())).thenReturn(false);

        mRecognizer.pushAudio(new byte[] {1, 2});
        verify(mPipeWriter).close();
        verify(mSpeechRecognizer).destroy();
        verify(mListener).onUnavailable();
    }

    @Test
    public void testUnavailableWhenNoRecognizerOrSecurityException() {
        TtcSpeechRecognizer missing =
                new TtcSpeechRecognizer(mListener, () -> null, () -> mPipeWriter);
        missing.start("en-US");
        verify(mListener, never()).onUnavailable();
        ShadowLooper.idleMainLooper();
        verify(mListener).onUnavailable();

        when(mPipeWriter.getReadFd()).thenReturn(mReadFd);
        doThrow(new SecurityException("denied")).when(mSpeechRecognizer).startListening(any());
        TtcSpeechRecognizer.Listener secListener = mock(TtcSpeechRecognizer.Listener.class);
        TtcSpeechRecognizer secRecognizer =
                new TtcSpeechRecognizer(secListener, () -> mSpeechRecognizer, () -> mPipeWriter);
        secRecognizer.start("en-US");
        verify(mPipeWriter).close();
        verify(mSpeechRecognizer).destroy();
        verify(secListener, never()).onUnavailable();
        ShadowLooper.idleMainLooper();
        verify(secListener).onUnavailable();
    }

    @Test
    public void testUnavailableWhenPipeFactoryReturnsNull() {
        SpeechRecognizer recognizer = mock(SpeechRecognizer.class);
        TtcSpeechRecognizer missingPipe =
                new TtcSpeechRecognizer(mListener, () -> recognizer, () -> null);
        missingPipe.start("en-US");
        verify(recognizer).destroy();
        verify(mListener, never()).onUnavailable();
        ShadowLooper.idleMainLooper();
        verify(mListener).onUnavailable();
    }

    @Test
    public void testRestartSuppressesStalePostedUnavailable() {
        when(mPipeWriter.getReadFd()).thenReturn(mReadFd);
        SpeechRecognizer[] next = {null};
        TtcSpeechRecognizer recognizer =
                new TtcSpeechRecognizer(mListener, () -> next[0], () -> mPipeWriter);

        // First start fails synchronously and posts onUnavailable().
        recognizer.start("en-US");
        // Second start succeeds before the posted task runs.
        next[0] = mSpeechRecognizer;
        recognizer.start("en-US");
        ShadowLooper.idleMainLooper();

        verify(mListener, never()).onUnavailable();
        verify(mSpeechRecognizer, never()).destroy();
        verify(mSpeechRecognizer).startListening(any());
    }

    @Test
    public void testErrorEndsSessionAndReportsUnavailable() {
        RecognitionListener sessionListener = startAndCaptureListener();
        sessionListener.onError(SpeechRecognizer.ERROR_AUDIO);

        verify(mPipeWriter).close();
        verify(mSpeechRecognizer).destroy();
        verify(mListener).onUnavailable();
    }

    @Test
    public void testOnResultsAndEndOfSegmentedSessionReportUnavailable() {
        RecognitionListener sessionListener = startAndCaptureListener();
        sessionListener.onResults(resultBundle("final words"));

        verify(mPipeWriter).close();
        verify(mSpeechRecognizer).destroy();
        verify(mListener).onHypothesis("final words", true);
        verify(mListener).onUnavailable();

        SpeechRecognizer secondRecognizer = mock(SpeechRecognizer.class);
        TtcAudioPipeWriter secondPipe = mock(TtcAudioPipeWriter.class);
        TtcSpeechRecognizer.Listener secondListener = mock(TtcSpeechRecognizer.Listener.class);
        when(secondPipe.getReadFd()).thenReturn(mReadFd);
        TtcSpeechRecognizer second =
                new TtcSpeechRecognizer(secondListener, () -> secondRecognizer, () -> secondPipe);
        second.start("en-US");
        ArgumentCaptor<RecognitionListener> captor =
                ArgumentCaptor.forClass(RecognitionListener.class);
        verify(secondRecognizer).setRecognitionListener(captor.capture());

        captor.getValue().onEndOfSegmentedSession();
        verify(secondPipe).close();
        verify(secondRecognizer).destroy();
        verify(secondListener).onUnavailable();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S_V2)
    public void testUnavailableBeforeTiramisu() {
        mRecognizer.start("en-US");
        verify(mSpeechRecognizer, never()).startListening(any());
        verify(mListener, never()).onUnavailable();
        ShadowLooper.idleMainLooper();
        verify(mListener).onUnavailable();
    }

    @Test
    public void testStopClosesSessionAndSuppressesStaleCallbacks() {
        RecognitionListener sessionListener = startAndCaptureListener();
        mRecognizer.stop();
        verify(mPipeWriter).close();
        verify(mSpeechRecognizer).destroy();

        sessionListener.onReadyForSpeech(new Bundle());
        sessionListener.onPartialResults(resultBundle("this"));
        sessionListener.onError(SpeechRecognizer.ERROR_AUDIO);
        verify(mPipeWriter, never()).closeReadFd();
        verify(mListener, never()).onHypothesis(anyString(), anyBoolean());
        verify(mListener, never()).onUnavailable();
    }

    @Test
    public void testFindRecognitionServiceSelectsGoogleTts() {
        Context context = RuntimeEnvironment.getApplication();
        assertNull(TtcSpeechRecognizer.findRecognitionService(context));

        ResolveInfo other = new ResolveInfo();
        other.serviceInfo = new ServiceInfo();
        other.serviceInfo.packageName = "com.example.other";
        other.serviceInfo.name = "com.example.other.OtherRecognitionService";
        shadowOf(context.getPackageManager())
                .addResolveInfoForIntent(new Intent(RecognitionService.SERVICE_INTERFACE), other);
        assertNull(TtcSpeechRecognizer.findRecognitionService(context));

        ResolveInfo info = new ResolveInfo();
        info.serviceInfo = new ServiceInfo();
        info.serviceInfo.packageName = TtcSpeechRecognizer.RECOGNITION_PACKAGE;
        info.serviceInfo.name = "com.google.android.tts.GoogleTTSRecognitionService";
        shadowOf(context.getPackageManager())
                .addResolveInfoForIntent(new Intent(RecognitionService.SERVICE_INTERFACE), info);

        assertEquals(
                new ComponentName(
                        TtcSpeechRecognizer.RECOGNITION_PACKAGE,
                        "com.google.android.tts.GoogleTTSRecognitionService"),
                TtcSpeechRecognizer.findRecognitionService(context));
    }
}
