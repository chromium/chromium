// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_prefs.h"

#import "components/optimization_guide/core/feature_registry/feature_registration.h"
#import "components/prefs/pref_service.h"

namespace contextual_cueing {

bool ChromeSuggestionsAllowedByPolicy(const PrefService* prefs) {
  return prefs->GetInteger(
             optimization_guide::prefs::kChromeSuggestionsSettings) !=
         static_cast<int>(optimization_guide::prefs::
                              ChromeSuggestionsSettingsPolicyState::kDisabled);
}

}  // namespace contextual_cueing
