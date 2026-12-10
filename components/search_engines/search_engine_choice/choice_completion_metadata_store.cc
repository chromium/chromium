// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search_engines/search_engine_choice/choice_completion_metadata_store.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/version.h"
#include "base/version_info/version_info.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/regional_capabilities/program_settings.h"
#include "components/regional_capabilities/regional_capabilities_service.h"
#include "components/search_engines/search_engines_pref_names.h"

namespace search_engines {

namespace {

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

ChoiceCompletionMetadataOrError GetMetadataFromPrefs(const PrefService& prefs) {
  if (!prefs.HasPrefPath(
          prefs::kDefaultSearchProviderChoiceScreenCompletionVersion)) {
    return base::unexpected(
        prefs.HasPrefPath(
            prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp)
            ? ChoiceCompletionMetadata::ParseError::kMissingVersion
            : ChoiceCompletionMetadata::ParseError::kAbsent);
  }

  base::Version version(prefs.GetString(
      prefs::kDefaultSearchProviderChoiceScreenCompletionVersion));
  if (!version.IsValid() ||
      version.components().size() !=
          version_info::GetVersion().components().size()) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kInvalidVersion);
  }

  if (!prefs.HasPrefPath(
          prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp)) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kMissingTimestamp);
  }

  base::Time timestamp =
      base::Time::FromDeltaSinceWindowsEpoch(base::Seconds(prefs.GetInt64(
          prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp)));

  if (timestamp.is_null()) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kNullTimestamp);
  }

  std::optional<int> serialized_choice_program =
      SerializedProgramFromPreference(CHECK_DEREF(prefs.FindPreference(
          prefs::kDefaultSearchProviderChoiceScreenCompletionProgram)));
  if (!serialized_choice_program.has_value()) {
    return base::unexpected(
        ChoiceCompletionMetadata::ParseError::kInvalidProgram);
  }

  return ChoiceCompletionMetadata{
      .timestamp = timestamp,
      .version = std::move(version),
      .serialized_program = *serialized_choice_program,
  };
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
}

ChoiceCompletionMetadataOrError ChoiceCompletionMetadataStore::GetMetadata()
    const {
  return GetMetadataFromPrefs(*prefs_);
}

base::expected<std::vector<ChoiceCompletionMetadata>,
               ChoiceCompletionMetadata::ParseError>
ChoiceCompletionMetadataStore::GetAllMetadata() const {
  ChoiceCompletionMetadataOrError metadata = GetMetadataFromPrefs(*prefs_);
  if (!metadata.has_value()) {
    if (metadata.error() == ChoiceCompletionMetadata::ParseError::kAbsent) {
      return std::vector<ChoiceCompletionMetadata>{};
    }
    return base::unexpected(metadata.error());
  }
  return std::vector<ChoiceCompletionMetadata>{*std::move(metadata)};
}

void ChoiceCompletionMetadataStore::SetMetadata(
    const ChoiceCompletionMetadata& metadata) {
  prefs_->SetInt64(prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp,
                   metadata.timestamp.ToDeltaSinceWindowsEpoch().InSeconds());
  prefs_->SetString(prefs::kDefaultSearchProviderChoiceScreenCompletionVersion,
                    metadata.version.GetString());
  prefs_->SetInteger(prefs::kDefaultSearchProviderChoiceScreenCompletionProgram,
                     metadata.serialized_program);
}

void ChoiceCompletionMetadataStore::SetAllMetadata(
    base::span<const ChoiceCompletionMetadata> metadata_records) {
  if (metadata_records.empty()) {
    ClearAllMetadata();
    return;
  }

  SetMetadata(*std::ranges::max_element(metadata_records, /*comp=*/{},
                                        &ChoiceCompletionMetadata::timestamp));
}

void ChoiceCompletionMetadataStore::ClearAllMetadata() {
  prefs_->ClearPref(
      prefs::kDefaultSearchProviderChoiceScreenCompletionTimestamp);
  prefs_->ClearPref(prefs::kDefaultSearchProviderChoiceScreenCompletionVersion);
  prefs_->ClearPref(prefs::kDefaultSearchProviderChoiceScreenCompletionProgram);
}

std::optional<base::Time>
ChoiceCompletionMetadataStore::GetCompletionTimestamp() const {
  ChoiceCompletionMetadataOrError metadata = GetMetadata();
  if (!metadata.has_value()) {
    return std::nullopt;
  }

  return metadata->timestamp;
}

}  // namespace search_engines
