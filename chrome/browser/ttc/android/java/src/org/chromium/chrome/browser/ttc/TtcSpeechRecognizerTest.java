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
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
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
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.browser.ttc.TtcSpeechRecognizer.RecognizerSelection;
import org.chromium.chrome.browser.ttc.TtcSpeechRecognizer.RecognizerType;
import org.chromium.chrome.browser.ttc.TtcSpeechRecognizer.RestartReason;
import org.chromium.chrome.browser.ttc.TtcSpeechRecognizer.UnavailableReason;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;

/** Unit tests for {@link TtcSpeechRecognizer}. */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.TIRAMISU)
public class TtcSpeechRecognizerTest {
    private static final String RECOGNIZER_HISTOGRAM = "Ttc.GetPointer.Speech.Android.Recognizer";
    private static final String RESTART_REASON_HISTOGRAM =
            "Ttc.GetPointer.Speech.Android.RestartReason";
    private static final String RESTARTS_PER_SESSION_HISTOGRAM =
            "Ttc.GetPointer.Speech.Android.RestartsPerSession";
    private static final String UNAVAILABLE_HISTOGRAM =
            "Ttc.GetPointer.Speech.Android.UnavailableReason";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private TtcSpeechRecognizer.Listener mListener;
    @Mock private TtcAudioPipeWriter mPipeWriter;
    @Mock private ParcelFileDescriptor mReadFd;

    private final List<SpeechRecognizer> mCreatedRecognizers = new ArrayList<>();
    private TtcSpeechRecognizer mRecognizer;

    @Before
    public void setUp() {
        mCreatedRecognizers.clear();
        mRecognizer =
                new TtcSpeechRecognizer(
                        mListener,
                        () -> {
                            SpeechRecognizer recognizer = mock(SpeechRecognizer.class);
                            mCreatedRecognizers.add(recognizer);
                            return recognizer;
                        },
                        () -> mPipeWriter);
    }

    private SpeechRecognizer latestRecognizer() {
        return mCreatedRecognizers.get(mCreatedRecognizers.size() - 1);
    }

    private RecognitionListener captureListener(SpeechRecognizer recognizer) {
        ArgumentCaptor<RecognitionListener> captor =
                ArgumentCaptor.forClass(RecognitionListener.class);
        verify(recognizer).setRecognitionListener(captor.capture());
        return captor.getValue();
    }

    private RecognitionListener startAndCaptureListener() {
        when(mPipeWriter.getReadFd()).thenReturn(mReadFd);
        mRecognizer.start("en-US");
        return captureListener(latestRecognizer());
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
        verify(latestRecognizer()).startListening(captor.capture());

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
    public void testPipeWriteFailureResetsSegmentAndRestarts() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        RESTART_REASON_HISTOGRAM, RestartReason.PIPE_WRITE_FAILED);
        startAndCaptureListener();
        SpeechRecognizer firstRecognizer = latestRecognizer();
        when(mPipeWriter.write(any())).thenReturn(false);

        mRecognizer.pushAudio(new byte[] {1, 2});
        verify(mPipeWriter).close();
        verify(firstRecognizer).destroy();
        verify(mListener).onSegmentReset();
        verify(mListener, never()).onUnavailable();

        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(2, mCreatedRecognizers.size());
        verify(latestRecognizer()).startListening(any());
        watcher.assertExpected();
    }

    @Test
    public void testUnavailableWhenNoRecognizerOrSecurityException() {
        HistogramWatcher noRecognizerWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(RECOGNIZER_HISTOGRAM, RecognizerType.NONE)
                        .expectIntRecord(UNAVAILABLE_HISTOGRAM, UnavailableReason.NO_RECOGNIZER)
                        .expectNoRecords(RESTARTS_PER_SESSION_HISTOGRAM)
                        .build();
        TtcSpeechRecognizer missing =
                new TtcSpeechRecognizer(mListener, () -> null, () -> mPipeWriter);
        missing.start("en-US");
        verify(mListener, never()).onUnavailable();
        ShadowLooper.idleMainLooper();
        verify(mListener).onUnavailable();
        noRecognizerWatcher.assertExpected();

        when(mPipeWriter.getReadFd()).thenReturn(mReadFd);
        SpeechRecognizer failingRecognizer = mock(SpeechRecognizer.class);
        doThrow(new SecurityException("denied")).when(failingRecognizer).startListening(any());
        TtcSpeechRecognizer.Listener secListener = mock(TtcSpeechRecognizer.Listener.class);
        TtcSpeechRecognizer secRecognizer =
                new TtcSpeechRecognizer(secListener, () -> failingRecognizer, () -> mPipeWriter);
        secRecognizer.start("en-US");
        verify(mPipeWriter).close();
        verify(failingRecognizer).destroy();
        HistogramWatcher secWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                UNAVAILABLE_HISTOGRAM, UnavailableReason.SECURITY_EXCEPTION)
                        .expectNoRecords(RESTARTS_PER_SESSION_HISTOGRAM)
                        .build();
        verify(secListener, never()).onUnavailable();
        ShadowLooper.idleMainLooper();
        verify(secListener).onUnavailable();
        secWatcher.assertExpected();
    }

    @Test
    public void testUnavailableWhenPipeFactoryReturnsNull() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                UNAVAILABLE_HISTOGRAM, UnavailableReason.PIPE_CREATE_FAILED)
                        .expectNoRecords(RESTARTS_PER_SESSION_HISTOGRAM)
                        .build();
        SpeechRecognizer recognizer = mock(SpeechRecognizer.class);
        TtcSpeechRecognizer missingPipe =
                new TtcSpeechRecognizer(mListener, () -> recognizer, () -> null);
        missingPipe.start("en-US");
        verify(recognizer).destroy();
        verify(mListener, never()).onUnavailable();
        ShadowLooper.idleMainLooper();
        verify(mListener).onUnavailable();
        watcher.assertExpected();
    }

    @Test
    public void testRestartSuppressesStalePostedUnavailable() {
        when(mPipeWriter.getReadFd()).thenReturn(mReadFd);
        SpeechRecognizer secondRecognizer = mock(SpeechRecognizer.class);
        SpeechRecognizer[] next = {null};
        TtcSpeechRecognizer recognizer =
                new TtcSpeechRecognizer(mListener, () -> next[0], () -> mPipeWriter);

        // First start fails synchronously and posts onUnavailable().
        recognizer.start("en-US");
        // Second start succeeds before the posted task runs.
        next[0] = secondRecognizer;
        recognizer.start("en-US");
        ShadowLooper.idleMainLooper();

        verify(mListener, never()).onUnavailable();
        verify(secondRecognizer, never()).destroy();
        verify(secondRecognizer).startListening(any());
    }

    @Test
    public void testErrorEndsSessionAndReportsUnavailable() {
        RecognitionListener sessionListener = startAndCaptureListener();
        SpeechRecognizer firstRecognizer = latestRecognizer();
        sessionListener.onError(SpeechRecognizer.ERROR_AUDIO);

        verify(mPipeWriter).close();
        verify(firstRecognizer).destroy();
        verify(mListener).onUnavailable();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S_V2)
    public void testUnavailableBeforeTiramisu() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(RECOGNIZER_HISTOGRAM, RecognizerType.NONE)
                        .expectIntRecord(UNAVAILABLE_HISTOGRAM, UnavailableReason.SDK_TOO_OLD)
                        .expectNoRecords(RESTARTS_PER_SESSION_HISTOGRAM)
                        .build();
        mRecognizer.start("en-US");
        assertEquals(0, mCreatedRecognizers.size());
        verify(mListener, never()).onUnavailable();
        ShadowLooper.idleMainLooper();
        verify(mListener).onUnavailable();
        watcher.assertExpected();
    }

    @Test
    public void testStopClosesSessionAndSuppressesStaleCallbacks() {
        RecognitionListener sessionListener = startAndCaptureListener();
        SpeechRecognizer firstRecognizer = latestRecognizer();
        mRecognizer.stop();
        verify(mPipeWriter).close();
        verify(firstRecognizer).destroy();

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

    @Test
    public void testRestartsOnSegmentedSessionEndAndRetryableErrors() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecords(
                                RESTART_REASON_HISTOGRAM,
                                RestartReason.END_OF_SEGMENTED_SESSION,
                                RestartReason.ERROR_NO_MATCH,
                                RestartReason.ERROR_SPEECH_TIMEOUT,
                                RestartReason.ERROR_RECOGNIZER_BUSY,
                                RestartReason.ERROR_SERVER_DISCONNECTED)
                        .build();
        RecognitionListener firstListener = startAndCaptureListener();
        assertEquals(1, mCreatedRecognizers.size());

        firstListener.onEndOfSegmentedSession();
        verify(mListener, times(1)).onSegmentReset();
        // Not restarted before the delay expires.
        ShadowLooper.idleMainLooper(
                TtcSpeechRecognizer.RESTART_DELAY_MS - 1, TimeUnit.MILLISECONDS);
        assertEquals(1, mCreatedRecognizers.size());

        ShadowLooper.idleMainLooper(1, TimeUnit.MILLISECONDS);
        assertEquals(2, mCreatedRecognizers.size());
        RecognitionListener secondListener = captureListener(latestRecognizer());

        // Stale callbacks from the previous session's listener are ignored after restart.
        firstListener.onPartialResults(resultBundle("stale"));
        firstListener.onError(SpeechRecognizer.ERROR_LANGUAGE_UNAVAILABLE);
        verify(mListener, never()).onHypothesis(anyString(), anyBoolean());
        verify(mListener, never()).onUnavailable();

        // Duplicate teardown callback on the same session listener only schedules one restart.
        secondListener.onError(SpeechRecognizer.ERROR_NO_MATCH);
        secondListener.onEndOfSegmentedSession();
        verify(mListener, times(2)).onSegmentReset();
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(3, mCreatedRecognizers.size());
        RecognitionListener listener = captureListener(latestRecognizer());

        listener.onError(SpeechRecognizer.ERROR_SPEECH_TIMEOUT);
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(4, mCreatedRecognizers.size());
        listener = captureListener(latestRecognizer());

        listener.onError(SpeechRecognizer.ERROR_RECOGNIZER_BUSY);
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(5, mCreatedRecognizers.size());
        listener = captureListener(latestRecognizer());

        listener.onError(SpeechRecognizer.ERROR_SERVER_DISCONNECTED);
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(6, mCreatedRecognizers.size());
        verify(mListener, times(5)).onSegmentReset();
        verify(mListener, never()).onUnavailable();
        watcher.assertExpected();
    }

    @Test
    public void testOnResultsRestartsUnlessStoppedInCallback() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(RESTART_REASON_HISTOGRAM, RestartReason.RESULTS_ENDED)
                        .expectIntRecord(RESTARTS_PER_SESSION_HISTOGRAM, 1)
                        .build();
        RecognitionListener listener = startAndCaptureListener();
        listener.onResults(resultBundle("look here"));
        verify(mListener).onHypothesis("look here", true);
        verify(mListener, times(1)).onSegmentReset();
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(2, mCreatedRecognizers.size());

        // Stopping inside onHypothesis cancels the restart via the generation check.
        RecognitionListener secondListener = captureListener(latestRecognizer());
        doAnswer(
                        invocation -> {
                            mRecognizer.stop();
                            return null;
                        })
                .when(mListener)
                .onHypothesis("stop now", true);
        secondListener.onResults(resultBundle("stop now"));
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(2, mCreatedRecognizers.size());
        verify(mListener, times(1)).onSegmentReset();
        watcher.assertExpected();
    }

    @Test
    public void testRestartBudgetRefillsAfterNonEmptyHypothesis() {
        RecognitionListener listener = startAndCaptureListener();
        for (int i = 0; i < TtcSpeechRecognizer.MAX_RESTARTS + 2; i++) {
            listener.onPartialResults(resultBundle("this"));
            listener.onEndOfSegmentedSession();
            ShadowLooper.idleMainLooper(
                    TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
            listener = captureListener(latestRecognizer());
        }
        assertEquals(TtcSpeechRecognizer.MAX_RESTARTS + 3, mCreatedRecognizers.size());
        verify(mListener, never()).onUnavailable();
    }

    @Test
    public void testRestartLimitReportsUnavailable() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(
                                RESTART_REASON_HISTOGRAM,
                                RestartReason.END_OF_SEGMENTED_SESSION,
                                TtcSpeechRecognizer.MAX_RESTARTS)
                        .expectIntRecord(
                                RESTARTS_PER_SESSION_HISTOGRAM, TtcSpeechRecognizer.MAX_RESTARTS)
                        .build();
        RecognitionListener listener = startAndCaptureListener();
        for (int i = 0; i < TtcSpeechRecognizer.MAX_RESTARTS; i++) {
            listener.onEndOfSegmentedSession();
            ShadowLooper.idleMainLooper(
                    TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
            listener = captureListener(latestRecognizer());
        }
        assertEquals(TtcSpeechRecognizer.MAX_RESTARTS + 1, mCreatedRecognizers.size());
        verify(mListener, never()).onUnavailable();

        // One more session end exhausts the budget and reports unavailable.
        listener.onEndOfSegmentedSession();
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(TtcSpeechRecognizer.MAX_RESTARTS + 1, mCreatedRecognizers.size());
        verify(mListener).onUnavailable();
        watcher.assertExpected();
    }

    @Test
    public void testPermanentErrorsReportUnavailableWithoutRestart() {
        RecognitionListener listener = startAndCaptureListener();
        listener.onError(SpeechRecognizer.ERROR_LANGUAGE_UNAVAILABLE);
        verify(mListener, times(1)).onUnavailable();
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(1, mCreatedRecognizers.size());

        mRecognizer.start("en-US");
        listener = captureListener(latestRecognizer());
        listener.onError(SpeechRecognizer.ERROR_LANGUAGE_NOT_SUPPORTED);
        verify(mListener, times(2)).onUnavailable();
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(2, mCreatedRecognizers.size());
    }

    @Test
    public void testStopCancelsPendingRestart() {
        RecognitionListener listener = startAndCaptureListener();
        listener.onEndOfSegmentedSession();
        mRecognizer.stop();
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        assertEquals(1, mCreatedRecognizers.size());
        verify(mListener, never()).onUnavailable();
    }

    @Test
    public void testDestroyDetachesNativeListener() {
        TtcSpeechRecognizer.Natives natives = mock(TtcSpeechRecognizer.Natives.class);
        TtcSpeechRecognizerJni.setInstanceForTesting(natives);
        TtcSpeechRecognizer.NativeListener nativeListener =
                new TtcSpeechRecognizer.NativeListener(1234L);
        TtcSpeechRecognizer recognizer =
                new TtcSpeechRecognizer(
                        nativeListener,
                        () -> {
                            SpeechRecognizer sr = mock(SpeechRecognizer.class);
                            mCreatedRecognizers.add(sr);
                            return sr;
                        },
                        () -> mPipeWriter);
        when(mPipeWriter.getReadFd()).thenReturn(mReadFd);
        recognizer.start("en-US");
        RecognitionListener sessionListener = captureListener(latestRecognizer());

        sessionListener.onPartialResults(resultBundle("this"));
        verify(natives).onHypothesis(1234L, "this", false);
        sessionListener.onEndOfSegmentedSession();
        verify(natives).onSegmentReset(1234L);

        recognizer.destroy();
        verify(mPipeWriter).close();
        // Neither stale callbacks nor direct listener calls reach native after destroy().
        sessionListener.onPartialResults(resultBundle("after destroy"));
        nativeListener.onHypothesis("detached", true);
        nativeListener.onSegmentReset();
        nativeListener.onUnavailable();
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        verify(natives, times(1)).onHypothesis(1234L, "this", false);
        verify(natives, never()).onHypothesis(1234L, "after destroy", false);
        verify(natives, never()).onHypothesis(1234L, "detached", true);
        verify(natives, times(1)).onSegmentReset(1234L);
        verify(natives, never()).onUnavailable(1234L);
    }

    @Test
    public void testRecordsRecognizerTypeOncePerStart() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(RECOGNIZER_HISTOGRAM, RecognizerType.ON_DEVICE_DEFAULT)
                        .expectNoRecords(UNAVAILABLE_HISTOGRAM)
                        .build();
        when(mPipeWriter.getReadFd()).thenReturn(mReadFd);
        TtcSpeechRecognizer recognizer =
                TtcSpeechRecognizer.createWithSelectionForTesting(
                        mListener,
                        () -> {
                            SpeechRecognizer sr = mock(SpeechRecognizer.class);
                            mCreatedRecognizers.add(sr);
                            return new RecognizerSelection(sr, RecognizerType.ON_DEVICE_DEFAULT);
                        },
                        () -> mPipeWriter);

        recognizer.start("en-US");
        captureListener(latestRecognizer()).onEndOfSegmentedSession();
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        recognizer.stop();
        watcher.assertExpected();
    }

    @Test
    public void testRecordsUnavailableReasons() {
        HistogramWatcher langWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        UNAVAILABLE_HISTOGRAM, UnavailableReason.LANGUAGE_UNAVAILABLE);
        startAndCaptureListener().onError(SpeechRecognizer.ERROR_LANGUAGE_UNAVAILABLE);
        langWatcher.assertExpected();

        HistogramWatcher tooManyRequestsWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        UNAVAILABLE_HISTOGRAM, UnavailableReason.TOO_MANY_REQUESTS);
        startAndCaptureListener().onError(SpeechRecognizer.ERROR_TOO_MANY_REQUESTS);
        tooManyRequestsWatcher.assertExpected();

        HistogramWatcher limitWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        UNAVAILABLE_HISTOGRAM, UnavailableReason.RESTART_LIMIT_REACHED);
        RecognitionListener listener = startAndCaptureListener();
        for (int i = 0; i <= TtcSpeechRecognizer.MAX_RESTARTS; i++) {
            listener.onEndOfSegmentedSession();
            ShadowLooper.idleMainLooper(
                    TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
            if (i < TtcSpeechRecognizer.MAX_RESTARTS) {
                listener = captureListener(latestRecognizer());
            }
        }
        limitWatcher.assertExpected();
    }

    @Test
    public void testRecordsRestartReasonsAndSessionCountOnStop() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                RESTART_REASON_HISTOGRAM, RestartReason.END_OF_SEGMENTED_SESSION)
                        .expectIntRecord(RESTART_REASON_HISTOGRAM, RestartReason.ERROR_NO_MATCH)
                        .expectIntRecord(RESTARTS_PER_SESSION_HISTOGRAM, 2)
                        .build();
        RecognitionListener listener = startAndCaptureListener();
        listener.onEndOfSegmentedSession();
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        captureListener(latestRecognizer()).onError(SpeechRecognizer.ERROR_NO_MATCH);
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        mRecognizer.stop();
        // Stopping a second time does not record RestartsPerSession again.
        mRecognizer.stop();
        watcher.assertExpected();
    }

    @Test
    public void testReentrantStopInOnUnavailableRecordsRestartsOnce() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(UNAVAILABLE_HISTOGRAM, UnavailableReason.AUDIO_ERROR)
                        .expectIntRecord(RESTARTS_PER_SESSION_HISTOGRAM, 0)
                        .build();
        doAnswer(
                        invocation -> {
                            mRecognizer.stop();
                            return null;
                        })
                .when(mListener)
                .onUnavailable();
        startAndCaptureListener().onError(SpeechRecognizer.ERROR_AUDIO);
        watcher.assertExpected();
    }

    @Test
    public void testFailedRestartStillRecordsRestartsPerSession() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                RECOGNIZER_HISTOGRAM, RecognizerType.SPEECH_SERVICES_BY_GOOGLE)
                        .expectIntRecord(
                                RESTART_REASON_HISTOGRAM, RestartReason.END_OF_SEGMENTED_SESSION)
                        .expectIntRecord(RESTARTS_PER_SESSION_HISTOGRAM, 1)
                        .expectIntRecord(UNAVAILABLE_HISTOGRAM, UnavailableReason.NO_RECOGNIZER)
                        .build();
        when(mPipeWriter.getReadFd()).thenReturn(mReadFd);
        SpeechRecognizer initialSr = mock(SpeechRecognizer.class);
        boolean[] first = {true};
        TtcSpeechRecognizer.Listener restartListener = mock(TtcSpeechRecognizer.Listener.class);
        TtcSpeechRecognizer recognizer =
                new TtcSpeechRecognizer(
                        restartListener,
                        () -> {
                            if (first[0]) {
                                first[0] = false;
                                return initialSr;
                            }
                            return null;
                        },
                        () -> mPipeWriter);
        recognizer.start("en-US");
        captureListener(initialSr).onEndOfSegmentedSession();
        ShadowLooper.idleMainLooper(TtcSpeechRecognizer.RESTART_DELAY_MS, TimeUnit.MILLISECONDS);
        ShadowLooper.idleMainLooper();
        verify(restartListener).onUnavailable();
        watcher.assertExpected();
    }
}
