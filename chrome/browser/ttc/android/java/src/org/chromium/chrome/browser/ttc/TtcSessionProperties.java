// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import android.view.View;

import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableBooleanPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableFloatPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableIntPropertyKey;
import org.chromium.ui.modelutil.PropertyModel.WritableObjectPropertyKey;

/** Properties for the TTC session UI: the phone pill, or the voice plate on large screens. */
@NullMarked
class TtcSessionProperties {
    /** Whether the pill is shown. True whenever a session is in progress. */
    static final WritableBooleanPropertyKey VISIBLE = new WritableBooleanPropertyKey();

    /** String resource describing the session state (connecting, listening, error). */
    static final WritableIntPropertyKey STATUS_TEXT_RES_ID = new WritableIntPropertyKey();

    /** The user's microphone level in [0, 1], used to animate the microphone icon. */
    static final WritableFloatPropertyKey AUDIO_LEVEL = new WritableFloatPropertyKey();

    /**
     * Click listener that ends the session, set by the mediator: for tapping the pill, or the voice
     * plate's menu item.
     */
    static final WritableObjectPropertyKey<View.OnClickListener> ON_CLICK_LISTENER =
            new WritableObjectPropertyKey<>();

    /** Whether the session's microphone is muted. Only the voice plate shows it. */
    static final WritableBooleanPropertyKey MIC_MUTED = new WritableBooleanPropertyKey();

    /**
     * Click listener for the voice plate's pause button, set by the mediator. It mutes the
     * microphone, or unmutes it while muted.
     */
    static final WritableObjectPropertyKey<View.OnClickListener> ON_PAUSE_CLICK_LISTENER =
            new WritableObjectPropertyKey<>();

    /**
     * Whether the voice plate's pause button can be used: only while the session is live, since the
     * microphone can't be muted before.
     */
    static final WritableBooleanPropertyKey PAUSE_ENABLED = new WritableBooleanPropertyKey();

    /**
     * Click listener for the voice plate's debug-only "Save trace" button, which saves the
     * session's in-memory debug trace. Set by the mediator only while the trace can be saved; the
     * button is hidden while it's null.
     */
    static final WritableObjectPropertyKey<View.OnClickListener> ON_SAVE_TRACE_CLICK_LISTENER =
            new WritableObjectPropertyKey<>();

    /**
     * Click listener for the voice plate's "Pin to toolbar" menu item, set by the mediator. It
     * opens the toolbar shortcut settings, where TTC can be chosen as the shortcut.
     */
    static final WritableObjectPropertyKey<View.OnClickListener> ON_PIN_TO_TOOLBAR_CLICK_LISTENER =
            new WritableObjectPropertyKey<>();

    /**
     * Click listener for the voice plate's "Settings" menu item, set by the mediator. It opens the
     * TTC settings.
     */
    static final WritableObjectPropertyKey<View.OnClickListener> ON_SETTINGS_CLICK_LISTENER =
            new WritableObjectPropertyKey<>();

    /**
     * Whether TTC is pinned to the toolbar, i.e. chosen as the toolbar shortcut, which the voice
     * plate's menu item offers to change.
     */
    static final WritableBooleanPropertyKey PINNED_TO_TOOLBAR = new WritableBooleanPropertyKey();

    /**
     * The {@link TtcWaveformView.Mode} of the voice plate's waveform: bars following {@link
     * #AUDIO_LEVEL} while the session is listening, resting dots otherwise.
     */
    static final WritableIntPropertyKey WAVEFORM_MODE = new WritableIntPropertyKey();

    /**
     * Whether captions are turned on, which the TTC settings choose. The large-screen captions show
     * the transcripts while the session UI shows.
     */
    static final WritableBooleanPropertyKey CAPTIONS_ENABLED = new WritableBooleanPropertyKey();

    /**
     * Click listener for the voice plate's "Captions" menu item, set by the mediator. It turns
     * captions on, or off while on.
     */
    static final WritableObjectPropertyKey<View.OnClickListener> ON_CAPTIONS_CLICK_LISTENER =
            new WritableObjectPropertyKey<>();

    /** What the user said in the current exchange, or empty. */
    static final WritableObjectPropertyKey<String> USER_TRANSCRIPT =
            new WritableObjectPropertyKey<>();

    /** The model's reply in the current exchange so far, or empty. */
    static final WritableObjectPropertyKey<String> MODEL_TRANSCRIPT =
            new WritableObjectPropertyKey<>();

    static final PropertyKey[] ALL_KEYS = {
        VISIBLE,
        STATUS_TEXT_RES_ID,
        AUDIO_LEVEL,
        ON_CLICK_LISTENER,
        MIC_MUTED,
        ON_PAUSE_CLICK_LISTENER,
        PAUSE_ENABLED,
        ON_SAVE_TRACE_CLICK_LISTENER,
        ON_PIN_TO_TOOLBAR_CLICK_LISTENER,
        PINNED_TO_TOOLBAR,
        ON_SETTINGS_CLICK_LISTENER,
        WAVEFORM_MODE,
        CAPTIONS_ENABLED,
        ON_CAPTIONS_CLICK_LISTENER,
        USER_TRANSCRIPT,
        MODEL_TRANSCRIPT
    };
}
