// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/simple_override_confirmation.h"

#include "base/check.h"
#include "base/feature_list.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/extensions/extensions_overrides/simple_overrides.h"
#include "chrome/common/extensions/manifest_handlers/settings_overrides_handler.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/manifest.h"

namespace extensions::simple_override_confirmation {

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterBooleanPref(kMarkedExistingSearchOverrideExtensions, false);
}

void MarkPreExistingExtensions(Profile& profile) {
  CHECK(!profile.IsOffTheRecord());
  PrefService* profile_prefs = profile.GetPrefs();
  if (!base::FeatureList::IsEnabled(
          extensions_features::kSearchEngineUnconditionalDialog)) {
    // Clear the completion flag while disabled so a future re-enable re-runs
    // the snapshot and exempts extensions installed in the interim.
    profile_prefs->ClearPref(kMarkedExistingSearchOverrideExtensions);
    return;
  }

  // Only snapshot pre-existing extensions once per profile.
  if (profile_prefs->GetBoolean(kMarkedExistingSearchOverrideExtensions)) {
    return;
  }

  // Defer the snapshot while extensions are disabled so an incomplete registry
  // does not mark the profile as migrated.
  if (!ExtensionRegistrar::Get(&profile)->extensions_enabled()) {
    return;
  }

  ExtensionRegistry* registry = ExtensionRegistry::Get(&profile);
  ExtensionPrefs* extension_prefs = ExtensionPrefs::Get(&profile);
  // Include disabled extensions so pre-existing overrides that are temporarily
  // turned off remain exempt if re-enabled later.
  for (const auto& extension : registry->GenerateInstalledExtensionsSet()) {
    if (Manifest::IsComponentLocation(extension->location())) {
      continue;
    }
    const SettingsOverrides* settings_overrides =
        SettingsOverrides::Get(extension.get());
    if (!settings_overrides || !settings_overrides->search_engine ||
        !settings_overrides->search_engine->is_default ||
        !simple_overrides::IsSimpleOverrideExtension(*extension)) {
      continue;
    }
    extension_prefs->UpdateExtensionPref(
        extension->id(), kExtensionSuppressSearchAck, base::Value(true));
  }

  profile_prefs->SetBoolean(kMarkedExistingSearchOverrideExtensions, true);
}

bool IsSearchAckSuppressed(Profile& profile, const ExtensionId& extension_id) {
  bool suppressed = false;
  return ExtensionPrefs::Get(profile.GetOriginalProfile())
             ->ReadPrefAsBoolean(extension_id, kExtensionSuppressSearchAck,
                                 &suppressed) &&
         suppressed;
}

}  // namespace extensions::simple_override_confirmation
