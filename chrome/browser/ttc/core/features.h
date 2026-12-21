// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_FEATURES_H_
#define CHROME_BROWSER_TTC_CORE_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "components/ttc/features.h"  // IWYU pragma: export

namespace ttc {

// Finch-configurable inactivity timeout before closing the active listening
// session.
inline constexpr base::FeatureParam<base::TimeDelta> kSessionInactivityTimeout{
    &kTtc, "session_inactivity_timeout", base::Minutes(5)};

// Finch-configurable audio energy threshold [0.0, 1.0] to distinguish user
// speech from ambient silence.
inline constexpr base::FeatureParam<double>
    kSessionInactivityAudioEnergyThreshold{
        &kTtc, "session_inactivity_audio_energy_threshold", 0.05};

// Finch-configurable interval between periodic playback status reports during
// a model turn.
inline constexpr base::FeatureParam<base::TimeDelta>
    kPlaybackStatusReportInterval{&kTtc, "playback_status_report_interval",
                                  base::Milliseconds(200)};

// Enables the first run experience feature for TTC. While FRE is under
// development, this is used to hide the unfinished FRE. Once FRE is complete,
// this can be used to suppress the feature in tests.
BASE_DECLARE_FEATURE(kTtcFre);

// Enables chrome://ttc-internals, which records TTC sessions in memory
// (pipeline health, timeline, tool calls, problems and audio) for debugging.
BASE_DECLARE_FEATURE(kTtcDebugTools);

// Records the session's actor journal trace in memory so it can be downloaded
// from the UI after an issue manifests. Enabled by default on dogfood clients
// unless explicitly overridden.
BASE_DECLARE_FEATURE(kTtcInMemoryJournal);

// Enables Human-on-the-Loop (HOTL) local user confirmation before executing
// click tool actions.
BASE_DECLARE_FEATURE(kTtcHotlClickConfirmation);

// Finch-configurable timeout waiting for the user to respond to a HOTL
// confirmation prompt via voice or UI button click.
inline constexpr base::FeatureParam<base::TimeDelta> kHotlConfirmationTimeout{
    &kTtcHotlClickConfirmation, "confirmation_timeout", base::Seconds(10)};

// Finch-configurable maximum time to let already-queued model playback finish
// draining before flushing it and routing microphone audio to the HOTL speech
// recognizer.
inline constexpr base::FeatureParam<base::TimeDelta> kHotlPlaybackDrainTimeout{
    &kTtcHotlClickConfirmation, "playback_drain_timeout", base::Seconds(2)};

// Finch-configurable delay after queued playback drains or flushes before
// routing microphone frames to the HOTL speech recognizer, covering output
// latency and in-flight capture chunks.
inline constexpr base::FeatureParam<base::TimeDelta>
    kHotlPlaybackDrainTailGuard{&kTtcHotlClickConfirmation,
                                "playback_drain_tail_guard",
                                base::Milliseconds(250)};

// Finch-configurable delay after a finalized ambiguous confirmation utterance
// before aborting confirmation, allowing hesitation fillers and multi-segment
// corrections to finish before handing control back to the model.
inline constexpr base::FeatureParam<base::TimeDelta>
    kHotlAmbiguousSpeechDebounce{&kTtcHotlClickConfirmation,
                                 "ambiguous_speech_debounce", base::Seconds(1)};

// Warns the user with a toast when the system output is muted or very quiet,
// so that they know why they don't hear the model. Only ChromeOS reads the
// output volume so far; other platforms never warn.
BASE_DECLARE_FEATURE(kTtcSpeakerVolumeWarning);

// Output volume percent [0, 100] at or below which the volume counts as low.
// Values <= 0 disable the low-volume warning.
inline constexpr base::FeatureParam<int> kTtcSpeakerVolumeMinPercent{
    &kTtcSpeakerVolumeWarning, "min_volume_percent", 20};

// Extra percentage points above `min_volume_percent` that volume must exceed
// before the low-volume warning re-arms, suppressing jitter around the
// threshold. Negative values are clamped to 0.
inline constexpr base::FeatureParam<int>
    kTtcSpeakerVolumeResetHysteresisPercent{&kTtcSpeakerVolumeWarning,
                                            "reset_hysteresis_percent", 5};

// Enables a hold-to-speak shortcut during TTC sessions (see
// prefs::kTtcHoldToSpeakShortcut): holding it turns the microphone on, and
// releasing it turns the microphone off.
BASE_DECLARE_FEATURE(kTtcHoldToSpeak);

// Finch-configurable time the hold-to-speak shortcut must be held before the
// microphone turns on, so that brief or accidental presses are ignored.
// Desktop only: on Android the shortcut is push to talk, and turns the
// microphone on as soon as it is pressed.
inline constexpr base::FeatureParam<base::TimeDelta> kTtcHoldToSpeakThreshold{
    &kTtcHoldToSpeak, "hold_threshold", base::Milliseconds(250)};

// Validates model-supplied URLs in ToolController::OpenUrl to block data
// exfiltration and top-domain impersonation.
BASE_DECLARE_FEATURE(kTtcOpenUrlValidation);

// Enables the `get_screenshot` tool for TTC.
// TODO(b/592436054): Re-enable by default once follow-up work lands.
BASE_DECLARE_FEATURE(kTtcGetScreenshot);

// Ducks playing Chrome tab audio via MediaSession AudioFocusManager while the
// user or model is speaking on Desktop.
BASE_DECLARE_FEATURE(kTtcAudioDucking);

// Finch-configurable grace period to keep playing tab audio ducked after user
// speech ends so volume does not briefly pop back up while waiting for the
// model to respond. Non-positive values unduck immediately.
inline constexpr base::FeatureParam<base::TimeDelta>
    kTtcAudioDuckingUserSpeechUnduckDelay{
        &kTtcAudioDucking, "user_speech_unduck_delay", base::Seconds(1)};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_FEATURES_H_
