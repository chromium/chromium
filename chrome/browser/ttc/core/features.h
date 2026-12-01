// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_FEATURES_H_
#define CHROME_BROWSER_TTC_CORE_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "components/actor/core/actor_features.h"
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

enum class TtcPageContentMode {
  kDefault,
  kActionable,
};

// "default" here refers to APC default. Actionable is the Ttc's default fetch
// mode.
inline constexpr base::FeatureParam<TtcPageContentMode>::Option
    kTtcPageContentModeOptions[] = {
        {TtcPageContentMode::kDefault, "default"},
        {TtcPageContentMode::kActionable, "actionable"},
};

inline constexpr base::FeatureParam<TtcPageContentMode> kTtcPageContentMode{
    &kTtc, "apc_mode", TtcPageContentMode::kActionable,
    &kTtcPageContentModeOptions};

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
// click_element tool actions.
BASE_DECLARE_FEATURE(kTtcHotlClickConfirmation);

// Finch-configurable timeout waiting for the user to respond to a HOTL
// confirmation prompt via voice or UI button click.
inline constexpr base::FeatureParam<base::TimeDelta> kHotlConfirmationTimeout{
    &kTtcHotlClickConfirmation, "confirmation_timeout", base::Seconds(10)};

// The params of `actor::kActorGetPointerTool`. With that feature the model is
// offered a get_pointer tool that resolves where the user's pointer has been
// during their turn, so "what is this?" can be answered. The feature is the
// actor's because the actor's tool checks it too. Design: go/ttc-get-pointer.

// Thresholds for resolving where the user pointed; see PointerTracker::Config.
inline constexpr base::FeatureParam<double> kTtcGetPointerDwellRadiusDip{
    &actor::kActorGetPointerTool, "dwell_radius_dip", 12.0};
inline constexpr base::FeatureParam<base::TimeDelta>
    kTtcGetPointerMinDwellDuration{&actor::kActorGetPointerTool,
                                   "min_dwell_duration",
                                   base::Milliseconds(300)};
inline constexpr base::FeatureParam<base::TimeDelta>
    kTtcGetPointerPreTurnLookback{&actor::kActorGetPointerTool,
                                  "pre_turn_lookback", base::Seconds(1)};
inline constexpr base::FeatureParam<base::TimeDelta> kTtcGetPointerIdleLimit{
    &actor::kActorGetPointerTool, "idle_limit", base::Seconds(15)};
// The most locations get_pointer reports; more than one serves "compare this
// with that".
inline constexpr base::FeatureParam<int> kTtcGetPointerMaxResults{
    &actor::kActorGetPointerTool, "max_results", 1};
// Whether get_pointer reports the DOM node and document ids of the elements
// it describes. Off until the server maps them to the node ids that the model
// knows: until then the model would mistake a DOM node id for one of those
// and act on another element.
inline constexpr base::FeatureParam<bool> kTtcGetPointerIncludeNodeIdentity{
    &actor::kActorGetPointerTool, "include_node_identity", false};
// How long get_pointer waits for the page to be captured before it gives up.
inline constexpr base::FeatureParam<base::TimeDelta>
    kTtcGetPointerCaptureTimeout{&actor::kActorGetPointerTool,
                                 "capture_timeout", base::Seconds(3)};
// Whether get_pointer answers with the text the user has selected when they
// are not pointing at anything, e.g. on a tablet, where there is no pointer.
inline constexpr base::FeatureParam<bool> kTtcGetPointerUseSelection{
    &actor::kActorGetPointerTool, "use_selection", false};
// Whether get_pointer briefly marks, on the page, where it took the user to be
// pointing, so that they can see what the answer is about. Does nothing on
// Android yet.
inline constexpr base::FeatureParam<bool> kTtcGetPointerShowMark{
    &actor::kActorGetPointerTool, "show_mark", false};

// Warns the user with a toast when the system output is muted or very quiet,
// so that they know why they don't hear the model. Only ChromeOS reads the
// output volume so far; other platforms never warn.
BASE_DECLARE_FEATURE(kTtcSpeakerVolumeWarning);

// Output volume percent [0, 100] below which the volume counts as low. The low
// volume toast shows at most once per session, when the model speaks.
inline constexpr base::FeatureParam<int> kTtcSpeakerVolumeMinPercent{
    &kTtcSpeakerVolumeWarning, "min_volume_percent", 20};

// Enables a hold-to-speak shortcut during TTC sessions (see
// prefs::kTtcHoldToSpeakShortcut): holding it turns the microphone on, and
// releasing it turns the microphone off.
BASE_DECLARE_FEATURE(kTtcHoldToSpeak);

// Finch-configurable time the hold-to-speak shortcut must be held before the
// microphone turns on, so that brief or accidental presses are ignored.
inline constexpr base::FeatureParam<base::TimeDelta> kTtcHoldToSpeakThreshold{
    &kTtcHoldToSpeak, "hold_threshold", base::Milliseconds(250)};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_FEATURES_H_
