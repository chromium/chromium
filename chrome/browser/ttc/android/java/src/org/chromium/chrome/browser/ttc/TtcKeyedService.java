// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;

/**
 * Java-side representation of the C++ ttc::TtcKeyedService. Lets Android UI start and end a TTC
 * session for a profile, and observe the session's state as the native side reports it. Obtain an
 * instance via {@link TtcKeyedServiceFactory#getForProfile}.
 */
@JNINamespace("ttc")
@NullMarked
public class TtcKeyedService {
    /** Observer for session-level events. All callbacks run on the UI thread. */
    public interface Observer {
        /** The service's {@link ServiceState} changed, e.g. a session started or ended. */
        default void onServiceStateChanged(@ServiceState int state) {}

        /**
         * The active session's {@link SessionLifecycle} changed, e.g. it went live once the backend
         * connected.
         */
        default void onSessionLifecycleChanged(@SessionLifecycle int lifecycle) {}

        /** The user's microphone input level changed. {@code level} is in [0, 1]. */
        default void onAudioLevelChanged(float level) {}

        /**
         * The session hit an error. {@code errorCode} is a {@code ttc::ErrorCode} value; the
         * session is ended by the native side shortly after.
         */
        default void onError(int errorCode) {}

        /**
         * The transcripts of the current exchange changed. Each is the full text so far of the
         * user's turn and of the model's reply; either may be empty.
         */
        default void onTranscriptionsUpdated(String userTranscript, String modelTranscript) {}

        /** The session's microphone was muted or unmuted. */
        default void onMicMutedChanged(boolean muted) {}

        /** The party currently speaking in the session changed. */
        default void onSpeakerChanged(@Speaker int speaker) {}

        /** Which windows show the session UI changed, see {@link #shouldShowSessionUi}. */
        default void onSessionUiWindowChanged() {}

        /**
         * The service shut down, because its profile is being destroyed. No session can run against
         * it any longer. An observer must let go of the service and of whatever else it holds of
         * the profile, e.g. objects that observe the profile's prefs.
         */
        default void onServiceShutdown() {}
    }

    private long mNativePtr;
    private final ObserverList<Observer> mObservers = new ObserverList<>();
    private final TtcSessionWindowTracker mWindowTracker =
            new TtcSessionWindowTracker(this::endSession, this::notifySessionUiWindowChanged);
    // The window whose tab the active session acts on, i.e. the last one the user was in. Weak
    // because it may be destroyed before native reports another.
    private WeakReference<@Nullable WindowAndroid> mVoiceFocusedWindow = new WeakReference<>(null);

    @CalledByNative
    @VisibleForTesting
    static TtcKeyedService create(long nativePtr) {
        return new TtcKeyedService(nativePtr);
    }

    private TtcKeyedService(long nativePtr) {
        mNativePtr = nativePtr;
    }

    /** Returns whether TTC can be used with this profile. */
    public boolean isEnabled() {
        ThreadUtils.assertOnUiThread();
        if (mNativePtr == 0) return false;
        return TtcKeyedServiceJni.get().isEnabled(mNativePtr);
    }

    /** Returns whether a session is currently in progress. */
    public boolean isSessionActive() {
        ThreadUtils.assertOnUiThread();
        if (mNativePtr == 0) return false;
        return TtcKeyedServiceJni.get().isSessionActive(mNativePtr);
    }

    /**
     * Returns the active session's {@link SessionLifecycle}, or {@link SessionLifecycle#FINISHED}
     * if no session is active.
     */
    public @SessionLifecycle int getSessionLifecycle() {
        ThreadUtils.assertOnUiThread();
        if (mNativePtr == 0) return SessionLifecycle.FINISHED;
        return TtcKeyedServiceJni.get().getSessionLifecycle(mNativePtr);
    }

    /**
     * Starts a session. No-op if the service is disabled or this profile already has an active
     * session. Ends another profile's session first, since only one runs at a time. The caller is
     * responsible for making sure the RECORD_AUDIO permission has been granted.
     */
    public void startSession() {
        ThreadUtils.assertOnUiThread();
        if (mNativePtr == 0) return;
        TtcKeyedServiceJni.get().startSession(mNativePtr);
    }

    /** Ends the active session, if any. */
    public void endSession() {
        ThreadUtils.assertOnUiThread();
        if (mNativePtr == 0) return;
        TtcKeyedServiceJni.get().endSession(mNativePtr);
    }

    /**
     * Mutes or unmutes the microphone of the active session. While muted, no audio is captured or
     * sent to the model. No-op unless the session is live; it goes live unmuted. Observers are told
     * of the change by {@link Observer#onMicMutedChanged}.
     */
    public void setMicMuted(boolean muted) {
        ThreadUtils.assertOnUiThread();
        if (mNativePtr == 0) return;
        TtcKeyedServiceJni.get().setMicMuted(mNativePtr, muted);
    }

    /** Returns whether the active session's microphone is muted. */
    public boolean isMicMuted() {
        ThreadUtils.assertOnUiThread();
        if (mNativePtr == 0) return false;
        return TtcKeyedServiceJni.get().isMicMuted(mNativePtr);
    }

    /**
     * Returns the party currently speaking in the active session, or {@link Speaker#IDLE} if no
     * session is active.
     */
    public @Speaker int getSpeaker() {
        ThreadUtils.assertOnUiThread();
        if (mNativePtr == 0) return Speaker.IDLE;
        return TtcKeyedServiceJni.get().getSpeaker(mNativePtr);
    }

    /**
     * Returns whether the active session records an in-memory debug trace that can be saved, see
     * {@link #saveDebugTrace()}.
     */
    public boolean canSaveDebugTrace() {
        ThreadUtils.assertOnUiThread();
        if (mNativePtr == 0) return false;
        return TtcKeyedServiceJni.get().canSaveDebugTrace(mNativePtr);
    }

    /**
     * Asks the user for a file and saves the active session's in-memory debug trace to it. No-op if
     * it can't be saved.
     */
    public void saveDebugTrace() {
        ThreadUtils.assertOnUiThread();
        if (mNativePtr == 0) return;
        TtcKeyedServiceJni.get().saveDebugTrace(mNativePtr);
    }

    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    /**
     * Returns the tracker for the windows that are visible and hosting this profile's session UI.
     * The session ends once none are left.
     */
    TtcSessionWindowTracker getWindowTracker() {
        return mWindowTracker;
    }

    @CalledByNative
    @VisibleForTesting
    void clearNativePtr() {
        mNativePtr = 0;
        mWindowTracker.destroy();
        // An observer may remove itself here, which ObserverList allows while it is iterated.
        for (Observer observer : mObservers) {
            observer.onServiceShutdown();
        }
    }

    /**
     * Whether {@code window} shows the active session's UI. Only the window the session acts on
     * does, as on desktop. While that window isn't known or isn't hosting a visible session UI,
     * e.g. it stopped or switched to incognito, every window does, so the UI is never hidden.
     */
    public boolean shouldShowSessionUi(WindowAndroid window) {
        WindowAndroid voiceFocusedWindow = mVoiceFocusedWindow.get();
        return voiceFocusedWindow == null
                || voiceFocusedWindow == window
                || !mWindowTracker.isVisibleWindow(voiceFocusedWindow);
    }

    /**
     * @param voiceFocusedWindow The window the session acts on when it becomes active, so that
     *     observers know it from the start. Null if it isn't known yet.
     */
    @CalledByNative
    @VisibleForTesting
    void onServiceStateChanged(
            @ServiceState int state,
            @JniType("ui::WindowAndroid*") @Nullable WindowAndroid voiceFocusedWindow) {
        mVoiceFocusedWindow = new WeakReference<>(voiceFocusedWindow);
        for (Observer observer : mObservers) {
            observer.onServiceStateChanged(state);
        }
    }

    @CalledByNative
    private void onSessionLifecycleChanged(@SessionLifecycle int lifecycle) {
        for (Observer observer : mObservers) {
            observer.onSessionLifecycleChanged(lifecycle);
        }
    }

    @CalledByNative
    private void onAudioLevelChanged(float level) {
        for (Observer observer : mObservers) {
            observer.onAudioLevelChanged(level);
        }
    }

    @CalledByNative
    private void onError(int errorCode) {
        for (Observer observer : mObservers) {
            observer.onError(errorCode);
        }
    }

    @CalledByNative
    private void onTranscriptionsUpdated(
            @JniType("std::string") String userTranscript,
            @JniType("std::string") String modelTranscript) {
        for (Observer observer : mObservers) {
            observer.onTranscriptionsUpdated(userTranscript, modelTranscript);
        }
    }

    @CalledByNative
    private void onMicMutedChanged(boolean muted) {
        for (Observer observer : mObservers) {
            observer.onMicMutedChanged(muted);
        }
    }

    @CalledByNative
    private void onSpeakerChanged(@Speaker int speaker) {
        for (Observer observer : mObservers) {
            observer.onSpeakerChanged(speaker);
        }
    }

    /** The active session moved to {@code window}, e.g. because the user focused it. */
    @CalledByNative
    @VisibleForTesting
    void onVoiceFocusedWindowChanged(@JniType("ui::WindowAndroid*") WindowAndroid window) {
        if (window == mVoiceFocusedWindow.get()) return;
        mVoiceFocusedWindow = new WeakReference<>(window);
        notifySessionUiWindowChanged();
    }

    private void notifySessionUiWindowChanged() {
        for (Observer observer : mObservers) {
            observer.onSessionUiWindowChanged();
        }
    }

    @NativeMethods
    interface Natives {
        boolean isEnabled(long nativeTtcKeyedServiceAndroid);

        boolean isSessionActive(long nativeTtcKeyedServiceAndroid);

        int getSessionLifecycle(long nativeTtcKeyedServiceAndroid);

        void startSession(long nativeTtcKeyedServiceAndroid);

        void endSession(long nativeTtcKeyedServiceAndroid);

        boolean setMicMuted(long nativeTtcKeyedServiceAndroid, boolean muted);

        boolean isMicMuted(long nativeTtcKeyedServiceAndroid);

        int getSpeaker(long nativeTtcKeyedServiceAndroid);

        boolean canSaveDebugTrace(long nativeTtcKeyedServiceAndroid);

        void saveDebugTrace(long nativeTtcKeyedServiceAndroid);
    }
}
