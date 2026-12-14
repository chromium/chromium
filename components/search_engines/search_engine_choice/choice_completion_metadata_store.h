// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_ENGINES_SEARCH_ENGINE_CHOICE_CHOICE_COMPLETION_METADATA_STORE_H_
#define COMPONENTS_SEARCH_ENGINES_SEARCH_ENGINE_CHOICE_CHOICE_COMPLETION_METADATA_STORE_H_

#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/version.h"

class PrefRegistrySimple;
class PrefService;

namespace regional_capabilities {
class RegionalCapabilitiesService;
}  // namespace regional_capabilities

namespace search_engines {

struct ChoiceCompletionMetadata {
  enum class ParseError {
    kAbsent,
    kMissingVersion,
    kInvalidVersion,
    kMissingTimestamp,
    kNullTimestamp,
    kInvalidProgram,
  };

  base::Time timestamp;
  base::Version version;
  int serialized_program;
};

using ChoiceCompletionMetadataOrError =
    base::expected<ChoiceCompletionMetadata,
                   ChoiceCompletionMetadata::ParseError>;
using ChoiceCompletionMetadataListOrError =
    base::expected<std::vector<ChoiceCompletionMetadata>,
                   ChoiceCompletionMetadata::ParseError>;

// Creates a `ChoiceCompletionMetadata` with the specified program and current
// timestamp and version.
ChoiceCompletionMetadata CreateChoiceCompletionMetadataWithProgram(
    int serialized_program);

// Creates a `ChoiceCompletionMetadata` for the current state by getting the
// active program from `regional_capabilities_service`.
ChoiceCompletionMetadata CreateChoiceCompletionMetadataForCurrentState(
    regional_capabilities::RegionalCapabilitiesService&
        regional_capabilities_service);

// Manages reading and writing search engine choice completion metadata stored
// in profile prefs.
//
// Only one completion record is persisted for now.
// TODO(crbug.com/593409565): Persist one record per choice program.
//
// This class is a stateless wrapper around a non-owning `PrefService`
// reference and is safe to instantiate ad hoc alongside the instance owned by
// `SearchEngineChoiceService`. It must not cache pref values: other instances
// (e.g. in `WipeSearchEngineChoicePrefs()`) can write the same prefs at any
// time.
class ChoiceCompletionMetadataStore {
 public:
  // `prefs` must outlive this object.
  explicit ChoiceCompletionMetadataStore(PrefService& prefs);

  ChoiceCompletionMetadataStore(const ChoiceCompletionMetadataStore&) = delete;
  ChoiceCompletionMetadataStore& operator=(
      const ChoiceCompletionMetadataStore&) = delete;

  ~ChoiceCompletionMetadataStore();

  // Registers the profile preferences managed by this store.
  static void RegisterProfilePrefs(PrefRegistrySimple* registry);

  // Returns the `ChoiceCompletionMetadata` persisted for `serialized_program`,
  // `ParseError::kAbsent` if no record exists for `serialized_program`, or
  // another `ParseError` if persisted choice metadata is malformed.
  ChoiceCompletionMetadataOrError GetMetadataForProgram(
      int serialized_program) const;

  // Returns the `ChoiceCompletionMetadata` persisted for the active program
  // from `regional_capabilities_service`, `ParseError::kAbsent` if no record
  // exists for that program, or another `ParseError` if persisted choice
  // metadata is malformed.
  ChoiceCompletionMetadataOrError GetMetadataForActiveProgram(
      regional_capabilities::RegionalCapabilitiesService&
          regional_capabilities_service) const;

  // Returns all valid persisted completion records (guaranteed non-empty),
  // `ParseError::kAbsent` if none exist, or the first `ParseError` if any
  // record is malformed.
  ChoiceCompletionMetadataListOrError GetAllMetadata() const;

  // Returns the valid persisted completion record with the latest `timestamp`,
  // `ParseError::kAbsent` if none exist, or the first `ParseError` if any
  // record is malformed.
  ChoiceCompletionMetadataOrError GetLatestMetadata() const;

  // Persists `metadata`, overwriting any existing completion record.
  void SetMetadata(const ChoiceCompletionMetadata& metadata);

  // Replaces all persisted completion records with `metadata_records`, or
  // clears them if `metadata_records` is empty. Only the record with the latest
  // `timestamp` is kept for now.
  void SetAllMetadata(
      base::span<const ChoiceCompletionMetadata> metadata_records);

  // Clears all persisted completion records.
  void ClearAllMetadata();

  // Returns the latest search engine choice screen completion timestamp across
  // persisted regional programs, or `std::nullopt` if there is no completion or
  // any persisted completion is malformed.
  std::optional<base::Time> GetCompletionTimestamp() const;

 private:
  const raw_ref<PrefService> prefs_;
};

}  // namespace search_engines

#endif  // COMPONENTS_SEARCH_ENGINES_SEARCH_ENGINE_CHOICE_CHOICE_COMPLETION_METADATA_STORE_H_
