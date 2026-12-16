// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/search_engine_choice/choice_completion_metadata_store.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/json/values_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "base/version.h"
#include "base/version_info/version_info.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/regional_capabilities/program_settings.h"
#include "components/regional_capabilities/regional_capabilities_service.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_switches.h"
#include "components/search_engines/search_engines_pref_names.h"

namespace search_engines {

namespace {

// Per-program choice screen completion metadata stored as a dictionary mapping
// stringified `regional_capabilities::Program` values to dictionaries with
// `"timestamp"` (Windows-epoch seconds, as a string-encoded int64; see
// `base::Int64ToValue()`) and `"version"` (Chrome version string) entries.
constexpr char kDefaultSearchProviderChoiceScreenCompletionMetadata[] =
    "default_search_provider.choice_screen_completion_metadata";

// Serialization keys for `kDefaultSearchProviderChoiceScreenCompletionMetadata`
// entries.
constexpr char kCompletionTimestampKey[] = "timestamp";
constexpr char kCompletionVersionKey[] = "version";

// Returns a serialised program from the given `preference`, or `std::nullopt`
// if the preference is not a valid program.
std::optional<int> SerializedProgramFromPreference(
    const PrefService::Preference& preference) {
  if (preference.IsDefaultValue()) {
    // If the preference has no set value, we assume the choice was made before
    // we started persisting the program, and Waffle was the only supported
    // program at the time.
    return regional_capabilities::SerializeProgram(
        regional_capabilities::Program::kWaffle);
  }

  int serialized_program = preference.GetValue()->GetInt();
  if (regional_capabilities::IsValidSerializedProgram(serialized_program)) {
    return serialized_program;
  }

  return std::nullopt;
}

ChoiceCompletionMetadataOrError ValidateChoiceCompletionFields(
    std::optional<std::string_view> version_str,
    std::optional<int64_t> raw_timestamp,
    std::optional<int> serialized_program) {
  if (!version_str.has_value()) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kMissingVersion);
  }

  base::Version version(*version_str);
  if (!version.IsValid() ||
      version.components().size() !=
          version_info::GetVersion().components().size()) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kInvalidVersion);
  }

  if (!raw_timestamp.has_value()) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kMissingTimestamp);
  }

  base::Time timestamp =
      base::Time::FromDeltaSinceWindowsEpoch(base::Seconds(*raw_timestamp));
  if (timestamp.is_null()) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kNullTimestamp);
  }

  if (!serialized_program.has_value()) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kInvalidProgram);
  }

  return ChoiceCompletionMetadata{
      .timestamp = timestamp,
      .version = std::move(version),
      .serialized_program = *serialized_program,
  };
}

ChoiceCompletionMetadataOrError GetLegacyMetadataFromPrefs(
    const PrefService& prefs) {
  std::optional<std::string_view> version_str;
  if (prefs.HasPrefPath(
          prefs::kDefaultSearchProviderChoiceScreenCompletionVersion)) {
    version_str = prefs.GetString(
        prefs::kDefaultSearchProviderChoiceScreenCompletionVersion);
  }

  std::optional<int64_t> raw_timestamp;
  if (prefs.HasPrefPath(
          prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp)) {
    raw_timestamp = prefs.GetInt64(
        prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp);
  }

  if (!version_str.has_value() && !raw_timestamp.has_value()) {
    return base::unexpected(ChoiceCompletionMetadata::ParseError::kAbsent);
  }

  return ValidateChoiceCompletionFields(
      version_str, raw_timestamp,
      SerializedProgramFromPreference(CHECK_DEREF(prefs.FindPreference(
          prefs::kDefaultSearchProviderChoiceScreenCompletionProgram))));
}

base::DictValue ToMetadataDict(const ChoiceCompletionMetadata& metadata) {
  return base::DictValue()
      .Set(kCompletionTimestampKey,
           base::Int64ToValue(
               metadata.timestamp.ToDeltaSinceWindowsEpoch().InSeconds()))
      .Set(kCompletionVersionKey, metadata.version.GetString());
}

ChoiceCompletionMetadataOrError ParseChoiceCompletionEntry(
    std::string_view program_key,
    const base::Value& entry_value) {
  int serialized_program = 0;
  // Reject non-canonical keys (e.g. "+3", "03") that `base::StringToInt()`
  // accepts so keys match `base::NumberToString()` writes and cannot duplicate
  // a program.
  if (!base::StringToInt(program_key, &serialized_program) ||
      base::NumberToString(serialized_program) != program_key ||
      !regional_capabilities::IsValidSerializedProgram(serialized_program)) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kInvalidProgram);
  }

  const base::DictValue* entry_dict = entry_value.GetIfDict();
  if (!entry_dict) {
    // Non-dict entries map to `SearchEngineChoiceWipeReason::kInvalidMetadata`
    // via `kInvalidProgram`.
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kInvalidProgram);
  }

  return ValidateChoiceCompletionFields(
      entry_dict->FindStr(kCompletionVersionKey),
      base::ValueToInt64(entry_dict->Find(kCompletionTimestampKey)),
      serialized_program);
}

void SetLegacyMetadataInPrefs(PrefService& prefs,
                              const ChoiceCompletionMetadata& metadata) {
  prefs.SetInt64(prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
                 metadata.timestamp.ToDeltaSinceWindowsEpoch().InSeconds());
  prefs.SetString(prefs::kDefaultSearchProviderChoiceScreenCompletionVersion,
                  metadata.version.GetString());
  prefs.SetInteger(prefs::kDefaultSearchProviderChoiceScreenCompletionProgram,
                   metadata.serialized_program);
}
}  // namespace

ChoiceCompletionMetadata CreateChoiceCompletionMetadataWithProgram(
    int serialized_program) {
  return ChoiceCompletionMetadata{
      .timestamp = base::Time::Now(),
      .version = version_info::GetVersion(),
      .serialized_program = serialized_program,
  };
}

ChoiceCompletionMetadata CreateChoiceCompletionMetadataForCurrentState(
    regional_capabilities::RegionalCapabilitiesService&
        regional_capabilities_service) {
  return CreateChoiceCompletionMetadataWithProgram(
      regional_capabilities_service.GetSerializedActiveProgram());
}

ChoiceCompletionMetadataStore::ChoiceCompletionMetadataStore(PrefService& prefs)
    : prefs_(prefs) {}

ChoiceCompletionMetadataStore::~ChoiceCompletionMetadataStore() = default;

// static
void ChoiceCompletionMetadataStore::RegisterProfilePrefs(
    PrefRegistrySimple* registry) {
  // TODO(crbug.com/556263496): Restrict direct access to this pref.
  registry->RegisterInt64Pref(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp, 0);
  registry->RegisterStringPref(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion,
      std::string());
  registry->RegisterIntegerPref(
      prefs::kDefaultSearchProviderChoiceScreenCompletionProgram, 0);
  registry->RegisterDictionaryPref(
      kDefaultSearchProviderChoiceScreenCompletionMetadata);
}

ChoiceCompletionMetadataOrError
ChoiceCompletionMetadataStore::GetMetadataForProgram(
    int serialized_program) const {
  ChoiceCompletionMetadataSetOrError all_metadata = GetAllMetadata();
  if (!all_metadata.has_value()) {
    return base::unexpected(all_metadata.error());
  }
  ChoiceCompletionMetadataSet::iterator it =
      all_metadata->find(serialized_program);
  if (it == all_metadata->end()) {
    return base::unexpected(ChoiceCompletionMetadata::ParseError::kAbsent);
  }
  return std::move(*it);
}

ChoiceCompletionMetadataOrError
ChoiceCompletionMetadataStore::GetMetadataForActiveProgram(
    regional_capabilities::RegionalCapabilitiesService&
        regional_capabilities_service) const {
  return GetMetadataForProgram(
      regional_capabilities_service.GetSerializedActiveProgram());
}

ChoiceCompletionMetadataSetOrError
ChoiceCompletionMetadataStore::GetAllMetadata() const {
  if (base::FeatureList::IsEnabled(
          switches::kRememberChoiceCompletionsInOtherRegions)) {
    const base::DictValue& metadata_dict =
        prefs_->GetDict(kDefaultSearchProviderChoiceScreenCompletionMetadata);
    if (!metadata_dict.empty()) {
      std::vector<ChoiceCompletionMetadata> records;
      records.reserve(metadata_dict.size());
      for (const auto [program_key, entry_value] : metadata_dict) {
        ChoiceCompletionMetadataOrError entry =
            ParseChoiceCompletionEntry(program_key, entry_value);
        if (!entry.has_value()) {
          return base::unexpected(entry.error());
        }
        records.push_back(*std::move(entry));
      }
      return ChoiceCompletionMetadataSet(std::move(records));
    }
  }

  ChoiceCompletionMetadataOrError legacy = GetLegacyMetadataFromPrefs(*prefs_);
  if (!legacy.has_value()) {
    return base::unexpected(legacy.error());
  }
  ChoiceCompletionMetadataSet records;
  records.insert(*std::move(legacy));
  return records;
}

ChoiceCompletionMetadataOrError
ChoiceCompletionMetadataStore::GetLatestMetadata() const {
  ChoiceCompletionMetadataSetOrError all_metadata = GetAllMetadata();
  if (!all_metadata.has_value()) {
    return base::unexpected(all_metadata.error());
  }
  return std::move(*std::ranges::max_element(
      *all_metadata, /*comp=*/{}, &ChoiceCompletionMetadata::timestamp));
}

void ChoiceCompletionMetadataStore::SetMetadata(
    const ChoiceCompletionMetadata& metadata) {
  CHECK(regional_capabilities::IsValidSerializedProgram(
      metadata.serialized_program));

  if (base::FeatureList::IsEnabled(
          switches::kRememberChoiceCompletionsInOtherRegions)) {
    ScopedDictPrefUpdate update(
        *prefs_, kDefaultSearchProviderChoiceScreenCompletionMetadata);
    if (update->empty()) {
      // Lazily migrate a pre-flag completion into the dictionary before
      // overwriting the legacy flat prefs below (e.g. a user who completed
      // Waffle before the flag enabled and now completes Scone).
      if (ChoiceCompletionMetadataOrError legacy =
              GetLegacyMetadataFromPrefs(*prefs_);
          legacy.has_value()) {
        update->Set(base::NumberToString(legacy->serialized_program),
                    ToMetadataDict(*legacy));
      }
    }
    update->Set(base::NumberToString(metadata.serialized_program),
                ToMetadataDict(metadata));
  } else {
    prefs_->ClearPref(kDefaultSearchProviderChoiceScreenCompletionMetadata);
  }

  // Always keep legacy flat prefs updated with the latest completion so
  // rolling back the feature does not re-prompt users in that completion's
  // program.
  SetLegacyMetadataInPrefs(*prefs_, metadata);
}

void ChoiceCompletionMetadataStore::SetAllMetadata(
    const ChoiceCompletionMetadataSet& metadata_records) {
  if (metadata_records.empty()) {
    ClearAllMetadata();
    return;
  }

  for (const ChoiceCompletionMetadata& metadata : metadata_records) {
    CHECK(regional_capabilities::IsValidSerializedProgram(
        metadata.serialized_program));
  }

  if (base::FeatureList::IsEnabled(
          switches::kRememberChoiceCompletionsInOtherRegions)) {
    base::DictValue metadata_dict;
    for (const ChoiceCompletionMetadata& metadata : metadata_records) {
      metadata_dict.Set(base::NumberToString(metadata.serialized_program),
                        ToMetadataDict(metadata));
    }
    prefs_->SetDict(kDefaultSearchProviderChoiceScreenCompletionMetadata,
                    std::move(metadata_dict));
  } else {
    prefs_->ClearPref(kDefaultSearchProviderChoiceScreenCompletionMetadata);
  }

  // Always keep legacy flat prefs updated with the latest completion so
  // rolling back the feature does not re-prompt users in that completion's
  // program.
  SetLegacyMetadataInPrefs(
      *prefs_, *std::ranges::max_element(metadata_records, /*comp=*/{},
                                         &ChoiceCompletionMetadata::timestamp));
}

void ChoiceCompletionMetadataStore::ClearAllMetadata() {
  prefs_->ClearPref(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp);
  prefs_->ClearPref(prefs::kDefaultSearchProviderChoiceScreenCompletionVersion);
  prefs_->ClearPref(prefs::kDefaultSearchProviderChoiceScreenCompletionProgram);
  prefs_->ClearPref(kDefaultSearchProviderChoiceScreenCompletionMetadata);
}

std::optional<base::Time>
ChoiceCompletionMetadataStore::GetCompletionTimestamp() const {
  ChoiceCompletionMetadataOrError latest_metadata = GetLatestMetadata();
  if (!latest_metadata.has_value()) {
    return std::nullopt;
  }

  return latest_metadata->timestamp;
}

}  // namespace search_engines
