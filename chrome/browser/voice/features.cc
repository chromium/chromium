// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/voice/features.h"

namespace voice {

BASE_FEATURE(kVoiceFeaturesSettings, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kVoiceSingleKeyHotkeys, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kModifierKeyHoldThreshold,
                   &kVoiceSingleKeyHotkeys,
                   base::Milliseconds(250));

}  // namespace voice
