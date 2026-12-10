// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DICTATION_FEATURES_H_
#define CHROME_BROWSER_DICTATION_FEATURES_H_

#include <string>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace dictation {

// Enables the dictation feature.
BASE_DECLARE_FEATURE(kDictation);

// Runs dictation streams in "eval mode" which can be used to record inputs
// usable for an eval.
extern const base::FeatureParam<bool> kDictationEvalMode;

// If true, installs the component extension for dictation. Can be set to false
// which prevents installation of the component extension and relies on the user
// or test installing a regular extension to handle communication via the
// dictationPrivate API. This is used in tests and for local development of the
// extension. When another enabled extension has dictationPrivate API access,
// dictation events are routed to it instead of the component extension
// regardless of this param.
extern const base::FeatureParam<bool> kUseComponentExtension;

// If true, the dictation context is provided asynchronously after the stream is
// started. If false dictation context blocks stream creation and context is
// provided in the StartStream message.
extern const base::FeatureParam<bool> kSendContextAsync;

// If true, partial transcription text will be included in the composition as it
// comes in rather than only updating the composition for final text.
extern const base::FeatureParam<bool> kShowPartials;

// If true, uses the Web Speech API backend instead of the cloud backend.
// TODO(crbug.com/565835493): Subsumed by `kDictationOnDeviceSetting` /
// `prefs::kVoiceTypingOnDeviceEnabled`; clean up this feature param.
extern const base::FeatureParam<bool> kWebSpeechApiBackend;

// If non-empty, instructs the component extension to route the transcription
// request to the given experimental config.
extern const base::FeatureParam<std::string> kSecondaryRoutingKey;

// The delay before ending a session after a stream ends.
extern const base::FeatureParam<base::TimeDelta> kAutoSessionEndDelay;

// Omaha release cohort tag for the connector component extension (e.g.,
// "canary"). If non-empty, this tag is passed to the component updater
// so Omaha can serve pre-release or canary extension cohorts.
extern const base::FeatureParam<std::string> kDictationConnectorTag;

// Comma-separated list of hosts (a host also matches its subdomains) whose
// editors are asked to populate their EditContext when dictation starts, by
// sending them one-time IME input. See DictationAgent.PopulateEditContext.
extern const base::FeatureParam<std::string> kPopulateEditContextHosts;

// Enables press-and-hold (push-to-talk) hotkey support for Dictation.
BASE_DECLARE_FEATURE(kDictationPressAndHold);

// Minimum hold duration before a dedicated press-and-hold hotkey press
// transitions to press-and-hold (push-to-talk) mode.
extern const base::FeatureParam<base::TimeDelta>
    kDictationPressAndHoldThreshold;

// Minimum hold duration before a shared hotkey (when toggle and press-and-hold
// are configured to the same shortcut) transitions from tap-to-toggle mode to
// press-and-hold (push-to-talk) mode.
extern const base::FeatureParam<base::TimeDelta>
    kDictationSharedHotkeyPressAndHoldThreshold;

// Enables the "Use on-device model" setting toggle in
// chrome://settings/ai/dictation.
BASE_DECLARE_FEATURE(kDictationOnDeviceSetting);

}  // namespace dictation

#endif  // CHROME_BROWSER_DICTATION_FEATURES_H_
