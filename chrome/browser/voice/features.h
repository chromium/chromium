// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_VOICE_FEATURES_H_
#define CHROME_BROWSER_VOICE_FEATURES_H_

#include "base/feature_list.h"

namespace voice {

// Enables the unified Voice features settings subpage under AI innovations.
BASE_DECLARE_FEATURE(kVoiceFeaturesSettings);

// Allows voice feature hotkeys to be a single key pressed by itself.
BASE_DECLARE_FEATURE(kVoiceSingleKeyHotkeys);

}  // namespace voice

#endif  // CHROME_BROWSER_VOICE_FEATURES_H_
