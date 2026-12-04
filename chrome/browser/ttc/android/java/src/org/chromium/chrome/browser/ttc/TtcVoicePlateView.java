// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.res.Resources;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.ImageButton;

import androidx.annotation.StringRes;
import androidx.core.content.ContextCompat;
import androidx.core.content.res.ResourcesCompat;
import androidx.core.view.ViewCompat;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ttc.TtcWaveformView.Mode;
import org.chromium.components.browser_ui.widget.floating_pill.FloatingPillView;

/**
 * The large-screen TTC voice plate: a floating pill with the session's waveform, a button to mute
 * the microphone, a debug-only button to save the session's trace, and a button to end the session.
 * It's a {@link FloatingPillView}, which its owner shows in the window's floating pill container on
 * the bottom edge of the toolbar, next to e.g. auto browse's "Take over task" button.
 */
@NullMarked
class TtcVoicePlateView {
    private final FloatingPillView mPill;
    private final TtcWaveformView mWaveform;
    private final ImageButton mPauseButton;
    private final ImageButton mSaveTraceButton;
    private final ImageButton mCloseButton;

    /** Inflates the voice plate, hidden and without a parent. */
    static TtcVoicePlateView create(Context context) {
        return new TtcVoicePlateView(
                (FloatingPillView)
                        LayoutInflater.from(context).inflate(R.layout.ttc_voice_plate, null));
    }

    private TtcVoicePlateView(FloatingPillView pill) {
        Resources res = pill.getResources();

        mPill = pill;
        mWaveform = mPill.findViewById(R.id.ttc_voice_plate_waveform);
        String title = res.getString(R.string.ttc_voice_plate_title);
        // Announced when the plate appears or goes away.
        ViewCompat.setAccessibilityPaneTitle(mPill, title);
        // Lets screen readers focus the waveform, which shows the status, and read the status,
        // which is announced as it changes, see setStatusText(). Only the waveform is a live
        // region, so changes to the pause button aren't announced as status changes.
        mWaveform.setContentDescription(title);
        ViewCompat.setScreenReaderFocusable(mWaveform, true);
        ViewCompat.setAccessibilityLiveRegion(
                mWaveform, ViewCompat.ACCESSIBILITY_LIVE_REGION_POLITE);

        mPauseButton = mPill.findViewById(R.id.ttc_voice_plate_pause_button);
        setMicMuted(false);

        // A debug-only button for developers and dogfooders to save the session's debug trace to a
        // file, before the close button as on desktop. Hidden until setOnSaveTraceClickListener()
        // gives it a listener.
        mSaveTraceButton =
                mPill.addButton(
                        assumeNonNull(
                                ContextCompat.getDrawable(
                                        pill.getContext(), R.drawable.ic_download)),
                        res.getString(R.string.ttc_voice_plate_save_trace),
                        v -> {});
        mSaveTraceButton.setVisibility(View.GONE);

        // Ends the session, as on desktop. Added last, so it's at the end of the pill. Its click
        // listener is set by setOnCloseClickListener().
        mCloseButton =
                mPill.addButton(
                        assumeNonNull(
                                ContextCompat.getDrawable(pill.getContext(), R.drawable.btn_close)),
                        res.getString(R.string.close),
                        v -> {});
    }

    /** Returns the plate's view, to add it to the window's floating pill container. */
    View getView() {
        return mPill;
    }

    void setVisible(boolean visible) {
        mPill.setVisibility(visible ? View.VISIBLE : View.GONE);
    }

    /** Sets whether the waveform shows bars that follow the microphone level, or resting dots. */
    void setWaveformMode(@Mode int mode) {
        mWaveform.setMode(mode);
    }

    /** Reports the microphone level, in [0, 1]. Ignored while the waveform is resting. */
    void setAudioLevel(float level) {
        mWaveform.setAudioLevel(level);
    }

    /**
     * Sets the session status (e.g. connecting or listening) read out by accessibility services,
     * which the plate otherwise only conveys visually.
     */
    void setStatusText(@StringRes int statusResId) {
        ViewCompat.setStateDescription(mWaveform, mWaveform.getResources().getString(statusResId));
    }

    /** Shows the mute button as an unmute button while the microphone is muted. */
    void setMicMuted(boolean muted) {
        mPauseButton.setImageResource(
                muted ? R.drawable.ic_mic_off_white_24dp : R.drawable.ic_mic_white_24dp);
        // Shows the error color while muted, see ttc_voice_plate_mute_background_color.
        mPauseButton.setActivated(muted);
        String description =
                mPauseButton
                        .getResources()
                        .getString(
                                muted
                                        ? R.string.ttc_voice_plate_unmute
                                        : R.string.ttc_voice_plate_mute);
        mPauseButton.setContentDescription(description);
        mPauseButton.setTooltipText(description);
    }

    /** Enables the pause button, or disables and dims it, e.g. until muting works. */
    void setPauseEnabled(boolean enabled) {
        mPauseButton.setEnabled(enabled);
        mPauseButton.setAlpha(
                enabled
                        ? 1f
                        : ResourcesCompat.getFloat(
                                mPauseButton.getResources(),
                                org.chromium.ui.R.dimen.default_disabled_alpha));
    }

    void setOnPauseClickListener(View.@Nullable OnClickListener listener) {
        mPauseButton.setOnClickListener(listener);
    }

    /** Shows the "Save trace" button with {@code listener}, or hides it if it's null. */
    void setOnSaveTraceClickListener(View.@Nullable OnClickListener listener) {
        mSaveTraceButton.setOnClickListener(listener);
        mSaveTraceButton.setVisibility(listener != null ? View.VISIBLE : View.GONE);
    }

    void setOnCloseClickListener(View.@Nullable OnClickListener listener) {
        mCloseButton.setOnClickListener(listener);
    }

    FloatingPillView getPillForTesting() {
        return mPill;
    }

    View getWaveformForTesting() {
        return mWaveform;
    }

    ImageButton getPauseButtonForTesting() {
        return mPauseButton;
    }

    ImageButton getSaveTraceButtonForTesting() {
        return mSaveTraceButton;
    }

    ImageButton getCloseButtonForTesting() {
        return mCloseButton;
    }
}
