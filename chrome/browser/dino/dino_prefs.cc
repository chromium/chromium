// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/dino/dino_prefs.h"

#include "base/time/time.h"
#include "components/pref_registry/pref_registry_syncable.h"

namespace dino {

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterIntegerPref(prefs::kDinoBookmarkPromptMaxTimesShownCounter,
                                0);
  registry->RegisterBooleanPref(prefs::kDinoGameBookmarkedFromIph, false);
  registry->RegisterTimePref(prefs::kDinoGameBookmarkSaveTimestamp,
                             base::Time());
  registry->RegisterBooleanPref(prefs::kDinoGameBookmarkRetained28dLogged,
                                false);
}

}  // namespace dino
