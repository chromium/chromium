// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/simple_override_confirmation.h"

#include "base/check.h"
#include "base/feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "extensions/common/extension_features.h"

namespace extensions::simple_override_confirmation {

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterTimePref(kBeginConfirmationTimestampPref, base::Time());
}

void InitializeTimestamp(Profile& profile) {
  CHECK(!profile.IsOffTheRecord());
  PrefService* prefs = profile.GetPrefs();
  if (!base::FeatureList::IsEnabled(
          extensions_features::kSearchEngineUnconditionalDialog)) {
    // Clear the timestamp while disabled so a future re-enable starts a fresh
    // enforcement window and grandfathers extensions installed in the interim.
    prefs->ClearPref(kBeginConfirmationTimestampPref);
    return;
  }

  if (prefs->GetTime(kBeginConfirmationTimestampPref).is_null()) {
    prefs->SetTime(kBeginConfirmationTimestampPref, base::Time::Now());
  }
}

}  // namespace extensions::simple_override_confirmation
