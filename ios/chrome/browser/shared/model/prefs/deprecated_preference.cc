// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/shared/model/prefs/deprecated_preference.h"

#include "base/check_deref.h"
#include "base/files/file_path.h"
#include "base/i18n/language_tag.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"

namespace {

// Registers `deprecated_pref` into `registry`.
void RegisterDeprecatedPreference(PrefRegistrySimple* registry,
                                  const DeprecatedPreference& deprecated_pref) {
  switch (deprecated_pref.kind) {
    case PreferenceKind::kBoolean:
      registry->RegisterBooleanPref(deprecated_pref.name, false);
      break;
    case PreferenceKind::kInteger:
      registry->RegisterIntegerPref(deprecated_pref.name, 0);
      break;
    case PreferenceKind::kDouble:
      registry->RegisterDoublePref(deprecated_pref.name, 0.0);
      break;
    case PreferenceKind::kString:
      registry->RegisterStringPref(deprecated_pref.name, {});
      break;
    case PreferenceKind::kFilePath:
      registry->RegisterFilePathPref(deprecated_pref.name, {});
      break;
    case PreferenceKind::kLanguageTag:
      registry->RegisterLanguageTagPref(deprecated_pref.name,
                                        base::i18n::GetKnownLanguageTag("und"));
      break;
    case PreferenceKind::kList:
      registry->RegisterListPref(deprecated_pref.name, {});
      break;
    case PreferenceKind::kDict:
      registry->RegisterDictionaryPref(deprecated_pref.name, {});
      break;
    case PreferenceKind::kInt64:
      registry->RegisterInt64Pref(deprecated_pref.name, 0);
      break;
    case PreferenceKind::kUint64:
      registry->RegisterUint64Pref(deprecated_pref.name, 0);
      break;
    case PreferenceKind::kTime:
      registry->RegisterTimePref(deprecated_pref.name, {});
      break;
    case PreferenceKind::kTimeDelta:
      registry->RegisterTimeDeltaPref(deprecated_pref.name, {});
      break;
  }
}

void MigrateAndClearDeprecatedPreference(
    PrefService* service,
    const DeprecatedPreference& deprecated_pref) {
  // If the preference has been renamed (i.e. if `rename_to` is not empty),
  // then migrate the value iff the new name still has the default value and
  // the old name has a non-default value.
  if (!deprecated_pref.rename_to.empty()) {
    const PrefService::Preference& new_pref =
        CHECK_DEREF(service->FindPreference(deprecated_pref.rename_to));
    const PrefService::Preference& old_pref =
        CHECK_DEREF(service->FindPreference(deprecated_pref.name));

    if (new_pref.IsDefaultValue() && !old_pref.IsDefaultValue()) {
      switch (deprecated_pref.kind) {
        case PreferenceKind::kBoolean:
          service->SetBoolean(deprecated_pref.rename_to,
                              service->GetBoolean(deprecated_pref.name));
          break;
        case PreferenceKind::kInteger:
          service->SetInteger(deprecated_pref.rename_to,
                              service->GetInteger(deprecated_pref.name));
          break;
        case PreferenceKind::kDouble:
          service->SetDouble(deprecated_pref.rename_to,
                             service->GetDouble(deprecated_pref.name));
          break;
        case PreferenceKind::kString:
          service->SetString(deprecated_pref.rename_to,
                             service->GetString(deprecated_pref.name));
          break;
        case PreferenceKind::kFilePath:
          service->SetFilePath(deprecated_pref.rename_to,
                               service->GetFilePath(deprecated_pref.name));
          break;
        case PreferenceKind::kLanguageTag:
          service->SetLanguageTag(
              deprecated_pref.rename_to,
              service->GetLanguageTag(deprecated_pref.name));
          break;
        case PreferenceKind::kList:
          service->SetList(deprecated_pref.rename_to,
                           service->GetList(deprecated_pref.name).Clone());
          break;
        case PreferenceKind::kDict:
          service->SetDict(deprecated_pref.rename_to,
                           service->GetDict(deprecated_pref.name).Clone());
          break;
        case PreferenceKind::kInt64:
          service->SetInt64(deprecated_pref.rename_to,
                            service->GetInt64(deprecated_pref.name));
          break;
        case PreferenceKind::kUint64:
          service->SetUint64(deprecated_pref.rename_to,
                             service->GetUint64(deprecated_pref.name));
          break;
        case PreferenceKind::kTime:
          service->SetTime(deprecated_pref.rename_to,
                           service->GetTime(deprecated_pref.name));
          break;
        case PreferenceKind::kTimeDelta:
          service->SetTimeDelta(deprecated_pref.rename_to,
                                service->GetTimeDelta(deprecated_pref.name));
          break;
      }
    }
  }

  service->ClearPref(deprecated_pref.name);
}

}  // anonymous namespace

// static
void RegisterDeprecatedPreferences(
    PrefRegistrySimple* registry,
    base::span<const DeprecatedPreference> deprecated_prefs) {
  for (const auto& deprecated_pref : deprecated_prefs) {
    RegisterDeprecatedPreference(registry, deprecated_pref);
  }
}

// static
void MigrateAndClearDeprecatedPreferences(
    PrefService* service,
    base::span<const DeprecatedPreference> deprecated_prefs) {
  // This function is not allowed to block.
  base::ScopedDisallowBlocking disallow_blocking;

  for (const auto& deprecated_pref : deprecated_prefs) {
    MigrateAndClearDeprecatedPreference(service, deprecated_pref);
  }
}
