// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/launchpad/prefs.h"

#include "base/time/time.h"
#include "components/prefs/pref_registry_simple.h"

namespace launchpad::prefs {

void RegisterProfilePrefs(PrefRegistrySimple* registry) {
  registry->RegisterTimePref(kLaunchpadLastBackgroundGenerationTime,
                             base::Time());
}

}  // namespace launchpad::prefs
