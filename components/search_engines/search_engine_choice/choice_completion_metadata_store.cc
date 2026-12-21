// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/search_engine_choice/choice_completion_metadata_store.h"

#include <algorithm>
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
// `"version"` (Chrome version), `"timestamp"`, and optional
// `"one_time_reminder_timestamp"` and `"last_recurring_reminder_timestamp"`.
// All dictionary timestamps use `base::TimeToValue()` (Windows-epoch
// microseconds), unlike the legacy flat pref which stores seconds.
constexpr char kDefaultSearchProviderChoiceScreenCompletionMetadata[] =
    "default_search_provider.choice_screen_completion_metadata";

// Serialization keys for `kDefaultSearchProviderChoiceScreenCompletionMetadata`
// entries.
constexpr char kCompletionTimestampKey[] = "timestamp";
constexpr char kCompletionVersionKey[] = "version";
constexpr char kOneTimeReminderTimestampKey[] = "one_time_reminder_timestamp";
constexpr char kLastRecurringReminderTimestampKey[] =
    "last_recurring_reminder_timestamp";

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

// Validates parsed completion fields and constructs a
// `ChoiceCompletionMetadata`. Missing, malformed, or null optional reminder
// timestamps degrade to `std::nullopt` so they never fail validation or trip
// the write-side non-null `CHECK`s.
ChoiceCompletionMetadataOrError ValidateChoiceCompletionFields(
    std::optional<std::string_view> version_str,
    std::optional<base::Time> timestamp,
    std::optional<int> serialized_program,
    std::optional<base::Time> one_time_reminder_timestamp = std::nullopt,
    std::optional<base::Time> last_recurring_reminder_timestamp =
        std::nullopt) {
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

  if (!timestamp.has_value()) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kMissingTimestamp);
  }

  if (timestamp->is_null()) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kNullTimestamp);
  }

  if (!serialized_program.has_value()) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kInvalidProgram);
  }

  if (one_time_reminder_timestamp.has_value() &&
      one_time_reminder_timestamp->is_null()) {
    one_time_reminder_timestamp.reset();
  }
  if (last_recurring_reminder_timestamp.has_value() &&
      last_recurring_reminder_timestamp->is_null()) {
    last_recurring_reminder_timestamp.reset();
  }

  return ChoiceCompletionMetadata{
      .timestamp = *timestamp,
      .version = std::move(version),
      .serialized_program = *serialized_program,
      .one_time_reminder_timestamp = one_time_reminder_timestamp,
      .last_recurring_reminder_timestamp = last_recurring_reminder_timestamp,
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

  std::optional<base::Time> timestamp;
  if (prefs.HasPrefPath(
          prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp)) {
    timestamp =
        base::Time::FromDeltaSinceWindowsEpoch(base::Seconds(prefs.GetInt64(
            prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp)));
  }

  if (!version_str.has_value() && !timestamp.has_value()) {
    return base::unexpected(ChoiceCompletionMetadata::ParseError::kAbsent);
  }

  return ValidateChoiceCompletionFields(
      version_str, timestamp,
      SerializedProgramFromPreference(CHECK_DEREF(prefs.FindPreference(
          prefs::kDefaultSearchProviderChoiceScreenCompletionProgram))));
}

base::DictValue ToMetadataDict(const ChoiceCompletionMetadata& metadata) {
  base::DictValue dict =
      base::DictValue()
          .Set(kCompletionTimestampKey, base::TimeToValue(metadata.timestamp))
          .Set(kCompletionVersionKey, metadata.version.GetString());
  if (metadata.one_time_reminder_timestamp.has_value()) {
    CHECK(!metadata.one_time_reminder_timestamp->is_null());
    dict.Set(kOneTimeReminderTimestampKey,
             base::TimeToValue(*metadata.one_time_reminder_timestamp));
  }
  if (metadata.last_recurring_reminder_timestamp.has_value()) {
    CHECK(!metadata.last_recurring_reminder_timestamp->is_null());
    dict.Set(kLastRecurringReminderTimestampKey,
             base::TimeToValue(*metadata.last_recurring_reminder_timestamp));
  }
  return dict;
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

  // Malformed, null, or missing optional reminder timestamps degrade silently
  // to `std::nullopt` inside `ValidateChoiceCompletionFields()` so they never
  // fail store validation or wipe completion.
  return ValidateChoiceCompletionFields(
      entry_dict->FindStr(kCompletionVersionKey),
      base::ValueToTime(entry_dict->Find(kCompletionTimestampKey)),
      serialized_program,
      base::ValueToTime(entry_dict->Find(kOneTimeReminderTimestampKey)),
      base::ValueToTime(entry_dict->Find(kLastRecurringReminderTimestampKey)));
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

  // Always keep legacy flat prefs updated with `metadata` so rolling back
  // the feature does not re-prompt users in that completion's program.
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
