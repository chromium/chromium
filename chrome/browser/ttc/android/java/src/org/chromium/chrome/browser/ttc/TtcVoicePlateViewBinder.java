// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ttc;

import static org.chromium.chrome.browser.ttc.TtcSessionProperties.AUDIO_LEVEL;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.CAPTIONS_ENABLED;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.MIC_MUTED;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.ON_CAPTIONS_CLICK_LISTENER;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.ON_CLICK_LISTENER;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.ON_PAUSE_CLICK_LISTENER;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.ON_PIN_TO_TOOLBAR_CLICK_LISTENER;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.ON_SAVE_TRACE_CLICK_LISTENER;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.ON_SETTINGS_CLICK_LISTENER;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.PAUSE_ENABLED;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.PINNED_TO_TOOLBAR;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.STATUS_TEXT_RES_ID;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.VISIBLE;
import static org.chromium.chrome.browser.ttc.TtcSessionProperties.WAVEFORM_MODE;

import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

/** Binds {@link TtcSessionProperties} to the large-screen {@link TtcVoicePlateView}. */
@NullMarked
class TtcVoicePlateViewBinder {
    static void bind(PropertyModel model, TtcVoicePlateView view, PropertyKey key) {
        if (key == VISIBLE) {
            view.setVisible(model.get(VISIBLE));
        } else if (key == STATUS_TEXT_RES_ID) {
            view.setStatusText(model.get(STATUS_TEXT_RES_ID));
        } else if (key == MIC_MUTED) {
            view.setMicMuted(model.get(MIC_MUTED));
        } else if (key == ON_CLICK_LISTENER) {
            view.setOnCloseClickListener(model.get(ON_CLICK_LISTENER));
        } else if (key == ON_PAUSE_CLICK_LISTENER) {
            view.setOnPauseClickListener(model.get(ON_PAUSE_CLICK_LISTENER));
        } else if (key == ON_PIN_TO_TOOLBAR_CLICK_LISTENER) {
            view.setOnPinToToolbarClickListener(model.get(ON_PIN_TO_TOOLBAR_CLICK_LISTENER));
        } else if (key == ON_SETTINGS_CLICK_LISTENER) {
            view.setOnSettingsClickListener(model.get(ON_SETTINGS_CLICK_LISTENER));
        } else if (key == CAPTIONS_ENABLED) {
            view.setCaptionsEnabled(model.get(CAPTIONS_ENABLED));
        } else if (key == ON_CAPTIONS_CLICK_LISTENER) {
            view.setOnCaptionsClickListener(model.get(ON_CAPTIONS_CLICK_LISTENER));
        } else if (key == PINNED_TO_TOOLBAR) {
            view.setPinnedToToolbar(model.get(PINNED_TO_TOOLBAR));
        } else if (key == ON_SAVE_TRACE_CLICK_LISTENER) {
            view.setOnSaveTraceClickListener(model.get(ON_SAVE_TRACE_CLICK_LISTENER));
        } else if (key == PAUSE_ENABLED) {
            view.setPauseEnabled(model.get(PAUSE_ENABLED));
        } else if (key == WAVEFORM_MODE) {
            view.setWaveformMode(model.get(WAVEFORM_MODE));
        } else if (key == AUDIO_LEVEL) {
            view.setAudioLevel(model.get(AUDIO_LEVEL));
        }
    }
}
