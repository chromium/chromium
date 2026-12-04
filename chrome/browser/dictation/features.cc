// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dictation/features.h"

#include <string>

#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace dictation {

BASE_FEATURE(kDictation, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<bool> kDictationEvalMode{&kDictation, "eval_mode",
                                                  false};

const base::FeatureParam<bool> kUseComponentExtension{
    &kDictation, "use_component_extension", true};

const base::FeatureParam<bool> kSendContextAsync{&kDictation,
                                                 "send_context_async", false};

const base::FeatureParam<bool> kShowPartials{&kDictation, "show_partials",
                                             false};

const base::FeatureParam<bool> kWebSpeechApiBackend{
    &kDictation, "web_speech_api_backend", false};

const base::FeatureParam<std::string> kSecondaryRoutingKey{
    &kDictation, "secondary_routing_key", ""};

const base::FeatureParam<base::TimeDelta> kAutoSessionEndDelay{
    &kDictation, "auto_session_end_delay", base::Milliseconds(300)};

const base::FeatureParam<std::string> kDictationConnectorTag{
    &kDictation, "connector_tag", ""};

const base::FeatureParam<std::string> kPopulateEditContextHosts{
    &kDictation, "populate_edit_context_hosts", "docs.google.com"};

BASE_FEATURE(kDictationPressAndHold, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<base::TimeDelta> kDictationPressAndHoldThreshold{
    &kDictationPressAndHold, "hold_threshold", base::Milliseconds(250)};

const base::FeatureParam<base::TimeDelta>
    kDictationSharedHotkeyPressAndHoldThreshold{&kDictationPressAndHold,
                                                "shared_hotkey_hold_threshold",
                                                base::Milliseconds(500)};

BASE_FEATURE(kDictationOnDeviceSetting, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace dictation
