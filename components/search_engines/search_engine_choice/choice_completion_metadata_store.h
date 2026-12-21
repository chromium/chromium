// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_ENGINES_SEARCH_ENGINE_CHOICE_CHOICE_COMPLETION_METADATA_STORE_H_
#define COMPONENTS_SEARCH_ENGINES_SEARCH_ENGINE_CHOICE_CHOICE_COMPLETION_METADATA_STORE_H_

#include <optional>

#include "base/containers/flat_set.h"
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

  struct CompareByProgram;

  base::Time timestamp;
  base::Version version;
  int serialized_program;
  // Timestamps when the one-time post-choice reminder and the latest recurring
  // reminder were shown, or `std::nullopt` if not yet shown. Must be non-null
  // when set. Persisted only in the per-program dictionary pref when
  // `kRememberChoiceCompletionsInOtherRegions` is enabled (`SetMetadata()`
  // replaces the whole entry, so re-recording a choice resets both).
  std::optional<base::Time> one_time_reminder_timestamp;
  std::optional<base::Time> last_recurring_reminder_timestamp;
};

// Orders `ChoiceCompletionMetadata` by `serialized_program` numeric value (for
// set uniqueness and lookup rather than a semantic order), also accepting a
// bare `serialized_program` for transparent lookup.
struct ChoiceCompletionMetadata::CompareByProgram {
  using is_transparent = void;

  bool operator()(const ChoiceCompletionMetadata& lhs,
                  const ChoiceCompletionMetadata& rhs) const {
    return lhs.serialized_program < rhs.serialized_program;
  }
  bool operator()(const ChoiceCompletionMetadata& lhs, int rhs_program) const {
    return lhs.serialized_program < rhs_program;
  }
  bool operator()(int lhs_program, const ChoiceCompletionMetadata& rhs) const {
    return lhs_program < rhs.serialized_program;
  }
};

// Completion records ordered by `serialized_program`, with at most one record
// per program (`insert()` and construction keep the existing/first record when
// programs match). Supports transparent lookup by `serialized_program`.
using ChoiceCompletionMetadataSet =
    base::flat_set<ChoiceCompletionMetadata,
                   ChoiceCompletionMetadata::CompareByProgram>;
using ChoiceCompletionMetadataOrError =
    base::expected<ChoiceCompletionMetadata,
                   ChoiceCompletionMetadata::ParseError>;
using ChoiceCompletionMetadataSetOrError =
    base::expected<ChoiceCompletionMetadataSet,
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

  // Looks up `serialized_program` in `GetAllMetadata()`, returning
  // `ParseError::kAbsent` if no record exists for `serialized_program`, or
  // `GetAllMetadata()`'s `ParseError` if any persisted record is malformed.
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
  // record is malformed. When `kRememberChoiceCompletionsInOtherRegions` is
  // enabled and the dictionary pref is non-empty, reads only from the
  // dictionary pref; otherwise reads legacy flat prefs.
  ChoiceCompletionMetadataSetOrError GetAllMetadata() const;

  // Returns the valid persisted completion record with the latest `timestamp`,
  // `ParseError::kAbsent` if none exist, or the first `ParseError` if any
  // record is malformed.
  ChoiceCompletionMetadataOrError GetLatestMetadata() const;

  // Persists `metadata` to prefs. When
  // `kRememberChoiceCompletionsInOtherRegions` is enabled, creates or replaces
  // that program's entry in the dictionary pref (lazily migrating any valid
  // legacy flat-pref record when the dictionary is empty) while keeping legacy
  // flat prefs updated with `metadata`; otherwise clears the dictionary pref
  // and writes only legacy flat prefs (dropping optional reminder timestamps).
  // `metadata.serialized_program` must be a valid program.
  void SetMetadata(const ChoiceCompletionMetadata& metadata);

  // Replaces all persisted completion records with `metadata_records`, or
  // clears them if `metadata_records` is empty. When
  // `kRememberChoiceCompletionsInOtherRegions` is enabled, replaces the
  // dictionary pref with `metadata_records` and writes the latest record to
  // legacy flat prefs; otherwise clears the dictionary pref and persists only
  // the latest record to legacy flat prefs (dropping optional reminder
  // timestamps). Every record's `serialized_program` must be a valid program.
  void SetAllMetadata(const ChoiceCompletionMetadataSet& metadata_records);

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
