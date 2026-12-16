// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/personal_context/core/personal_context_prefs.h"

#include <cstdint>

#include "base/time/time.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_registry.h"
#include "components/prefs/pref_registry_simple.h"

namespace personal_context::prefs {

void RegisterProfilePrefs(PrefRegistrySimple* registry) {
  // The notice prefs and the settings toggle belong to the signed-in account,
  // so they're cleared when the account signs out.
  constexpr uint32_t kClearOnSignout =
      user_prefs::PrefRegistrySyncable::CLEAR_ON_SIGNOUT;

  registry->RegisterBooleanPref(
      kPersonalContextAmbientAutofillNoticeShouldBeShown, true,
      kClearOnSignout);

  registry->RegisterIntegerPref(
      kPersonalContextAmbientAutofillNoticeImpressionCount, 0, kClearOnSignout);

  registry->RegisterTimePref(kAmbientAutofillNoticeAcknowledgedTimestamp,
                             base::Time(), kClearOnSignout);

  registry->RegisterBooleanPref(kPersonalContextInAutofillSettingsToggleStatus,
                                true, kClearOnSignout);

  registry->RegisterStringPref(kPersonalContextPrivateKey, std::string());

  registry->RegisterIntegerPref(kFindAndFillWithGeminiSettings, 0,
                                PrefRegistry::LOSSY_PREF);
}

}  // namespace personal_context::prefs
