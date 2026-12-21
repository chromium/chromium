// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_VOICE_FEATURES_H_
#define CHROME_BROWSER_VOICE_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace voice {

// Enables the unified Voice features settings subpage under AI innovations.
BASE_DECLARE_FEATURE(kVoiceFeaturesSettings);

// Allows voice feature hotkeys to be a single key pressed by itself.
BASE_DECLARE_FEATURE(kVoiceSingleKeyHotkeys);

// Finch-configurable time a modifier-only hotkey (e.g. Right Ctrl) must be
// held before press-and-hold starts, in Dictation and TTC alike. A press of
// another key (e.g. the C of Ctrl+C) before then cancels it.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kModifierKeyHoldThreshold);

}  // namespace voice

#endif  // CHROME_BROWSER_VOICE_FEATURES_H_
