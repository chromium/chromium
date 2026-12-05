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

import androidx.annotation.RequiresApi;
import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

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

    interface Listener {
        void onHypothesis(String text, boolean isFinal);

        void onSegmentReset();

        void onUnavailable();
    }

    private final Listener mListener;
    private final Supplier<@Nullable SpeechRecognizer> mRecognizerFactory;
    private final Supplier<@Nullable TtcAudioPipeWriter> mPipeFactory;

    private boolean mActive;
    private int mGeneration;
    private int mRestartsRemaining;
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
        mListener = listener;
        mRecognizerFactory = recognizerFactory;
        mPipeFactory = pipeFactory;
    }

    /** Starts an on-device recognition session for {@code locale} (e.g. "en-US"). */
    @CalledByNative
    void start(@JniType("std::string_view") String locale) {
        ThreadUtils.assertOnUiThread();
        endSession();
        mGeneration++;
        mActive = true;
        mLocale = locale;
        mRestartsRemaining = MAX_RESTARTS;
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) {
            postUnavailable();
            return;
        }
        startSession(locale);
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
            scheduleRestart();
        }
    }

    /** Stops recognition and closes the audio pipe. Safe to call more than once. */
    @CalledByNative
    void stop() {
        ThreadUtils.assertOnUiThread();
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
    private void startSession(String locale) {
        endSession();
        SpeechRecognizer recognizer = mRecognizerFactory.get();
        if (recognizer == null) {
            postUnavailable();
            return;
        }
        TtcAudioPipeWriter pipeWriter = mPipeFactory.get();
        if (pipeWriter == null) {
            destroyRecognizer(recognizer);
            postUnavailable();
            return;
        }

        mRecognizer = recognizer;
        mPipeWriter = pipeWriter;
        recognizer.setRecognitionListener(new SessionListener(recognizer));
        try {
            recognizer.startListening(buildIntent(locale, pipeWriter.getReadFd()));
        } catch (SecurityException e) {
            endSession();
            postUnavailable();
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

    private static @Nullable SpeechRecognizer createDefaultRecognizer(Context context) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) {
            return null;
        }
        ComponentName service = findRecognitionService(context);
        if (service != null) {
            return SpeechRecognizer.createSpeechRecognizer(context, service);
        }
        if (SpeechRecognizer.isOnDeviceRecognitionAvailable(context)) {
            return SpeechRecognizer.createOnDeviceSpeechRecognizer(context);
        }
        return null;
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

    private void postUnavailable() {
        int generation = mGeneration;
        PostTask.postTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    if (mGeneration == generation) {
                        notifyUnavailable();
                    }
                });
    }

    private void notifyUnavailable() {
        if (!mActive) {
            return;
        }
        mActive = false;
        mLocale = null;
        mListener.onUnavailable();
    }

    private void scheduleRestart() {
        if (!mActive || mLocale == null || Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) {
            return;
        }
        if (mRestartsRemaining <= 0) {
            notifyUnavailable();
            return;
        }
        int generation = mGeneration;
        mListener.onSegmentReset();
        if (!mActive || mGeneration != generation || mLocale == null) {
            return;
        }
        mRestartsRemaining--;
        String locale = mLocale;
        PostTask.postDelayedTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    if (mActive && mGeneration == generation) {
                        startSession(locale);
                    }
                },
                RESTART_DELAY_MS);
    }

    private static boolean isRestartableError(int error) {
        return error == SpeechRecognizer.ERROR_NO_MATCH
                || error == SpeechRecognizer.ERROR_SPEECH_TIMEOUT
                || error == SpeechRecognizer.ERROR_RECOGNIZER_BUSY
                || error == SpeechRecognizer.ERROR_SERVER_DISCONNECTED;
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
                scheduleRestart();
            }
        }

        @Override
        public void onEndOfSegmentedSession() {
            if (!isCurrent()) {
                return;
            }
            endSession();
            scheduleRestart();
        }

        @Override
        public void onError(int error) {
            if (!isCurrent()) {
                return;
            }
            endSession();
            if (isRestartableError(error)) {
                scheduleRestart();
            } else {
                notifyUnavailable();
            }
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
