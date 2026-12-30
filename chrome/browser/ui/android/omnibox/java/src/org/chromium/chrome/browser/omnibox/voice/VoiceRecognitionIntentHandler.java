// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox.voice;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.speech.RecognizerIntent;
import android.text.TextUtils;

import androidx.annotation.IntDef;
import androidx.annotation.VisibleForTesting;

import org.chromium.base.ApplicationState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.ApplicationStatus.ApplicationStateListener;
import org.chromium.base.ThreadUtils;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.R;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.util.BrowserUiUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.base.WindowAndroid.IntentCallback;
import org.chromium.ui.permissions.PermissionCallback;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.List;
import java.util.function.Supplier;

/**
 * Handles the speech recognition intent, either the platform-specific one or the Google app Voice
 * Plate. Encapsulates permission checks, intent launching, result parsing, and metrics.
 */
@NullMarked
public class VoiceRecognitionIntentHandler {
    /** The minimum confidence value reported for a manually stopped voice recognition result. */
    private static final float MIN_CONFIDENCE = 0.0f;

    /** The maximum confidence value reported for a voice recognition result. */
    private static final float MAX_CONFIDENCE = 1.0f;

    /**
     * VoiceInteractionEventSource defined in tools/metrics/histograms/enums.xml.
     *
     * <p>Do not reorder or remove items, only add new items before NUM_ENTRIES.
     */
    @IntDef({
        VoiceInteractionSource.OMNIBOX,
        VoiceInteractionSource.NTP,
        VoiceInteractionSource.SEARCH_WIDGET,
        VoiceInteractionSource.TASKS_SURFACE,
        VoiceInteractionSource.TOOLBAR,
        VoiceInteractionSource.COMPOSEBOX
    })
    @Retention(RetentionPolicy.SOURCE)
    public @interface VoiceInteractionSource {
        int OMNIBOX = 0;
        int NTP = 1;
        int SEARCH_WIDGET = 2;
        int TASKS_SURFACE = 3;
        int TOOLBAR = 4;
        int COMPOSEBOX = 5;

        // Be sure to also update enums.xml when updating these values.
        int NUM_ENTRIES = 6;
    }

    // LINT.IfChange(VoiceSearchIntentLaunchResult)
    @IntDef({
        IntentLaunchResult.SUCCESS,
        IntentLaunchResult.FAILED,
        IntentLaunchResult.SECURITY_EXCEPTION,
    })
    @Retention(RetentionPolicy.SOURCE)
    @VisibleForTesting
    @interface IntentLaunchResult {
        int SUCCESS = 0;
        int FAILED = 1;
        int SECURITY_EXCEPTION = 2;

        int NUM_ENTRIES = 3;
    }

    // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:VoiceSearchIntentLaunchResult)

    /** A storage class that holds voice recognition string matches and confidence scores. */
    public static class VoiceResult {
        private final String mMatch;
        private final float mConfidence;

        public VoiceResult(String match, float confidence) {
            mMatch = match;
            mConfidence = confidence;
        }

        /**
         * @return The text match from the voice recognition.
         */
        public String getMatch() {
            return mMatch;
        }

        /**
         * @return The confidence value of the recognition that should go from 0.0 to 1.0.
         */
        public float getConfidence() {
            return mConfidence;
        }
    }

    public interface RecognitionCallback {
        /** Called when transcription completes successfully with results. */
        void onCompleted(List<VoiceResult> results);

        /** Called when the speech recognition fails or is canceled. */
        void onCanceled();

        /** Called when voice availability is impacted (e.g. permanent permission denial). */
        void onAvailabilityImpacted();
    }

    private final WindowAndroid mWindowAndroid;
    private final Supplier<@Nullable Profile> mProfileSupplier;
    private @Nullable Long mQueryStartTimeMs;
    private @Nullable Boolean mIsVoiceSearchEnabledCached;
    private boolean mRegisteredActivityStateListener;
    private final ApplicationStateListener mApplicationStateListener =
            this::onApplicationStateChange;

    public VoiceRecognitionIntentHandler(
            WindowAndroid windowAndroid, Supplier<@Nullable Profile> profileSupplier) {
        mWindowAndroid = windowAndroid;
        mProfileSupplier = profileSupplier;
    }

    public void destroy() {
        if (mRegisteredActivityStateListener) {
            ApplicationStatus.unregisterApplicationStateListener(mApplicationStateListener);
            mRegisteredActivityStateListener = false;
        }
    }

    private void onApplicationStateChange(@ApplicationState int newState) {
        if (newState == ApplicationState.HAS_PAUSED_ACTIVITIES) {
            mIsVoiceSearchEnabledCached = null;
        }
    }

    /** Checks if voice search is enabled for the given window. */
    public boolean isVoiceSearchEnabled() {
        if (mWindowAndroid == null) return false;
        Activity activity = mWindowAndroid.getActivity().get();
        if (activity == null) return false;
        Profile profile = mProfileSupplier.get();
        if (!VoiceRecognitionUtil.isVoiceSearchPermittedByPolicy(
                profile, /* strictPolicyCheck= */ false)) {
            return false;
        }

        if (mIsVoiceSearchEnabledCached == null) {
            mIsVoiceSearchEnabledCached =
                    !BrowserUiUtils.isAndroidAutoProjected(activity)
                            && VoiceRecognitionUtil.isVoiceSearchEnabled(mWindowAndroid, profile);

            if (!mRegisteredActivityStateListener) {
                ApplicationStatus.registerApplicationStateListener(mApplicationStateListener);
                mRegisteredActivityStateListener = true;
            }
        }

        return mIsVoiceSearchEnabledCached;
    }

    /**
     * Starts the speech recognition flow using the system speech recognizer.
     *
     * @param source The source of the voice search initiation, such as NTP or omnibox.
     * @param callback The callback to receive completion or cancellation events.
     */
    public void startVoiceRecognition(
            @VoiceInteractionSource int source, RecognitionCallback callback) {
        startVoiceRecognition(source, callback, /* voicePlateIntent= */ null);
    }

    /**
     * Starts the speech recognition flow.
     *
     * <p>Enterprise policy and audio permission checks apply regardless of the recognizer used.
     *
     * @param source The source of the voice search initiation, such as NTP or omnibox.
     * @param callback The callback to receive completion or cancellation events.
     * @param voicePlateIntent Optional intent delegating recognition to the Google app Voice Plate.
     *     Results returned by the Voice Plate are treated as high confidence. When null, or when
     *     the intent cannot be launched, the system speech recognizer is used instead.
     */
    public void startVoiceRecognition(
            @VoiceInteractionSource int source,
            RecognitionCallback callback,
            @Nullable Intent voicePlateIntent) {
        ThreadUtils.assertOnUiThread();
        startTrackingQueryDuration();

        if (mWindowAndroid == null) {
            callback.onCanceled();
            return;
        }

        Activity activity = mWindowAndroid.getActivity().get();
        if (activity == null) {
            callback.onCanceled();
            return;
        }

        if (!VoiceRecognitionUtil.isVoiceSearchPermittedByPolicy(
                mProfileSupplier.get(), /* strictPolicyCheck= */ true)) {
            callback.onCanceled();
            return;
        }

        ensureAudioPermissionGranted(
                callback,
                () -> launchRecognitionIntent(activity, source, callback, voicePlateIntent));
    }

    /**
     * Launches the Voice Plate intent if supplied, falling back to the system speech recognizer.
     *
     * @param activity The activity used to identify the calling package.
     * @param source The source of the voice search initiation, such as NTP or omnibox.
     * @param callback The callback to receive completion or cancellation events.
     * @param voicePlateIntent Optional intent delegating recognition to the Google app Voice Plate.
     */
    private void launchRecognitionIntent(
            Activity activity,
            @VoiceInteractionSource int source,
            RecognitionCallback callback,
            @Nullable Intent voicePlateIntent) {
        recordVoiceSearchStartEvent(source);

        if (voicePlateIntent != null
                && showSpeechRecognitionIntent(
                        voicePlateIntent,
                        source,
                        callback,
                        /* ignoreRecognizerConfidence= */ true)) {
            return;
        }

        launchSystemSpeechRecognitionIntent(activity, source, callback);
    }

    /**
     * Launches the system speech recognizer intent, notifying the callback if no recognizer is
     * available.
     *
     * @param activity The activity used to identify the calling package.
     * @param source The source of the voice search initiation, such as NTP or omnibox.
     * @param callback The callback to receive completion or cancellation events.
     */
    private void launchSystemSpeechRecognitionIntent(
            Activity activity, @VoiceInteractionSource int source, RecognitionCallback callback) {
        if (!showSpeechRecognitionIntent(
                createSystemSpeechRecognitionIntent(activity),
                source,
                callback,
                /* ignoreRecognizerConfidence= */ false)) {
            VoiceRecognitionUtil.isRecognitionIntentPresent(/* useCachedValue= */ false);
            recordVoiceSearchFailureEvent(source);
            WindowAndroid.showError(R.string.voice_search_error);
            callback.onAvailabilityImpacted();
        }
    }

    /**
     * Creates the intent invoking the system speech recognizer.
     *
     * @param activity The activity used to identify the calling package.
     */
    private static Intent createSystemSpeechRecognitionIntent(Activity activity) {
        Intent intent = new Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH);
        intent.putExtra(
                RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_WEB_SEARCH);
        intent.putExtra(
                RecognizerIntent.EXTRA_CALLING_PACKAGE,
                activity.getComponentName().flattenToString());
        intent.putExtra(RecognizerIntent.EXTRA_WEB_SEARCH_ONLY, /* value= */ true);
        return intent;
    }

    /**
     * Checks if the RECORD_AUDIO permission has been granted, and requests it if it hasn't.
     *
     * @param callback Callback to notify if audio recording permission is unavailable.
     * @param onPermissionGranted Action to execute when audio permission is granted.
     */
    private void ensureAudioPermissionGranted(
            RecognitionCallback callback, Runnable onPermissionGranted) {
        if (mWindowAndroid.hasPermission(Manifest.permission.RECORD_AUDIO)) {
            onPermissionGranted.run();
            return;
        }
        // If we don't have permission and also can't ask, then there's no more work left other
        // than telling the observer to update the mic state.
        if (!mWindowAndroid.canRequestPermission(Manifest.permission.RECORD_AUDIO)) {
            callback.onAvailabilityImpacted();
            return;
        }

        PermissionCallback permissionCallback =
                (permissions, grantResults) -> {
                    boolean granted =
                            grantResults.length == 1
                                    && grantResults[0] == PackageManager.PERMISSION_GRANTED;
                    if (granted) {
                        onPermissionGranted.run();
                    } else if (!mWindowAndroid.canRequestPermission(
                            Manifest.permission.RECORD_AUDIO)) {
                        callback.onAvailabilityImpacted();
                    } else {
                        callback.onCanceled();
                    }
                };
        mWindowAndroid.requestPermissions(
                new String[] {Manifest.permission.RECORD_AUDIO}, permissionCallback);
    }

    /**
     * Triggers the voice recognition intent.
     *
     * @param intent The speech recognition {@link Intent}.
     * @param source Where the request to launch this {@link Intent} originated, such as NTP or
     *     omnibox.
     * @param callback The callback to receive the results.
     * @param ignoreRecognizerConfidence Whether to ignore the confidence scores reported by the
     *     recognizer.
     * @return True if showing the {@link Intent} was successful.
     */
    private boolean showSpeechRecognitionIntent(
            Intent intent,
            @VoiceInteractionSource int source,
            RecognitionCallback callback,
            boolean ignoreRecognizerConfidence) {
        IntentCallback intentCallback =
                (resultCode, data) -> {
                    if (ignoreRecognizerConfidence
                            && VoicePlateIntegration.getInstance()
                                    .isServiceRefused(resultCode, data)) {
                        Activity activity = mWindowAndroid.getActivity().get();
                        if (activity == null) {
                            callback.onCanceled();
                            return;
                        }
                        launchSystemSpeechRecognitionIntent(activity, source, callback);
                        return;
                    }
                    if (resultCode == Activity.RESULT_CANCELED) {
                        recordVoiceSearchDismissedEvent(source);
                        callback.onCanceled();
                        return;
                    }
                    if (resultCode != Activity.RESULT_OK || data == null) {
                        recordVoiceSearchFailureEvent(source);
                        callback.onCanceled();
                        return;
                    }

                    boolean stopped =
                            ignoreRecognizerConfidence
                                    && VoicePlateIntegration.getInstance()
                                            .isVoiceSearchStopped(data);
                    List<VoiceResult> results =
                            convertBundleToVoiceResults(
                                    data.getExtras(),
                                    ignoreRecognizerConfidence
                                            ? (stopped ? MIN_CONFIDENCE : MAX_CONFIDENCE)
                                            : null);
                    if (results == null
                            || results.isEmpty()
                            || TextUtils.isEmpty(results.get(0).getMatch())) {
                        if (stopped) {
                            recordVoiceSearchDismissedEvent(source);
                        } else {
                            recordVoiceSearchResult(/* result= */ false);
                        }
                        callback.onCanceled();
                        return;
                    }

                    VoiceResult topResult = results.get(0);

                    recordVoiceSearchResult(/* result= */ true);
                    // Forced confidence is synthetic; only record what the recognizer reported.
                    if (!ignoreRecognizerConfidence) {
                        recordVoiceSearchConfidenceValue(topResult.getConfidence());
                    }

                    recordVoiceSearchWordCount(topResult.getMatch());
                    recordSuccessMetrics(source);
                    callback.onCompleted(results);
                };

        // Some OEM/third-party speech recognizers are not exported or require permissions Chrome
        // does not hold; treat launch failure as unavailable instead of crashing.
        try {
            boolean shown =
                    mWindowAndroid.showCancelableIntent(
                                    intent, intentCallback, R.string.voice_search_error)
                            >= 0;
            recordIntentLaunchResult(
                    shown ? IntentLaunchResult.SUCCESS : IntentLaunchResult.FAILED);
            return shown;
        } catch (SecurityException e) {
            recordIntentLaunchResult(IntentLaunchResult.SECURITY_EXCEPTION);
            return false;
        }
    }

    private static void recordIntentLaunchResult(@IntentLaunchResult int result) {
        RecordHistogram.recordEnumeratedHistogram(
                "Omnibox.VoiceSearch.IntentLaunchResult", result, IntentLaunchResult.NUM_ENTRIES);
    }

    /**
     * Converts the speech recognition result bundle to a list of results.
     *
     * @param extras The result extras returned by the recognizer.
     * @param forcedConfidence Optional synthetic confidence score to assign to every result. When
     *     non-null, {@link RecognizerIntent#EXTRA_CONFIDENCE_SCORES} is optional and ignored.
     * @return The results, or null if the bundle is missing or malformed.
     */
    @VisibleForTesting
    static @Nullable List<VoiceResult> convertBundleToVoiceResults(
            @Nullable Bundle extras, @Nullable Float forcedConfidence) {
        if (extras == null) return null;

        ArrayList<String> strings = extras.getStringArrayList(RecognizerIntent.EXTRA_RESULTS);
        if (strings == null) return null;

        List<VoiceResult> results = new ArrayList<>(strings.size());
        if (forcedConfidence != null) {
            for (String match : strings) {
                results.add(new VoiceResult(match, forcedConfidence));
            }
            return results;
        }

        float[] confidences = extras.getFloatArray(RecognizerIntent.EXTRA_CONFIDENCE_SCORES);
        if (confidences == null || strings.size() != confidences.length) return null;
        for (int i = 0; i < strings.size(); ++i) {
            results.add(new VoiceResult(strings.get(i), confidences[i]));
        }
        return results;
    }

    /** Start tracking query duration by capturing when it started. */
    private void startTrackingQueryDuration() {
        mQueryStartTimeMs = android.os.SystemClock.elapsedRealtime();
    }

    /** Record metrics that are only logged for successful intent responses. */
    @VisibleForTesting
    void recordSuccessMetrics(@VoiceInteractionSource int source) {
        // Defensive check to guard against onIntentResult being called more than once. This only
        // happens with assistant experiments. See crbug.com/40712241 for details.
        if (mQueryStartTimeMs == null) return;
        mQueryStartTimeMs = null;
        recordVoiceSearchFinishEvent(source);
    }

    /**
     * Records the source of a voice search initiation.
     *
     * @param source The source of the voice search, such as NTP or omnibox. Values taken from the
     *     enum VoiceInteractionEventSource in enums.xml.
     */
    @VisibleForTesting
    void recordVoiceSearchStartEvent(@VoiceInteractionSource int source) {
        RecordHistogram.recordEnumeratedHistogram(
                "VoiceInteraction.StartEventSource", source, VoiceInteractionSource.NUM_ENTRIES);
    }

    /**
     * Records the source of a successful voice search completion.
     *
     * @param source The source of the voice search, such as NTP or omnibox. Values taken from the
     *     enum VoiceInteractionEventSource in enums.xml.
     */
    @VisibleForTesting
    void recordVoiceSearchFinishEvent(@VoiceInteractionSource int source) {
        RecordHistogram.recordEnumeratedHistogram(
                "VoiceInteraction.FinishEventSource", source, VoiceInteractionSource.NUM_ENTRIES);
    }

    /**
     * Records the source of a dismissed voice search.
     *
     * @param source The source of the voice search, such as NTP or omnibox. Values taken from the
     *     enum VoiceInteractionEventSource in enums.xml.
     */
    @VisibleForTesting
    void recordVoiceSearchDismissedEvent(@VoiceInteractionSource int source) {
        RecordHistogram.recordEnumeratedHistogram(
                "VoiceInteraction.DismissedEventSource",
                source,
                VoiceInteractionSource.NUM_ENTRIES);
    }

    /**
     * Records the source of a failed voice search.
     *
     * @param source The source of the voice search, such as NTP or omnibox. Values taken from the
     *     enum VoiceInteractionEventSource in enums.xml.
     */
    @VisibleForTesting
    void recordVoiceSearchFailureEvent(@VoiceInteractionSource int source) {
        RecordHistogram.recordEnumeratedHistogram(
                "VoiceInteraction.FailureEventSource", source, VoiceInteractionSource.NUM_ENTRIES);
    }

    /**
     * Records the result of a voice search.
     *
     * @param result The result of a voice search, true if results were successfully returned.
     */
    @VisibleForTesting
    void recordVoiceSearchResult(boolean result) {
        RecordHistogram.recordBooleanHistogram("VoiceInteraction.VoiceSearchResult", result);
    }

    /**
     * Records the voice search confidence value as a percentage, instead of the 0.0 to 1.0 range we
     * receive.
     *
     * @param value The voice search confidence value we received from 0.0 to 1.0.
     */
    @VisibleForTesting
    void recordVoiceSearchConfidenceValue(float value) {
        int percentage = Math.round(value * 100f);
        RecordHistogram.recordPercentageHistogram(
                "VoiceInteraction.VoiceResultConfidenceValue", percentage);
    }

    /**
     * Records the number of whitespace-separated words in a completed voice search transcription.
     *
     * @param match The top transcription string returned by the recognizer.
     */
    @VisibleForTesting
    void recordVoiceSearchWordCount(String match) {
        String trimmed = match.trim();
        int wordCount = trimmed.isEmpty() ? 0 : trimmed.split("\\s+").length;
        RecordHistogram.recordCount100Histogram("Omnibox.VoiceSearch.WordCount", wordCount);
    }
}
