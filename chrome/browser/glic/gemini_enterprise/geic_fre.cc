// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/gemini_enterprise/geic_fre.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/types/pass_key.h"
#include "base/values.h"
#include "chrome/browser/glic/gemini_enterprise/geic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_switches.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"

namespace geic {

namespace {

using prefs::GeicFreStatus;

// Key of the status in each `kGeicCompletedFre` entry. Persisted; must not
// change.
constexpr char kStatusKey[] = "status";

// Returns the `kGeicCompletedFre` key for `profile`'s GE instance (see
// `glic::GlicProviderSpec::GetGuestUrlKey()`), shared by all GE accounts in the
// profile. Returns `std::nullopt` if `features::kGeicFre` is disabled.
std::optional<std::string> GetFrePrefKey(Profile* profile) {
  if (!profile || !base::FeatureList::IsEnabled(features::kGeicFre)) {
    return std::nullopt;
  }
  return glic::GetGlicProviderSpec(profile).GetGuestUrlKey();
}

// Returns the status persisted for `key`, ignoring `--geic-always-skip-fre`.
// Fails closed: returns `kNotStarted` if the entry is missing or invalid.
GeicFreStatus GetStoredFreStatus(Profile* profile, std::string_view key) {
  const base::DictValue* entry =
      profile->GetPrefs()->GetDict(prefs::kGeicCompletedFre).FindDict(key);
  const std::optional<int> raw =
      entry ? entry->FindInt(kStatusKey) : std::nullopt;
  if (!raw || *raw < std::to_underlying(GeicFreStatus::kMinValue) ||
      *raw > std::to_underlying(GeicFreStatus::kMaxValue)) {
    return GeicFreStatus::kNotStarted;
  }
  return static_cast<GeicFreStatus>(*raw);
}

// Returns the FRE status for the GE instance with `key`. See `GetFreStatus()`.
GeicFreStatus GetFreStatusForKey(Profile* profile, std::string_view key) {
  // GEiC counterpart of `--glic-always-skip-fre`. Applied at read time so that
  // nothing is persisted.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          ::switches::kGeicAlwaysSkipFre)) {
    return GeicFreStatus::kCompleted;
  }
  return GetStoredFreStatus(profile, key);
}

}  // namespace

std::optional<GeicFreStatus> GetFreStatus(Profile* profile) {
  const std::optional<std::string> key = GetFrePrefKey(profile);
  if (!key) {
    return std::nullopt;
  }
  return GetFreStatusForKey(profile, *key);
}

std::optional<GeicFreStatus> GetFreStatusForGuestUrlKey(
    base::PassKey<glic::GlicProviderLatchFactory>,
    Profile* profile,
    std::string_view guest_url_key) {
  if (!profile || !base::FeatureList::IsEnabled(features::kGeicFre)) {
    return std::nullopt;
  }
  return GetFreStatusForKey(profile, guest_url_key);
}

void CompleteFre(Profile* profile) {
  const std::optional<std::string> key = GetFrePrefKey(profile);
  if (!key) {
    return;
  }
  if (GetStoredFreStatus(profile, *key) == GeicFreStatus::kCompleted) {
    return;
  }
  ScopedDictPrefUpdate update(profile->GetPrefs(), prefs::kGeicCompletedFre);
  update->Set(*key,
              base::DictValue().Set(
                  kStatusKey, std::to_underlying(GeicFreStatus::kCompleted)));
}

void ResetFre(Profile* profile) {
  const std::optional<std::string> key = GetFrePrefKey(profile);
  if (!key ||
      !profile->GetPrefs()->GetDict(prefs::kGeicCompletedFre).contains(*key)) {
    return;
  }
  ScopedDictPrefUpdate update(profile->GetPrefs(), prefs::kGeicCompletedFre);
  update->Remove(*key);
}

}  // namespace geic
