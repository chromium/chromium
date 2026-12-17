// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ResolveInfo;
import android.media.AudioFormat;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.speech.RecognitionListener;
import android.speech.RecognitionService;
import android.speech.RecognizerIntent;
import android.speech.SpeechRecognizer;

import androidx.annotation.IntDef;
import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.function.Supplier;

/**
 * Runs an on-device Android {@link SpeechRecognizer} fed by a {@link TtcAudioPipeWriter} for a TTC
 * session. Prefers Speech Services by Google with {@code EXTRA_PREFER_OFFLINE}, falling back to the
 * device's on-device recognizer if absent, and reports unavailable otherwise.
 */
@JNINamespace("ttc")
@NullMarked
class TtcSpeechRecognizer {
    @VisibleForTesting static final String RECOGNITION_PACKAGE = "com.google.android.tts";

    @VisibleForTesting
    static final String EXTRA_UNSTABLE_TEXT = "android.speech.extra.UNSTABLE_TEXT";

    @VisibleForTesting static final String EXTRA_FINAL_RESULT = "final_result";
    @VisibleForTesting static final int MAX_RESTARTS = 5;
    @VisibleForTesting static final long RESTART_DELAY_MS = 200;
    @VisibleForTesting static final int SAMPLE_RATE_HZ = 16000;

    // These values are persisted to logs. Entries should not be renumbered and numeric values
    // should never be reused.
    // LINT.IfChange(TtcAndroidSpeechRecognizer)
    @IntDef({
        RecognizerType.SPEECH_SERVICES_BY_GOOGLE,
        RecognizerType.ON_DEVICE_DEFAULT,
        RecognizerType.NONE
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface RecognizerType {
        int SPEECH_SERVICES_BY_GOOGLE = 0;
        int ON_DEVICE_DEFAULT = 1;
        int NONE = 2;
        int NUM_ENTRIES = 3;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/ttc/enums.xml:TtcAndroidSpeechRecognizer)

    // These values are persisted to logs. Entries should not be renumbered and numeric values
    // should never be reused.
    // LINT.IfChange(TtcAndroidSpeechRestartReason)
    @IntDef({
        RestartReason.END_OF_SEGMENTED_SESSION,
        RestartReason.RESULTS_ENDED,
        RestartReason.PIPE_WRITE_FAILED,
        RestartReason.ERROR_NO_MATCH,
        RestartReason.ERROR_SPEECH_TIMEOUT,
        RestartReason.ERROR_RECOGNIZER_BUSY,
        RestartReason.ERROR_SERVER_DISCONNECTED
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface RestartReason {
        int END_OF_SEGMENTED_SESSION = 0;
        int RESULTS_ENDED = 1;
        int PIPE_WRITE_FAILED = 2;
        int ERROR_NO_MATCH = 3;
        int ERROR_SPEECH_TIMEOUT = 4;
        int ERROR_RECOGNIZER_BUSY = 5;
        int ERROR_SERVER_DISCONNECTED = 6;
        int NUM_ENTRIES = 7;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/ttc/enums.xml:TtcAndroidSpeechRestartReason)

    // These values are persisted to logs. Entries should not be renumbered and numeric values
    // should never be reused.
    // LINT.IfChange(TtcAndroidSpeechUnavailableReason)
    @IntDef({
        UnavailableReason.SDK_TOO_OLD,
        UnavailableReason.NO_RECOGNIZER,
        UnavailableReason.PIPE_CREATE_FAILED,
        UnavailableReason.SECURITY_EXCEPTION,
        UnavailableReason.RESTART_LIMIT_REACHED,
        UnavailableReason.LANGUAGE_NOT_SUPPORTED,
        UnavailableReason.LANGUAGE_UNAVAILABLE,
        UnavailableReason.INSUFFICIENT_PERMISSIONS,
        UnavailableReason.AUDIO_ERROR,
        UnavailableReason.CLIENT_ERROR,
        UnavailableReason.NETWORK_ERROR,
        UnavailableReason.SERVER_ERROR,
        UnavailableReason.TOO_MANY_REQUESTS,
        UnavailableReason.OTHER_ERROR
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface UnavailableReason {
        int SDK_TOO_OLD = 0;
        int NO_RECOGNIZER = 1;
        int PIPE_CREATE_FAILED = 2;
        int SECURITY_EXCEPTION = 3;
        int RESTART_LIMIT_REACHED = 4;
        int LANGUAGE_NOT_SUPPORTED = 5;
        int LANGUAGE_UNAVAILABLE = 6;
        int INSUFFICIENT_PERMISSIONS = 7;
        int AUDIO_ERROR = 8;
        int CLIENT_ERROR = 9;
        int NETWORK_ERROR = 10;
        int SERVER_ERROR = 11;
        int TOO_MANY_REQUESTS = 12;
        int OTHER_ERROR = 13;
        int NUM_ENTRIES = 14;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/ttc/enums.xml:TtcAndroidSpeechUnavailableReason)

    @VisibleForTesting
    static final class RecognizerSelection {
        final @Nullable SpeechRecognizer mRecognizer;
        final @RecognizerType int mType;

        RecognizerSelection(@Nullable SpeechRecognizer recognizer, @RecognizerType int type) {
            mRecognizer = recognizer;
            mType = type;
        }
    }

    @VisibleForTesting
    interface RecognizerFactory {
        RecognizerSelection create();
    }

    interface Listener {
        void onHypothesis(String text, boolean isFinal);

        void onSegmentReset();

        void onUnavailable();
    }

    private final Listener mListener;
    private final RecognizerFactory mRecognizerFactory;
    private final Supplier<@Nullable TtcAudioPipeWriter> mPipeFactory;

    private boolean mActive;
    private boolean mSessionStarted;
    private int mGeneration;
    private int mRestartsRemaining;
    private int mTotalRestarts;
    private @Nullable String mLocale;
    private @Nullable SpeechRecognizer mRecognizer;
    private @Nullable TtcAudioPipeWriter mPipeWriter;

    @CalledByNative
    static TtcSpeechRecognizer create(long nativeAndroidSpeechSource) {
        return new TtcSpeechRecognizer(new NativeListener(nativeAndroidSpeechSource));
    }

    TtcSpeechRecognizer(Listener listener) {
        this(
                listener,
                () -> createDefaultRecognizer(ContextUtils.getApplicationContext()),
                TtcAudioPipeWriter::create);
    }

    @VisibleForTesting
    TtcSpeechRecognizer(
            Listener listener,
            Supplier<@Nullable SpeechRecognizer> recognizerFactory,
            Supplier<@Nullable TtcAudioPipeWriter> pipeFactory) {
        this(
                listener,
                (RecognizerFactory)
                        () -> {
                            SpeechRecognizer recognizer = recognizerFactory.get();
                            return new RecognizerSelection(
                                    recognizer,
                                    recognizer != null
                                            ? RecognizerType.SPEECH_SERVICES_BY_GOOGLE
                                            : RecognizerType.NONE);
                        },
                pipeFactory);
    }

    static TtcSpeechRecognizer createWithSelectionForTesting(
            Listener listener,
            RecognizerFactory recognizerFactory,
            Supplier<@Nullable TtcAudioPipeWriter> pipeFactory) {
        return new TtcSpeechRecognizer(listener, recognizerFactory, pipeFactory);
    }

    private TtcSpeechRecognizer(
            Listener listener,
            RecognizerFactory recognizerFactory,
            Supplier<@Nullable TtcAudioPipeWriter> pipeFactory) {
        mListener = listener;
        mRecognizerFactory = recognizerFactory;
        mPipeFactory = pipeFactory;
    }

    /** Starts an on-device recognition session for {@code locale} (e.g. "en-US"). */
    @CalledByNative
    void start(@JniType("std::string_view") String locale) {
        ThreadUtils.assertOnUiThread();
        recordRestartsPerSession();
        endSession();
        mGeneration++;
        mActive = true;
        mSessionStarted = false;
        mTotalRestarts = 0;
        mLocale = locale;
        mRestartsRemaining = MAX_RESTARTS;
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) {
            recordRecognizerType(RecognizerType.NONE);
            postUnavailable(UnavailableReason.SDK_TOO_OLD);
            return;
        }
        startSession(locale, /* isRestart= */ false);
    }

    /** Feeds a 16 kHz mono 16-bit PCM chunk into the active pipe, if any. */
    @CalledByNative
    void pushAudio(byte[] pcm) {
        ThreadUtils.assertOnUiThread();
        TtcAudioPipeWriter writer = mPipeWriter;
        if (writer == null || pcm.length == 0) {
            return;
        }
        if (!writer.write(pcm)) {
            endSession();
            scheduleRestart(RestartReason.PIPE_WRITE_FAILED);
        }
    }

    /** Stops recognition and closes the audio pipe. Safe to call more than once. */
    @CalledByNative
    void stop() {
        ThreadUtils.assertOnUiThread();
        recordRestartsPerSession();
        mActive = false;
        mLocale = null;
        mGeneration++;
        endSession();
    }

    /** Stops recognition and ensures no future callbacks reach native code. */
    @CalledByNative
    void destroy() {
        ThreadUtils.assertOnUiThread();
        if (mListener instanceof NativeListener nativeListener) {
            nativeListener.detach();
        }
        stop();
    }

    @RequiresApi(Build.VERSION_CODES.TIRAMISU)
    private void startSession(String locale, boolean isRestart) {
        endSession();
        RecognizerSelection selection = mRecognizerFactory.create();
        if (!isRestart) {
            recordRecognizerType(selection.mType);
        }
        SpeechRecognizer recognizer = selection.mRecognizer;
        if (recognizer == null) {
            postUnavailable(UnavailableReason.NO_RECOGNIZER);
            return;
        }
        TtcAudioPipeWriter pipeWriter = mPipeFactory.get();
        if (pipeWriter == null) {
            destroyRecognizer(recognizer);
            postUnavailable(UnavailableReason.PIPE_CREATE_FAILED);
            return;
        }

        mRecognizer = recognizer;
        mPipeWriter = pipeWriter;
        recognizer.setRecognitionListener(new SessionListener(recognizer));
        try {
            recognizer.startListening(buildIntent(locale, pipeWriter.getReadFd()));
            mSessionStarted = true;
        } catch (SecurityException e) {
            endSession();
            postUnavailable(UnavailableReason.SECURITY_EXCEPTION);
        }
    }

    private void endSession() {
        TtcAudioPipeWriter writer = mPipeWriter;
        mPipeWriter = null;
        if (writer != null) {
            writer.close();
        }
        SpeechRecognizer recognizer = mRecognizer;
        mRecognizer = null;
        if (recognizer != null) {
            destroyRecognizer(recognizer);
        }
    }

    private static void destroyRecognizer(SpeechRecognizer recognizer) {
        try {
            recognizer.destroy();
        } catch (IllegalArgumentException ignored) {
            // Thrown on some devices when the service was already unbound.
        }
    }

    @RequiresApi(Build.VERSION_CODES.TIRAMISU)
    private static Intent buildIntent(String locale, ParcelFileDescriptor readFd) {
        Intent intent = new Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH);
        intent.putExtra(
                RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM);
        intent.putExtra(RecognizerIntent.EXTRA_LANGUAGE, locale);
        // Keeps Speech Services by Google on the device; without this it uses its server.
        intent.putExtra(RecognizerIntent.EXTRA_PREFER_OFFLINE, true);
        intent.putExtra(RecognizerIntent.EXTRA_PARTIAL_RESULTS, true);
        intent.putExtra(RecognizerIntent.EXTRA_AUDIO_SOURCE, readFd);
        intent.putExtra(RecognizerIntent.EXTRA_AUDIO_SOURCE_CHANNEL_COUNT, 1);
        intent.putExtra(
                RecognizerIntent.EXTRA_AUDIO_SOURCE_ENCODING, AudioFormat.ENCODING_PCM_16BIT);
        intent.putExtra(RecognizerIntent.EXTRA_AUDIO_SOURCE_SAMPLING_RATE, SAMPLE_RATE_HZ);
        intent.putExtra(
                RecognizerIntent.EXTRA_SEGMENTED_SESSION, RecognizerIntent.EXTRA_AUDIO_SOURCE);
        return intent;
    }

    private static RecognizerSelection createDefaultRecognizer(Context context) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) {
            return new RecognizerSelection(null, RecognizerType.NONE);
        }
        ComponentName service = findRecognitionService(context);
        if (service != null) {
            return new RecognizerSelection(
                    SpeechRecognizer.createSpeechRecognizer(context, service),
                    RecognizerType.SPEECH_SERVICES_BY_GOOGLE);
        }
        if (SpeechRecognizer.isOnDeviceRecognitionAvailable(context)) {
            return new RecognizerSelection(
                    SpeechRecognizer.createOnDeviceSpeechRecognizer(context),
                    RecognizerType.ON_DEVICE_DEFAULT);
        }
        return new RecognizerSelection(null, RecognizerType.NONE);
    }

    @VisibleForTesting
    static @Nullable ComponentName findRecognitionService(Context context) {
        Intent intent = new Intent(RecognitionService.SERVICE_INTERFACE);
        for (ResolveInfo info : context.getPackageManager().queryIntentServices(intent, 0)) {
            if (info.serviceInfo != null
                    && RECOGNITION_PACKAGE.equals(info.serviceInfo.packageName)) {
                return new ComponentName(info.serviceInfo.packageName, info.serviceInfo.name);
            }
        }
        return null;
    }

    private static void recordRecognizerType(@RecognizerType int type) {
        RecordHistogram.recordEnumeratedHistogram(
                "Ttc.GetPointer.Speech.Android.Recognizer", type, RecognizerType.NUM_ENTRIES);
    }

    private void recordRestartsPerSession() {
        if (!mSessionStarted) {
            return;
        }
        mSessionStarted = false;
        RecordHistogram.recordCount1000Histogram(
                "Ttc.GetPointer.Speech.Android.RestartsPerSession", mTotalRestarts);
    }

    private void postUnavailable(@UnavailableReason int reason) {
        int generation = mGeneration;
        PostTask.postTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    if (mGeneration == generation) {
                        notifyUnavailable(reason);
                    }
                });
    }

    private void notifyUnavailable(@UnavailableReason int reason) {
        if (!mActive) {
            return;
        }
        recordRestartsPerSession();
        RecordHistogram.recordEnumeratedHistogram(
                "Ttc.GetPointer.Speech.Android.UnavailableReason",
                reason,
                UnavailableReason.NUM_ENTRIES);
        mActive = false;
        mLocale = null;
        mListener.onUnavailable();
    }

    private void scheduleRestart(@RestartReason int reason) {
        if (!mActive || mLocale == null || Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) {
            return;
        }
        if (mRestartsRemaining <= 0) {
            notifyUnavailable(UnavailableReason.RESTART_LIMIT_REACHED);
            return;
        }
        int generation = mGeneration;
        mListener.onSegmentReset();
        if (!mActive || mGeneration != generation || mLocale == null) {
            return;
        }
        mRestartsRemaining--;
        mTotalRestarts++;
        RecordHistogram.recordEnumeratedHistogram(
                "Ttc.GetPointer.Speech.Android.RestartReason", reason, RestartReason.NUM_ENTRIES);
        String locale = mLocale;
        PostTask.postDelayedTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    if (mActive && mGeneration == generation) {
                        startSession(locale, /* isRestart= */ true);
                    }
                },
                RESTART_DELAY_MS);
    }

    private void handleError(int error) {
        switch (error) {
            case SpeechRecognizer.ERROR_NO_MATCH:
                scheduleRestart(RestartReason.ERROR_NO_MATCH);
                return;
            case SpeechRecognizer.ERROR_SPEECH_TIMEOUT:
                scheduleRestart(RestartReason.ERROR_SPEECH_TIMEOUT);
                return;
            case SpeechRecognizer.ERROR_RECOGNIZER_BUSY:
                scheduleRestart(RestartReason.ERROR_RECOGNIZER_BUSY);
                return;
            case SpeechRecognizer.ERROR_SERVER_DISCONNECTED:
                scheduleRestart(RestartReason.ERROR_SERVER_DISCONNECTED);
                return;
            default:
                notifyUnavailable(toUnavailableReason(error));
                return;
        }
    }

    private static @UnavailableReason int toUnavailableReason(int error) {
        switch (error) {
            case SpeechRecognizer.ERROR_LANGUAGE_NOT_SUPPORTED:
                return UnavailableReason.LANGUAGE_NOT_SUPPORTED;
            case SpeechRecognizer.ERROR_LANGUAGE_UNAVAILABLE:
                return UnavailableReason.LANGUAGE_UNAVAILABLE;
            case SpeechRecognizer.ERROR_INSUFFICIENT_PERMISSIONS:
                return UnavailableReason.INSUFFICIENT_PERMISSIONS;
            case SpeechRecognizer.ERROR_AUDIO:
                return UnavailableReason.AUDIO_ERROR;
            case SpeechRecognizer.ERROR_CLIENT:
                return UnavailableReason.CLIENT_ERROR;
            case SpeechRecognizer.ERROR_NETWORK:
            case SpeechRecognizer.ERROR_NETWORK_TIMEOUT:
                return UnavailableReason.NETWORK_ERROR;
            case SpeechRecognizer.ERROR_SERVER:
                return UnavailableReason.SERVER_ERROR;
            case SpeechRecognizer.ERROR_TOO_MANY_REQUESTS:
                return UnavailableReason.TOO_MANY_REQUESTS;
            default:
                return UnavailableReason.OTHER_ERROR;
        }
    }

    private void deliverResult(@Nullable Bundle bundle, boolean isFinal) {
        if (!mActive || bundle == null) {
            return;
        }
        String text = firstString(bundle.getStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION));
        if (!isFinal) {
            text += firstString(bundle.getStringArrayList(EXTRA_UNSTABLE_TEXT));
        }
        if (!text.isEmpty()) {
            mRestartsRemaining = MAX_RESTARTS;
        }
        if (isFinal || !text.isEmpty()) {
            mListener.onHypothesis(text, isFinal);
        }
    }

    private static String firstString(@Nullable ArrayList<String> list) {
        if (list == null || list.isEmpty() || list.get(0) == null) {
            return "";
        }
        return list.get(0);
    }

    /**
     * Per-session {@link RecognitionListener} bound to one {@link SpeechRecognizer} instance so
     * stale or duplicate callbacks after teardown cannot interfere with a later session.
     */
    private final class SessionListener implements RecognitionListener {
        private final SpeechRecognizer mOwner;

        SessionListener(SpeechRecognizer owner) {
            mOwner = owner;
        }

        private boolean isCurrent() {
            return mRecognizer == mOwner;
        }

        @Override
        public void onReadyForSpeech(@Nullable Bundle params) {
            if (!isCurrent()) {
                return;
            }
            TtcAudioPipeWriter writer = mPipeWriter;
            if (writer != null) {
                writer.closeReadFd();
            }
        }

        @Override
        public void onPartialResults(@Nullable Bundle partialResults) {
            if (!isCurrent() || partialResults == null) {
                return;
            }
            deliverResult(partialResults, partialResults.getBoolean(EXTRA_FINAL_RESULT, false));
        }

        @Override
        public void onSegmentResults(@Nullable Bundle segmentResults) {
            if (!isCurrent()) {
                return;
            }
            deliverResult(segmentResults, /* isFinal= */ true);
        }

        @Override
        public void onResults(@Nullable Bundle results) {
            if (!isCurrent()) {
                return;
            }
            int generation = mGeneration;
            endSession();
            deliverResult(results, /* isFinal= */ true);
            if (mGeneration == generation) {
                scheduleRestart(RestartReason.RESULTS_ENDED);
            }
        }

        @Override
        public void onEndOfSegmentedSession() {
            if (!isCurrent()) {
                return;
            }
            endSession();
            scheduleRestart(RestartReason.END_OF_SEGMENTED_SESSION);
        }

        @Override
        public void onError(int error) {
            if (!isCurrent()) {
                return;
            }
            endSession();
            handleError(error);
        }

        @Override
        public void onBeginningOfSpeech() {}

        @Override
        public void onRmsChanged(float rmsdB) {}

        @Override
        public void onBufferReceived(byte[] buffer) {}

        @Override
        public void onEndOfSpeech() {}

        @Override
        public void onEvent(int eventType, @Nullable Bundle params) {}
    }

    @VisibleForTesting
    static final class NativeListener implements Listener {
        private long mNativePtr;

        NativeListener(long nativePtr) {
            mNativePtr = nativePtr;
        }

        void detach() {
            mNativePtr = 0;
        }

        @Override
        public void onHypothesis(String text, boolean isFinal) {
            if (mNativePtr != 0) {
                TtcSpeechRecognizerJni.get().onHypothesis(mNativePtr, text, isFinal);
            }
        }

        @Override
        public void onSegmentReset() {
            if (mNativePtr != 0) {
                TtcSpeechRecognizerJni.get().onSegmentReset(mNativePtr);
            }
        }

        @Override
        public void onUnavailable() {
            if (mNativePtr != 0) {
                TtcSpeechRecognizerJni.get().onUnavailable(mNativePtr);
            }
        }
    }

    @NativeMethods
    interface Natives {
        void onHypothesis(
                long nativeAndroidSpeechSource,
                @JniType("std::string") String text,
                boolean isFinal);

        void onSegmentReset(long nativeAndroidSpeechSource);

        void onUnavailable(long nativeAndroidSpeechSource);
    }
}
