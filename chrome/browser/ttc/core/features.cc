// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/features.h"

namespace ttc {

BASE_FEATURE(kTtcFre, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTtcDebugTools, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTtcInMemoryJournal, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTtcHotlClickConfirmation, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTtcSpeakerVolumeWarning, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kTtcHoldToSpeak, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTtcOpenUrlValidation, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kTtcGetScreenshot, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTtcAudioDucking, base::FEATURE_ENABLED_BY_DEFAULT);

}  // namespace ttc
