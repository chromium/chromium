// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_METRICS_BIRTH_YEAR_OFFSET_STATE_H_
#define COMPONENTS_METRICS_BIRTH_YEAR_OFFSET_STATE_H_

#include "base/memory/raw_ref.h"

class PrefRegistrySimple;
class PrefService;

namespace metrics {

// Manages the Local State pref `prefs::kMetricsUserDemographicsBirthYearOffset`
// alongside the UMA client ID lifecycle in `MetricsStateManager`.
//
// When `enabled` is false, mutating methods are no-ops and the pref remains at
// `kUnsetValue` so any unexpected reader fails closed.
class BirthYearOffsetState final {
 public:
  // Default value for the offset pref when no offset has been generated yet.
  // Must remain outside `[-kRange, kRange]`.
  static constexpr int kUnsetValue = 100;

  // Sentinel value persisted when the offset cannot be safely determined for
  // the current client ID (for example, after external client ID recovery or a
  // cloned-install reset before an offset was persisted). Distinct from
  // `kUnsetValue` so older Chrome milestones also fail closed on downgrade
  // without rolling a new offset, and large enough that
  // `year - (birth_year + offset)` stays below the minimum eligible age (21)
  // even for bogus historical birth years while staying well clear of 32-bit
  // integer overflow.
  static constexpr int kUnavailableValue = 10000;

  // Inclusive +/- range in years for randomly choosing the birth-year noise
  // offset.
  static constexpr int kRange = 2;

  // `local_state` must be non-null and must outlive `this`.
  BirthYearOffsetState(PrefService* local_state, bool enabled);

  BirthYearOffsetState(const BirthYearOffsetState&) = delete;
  BirthYearOffsetState& operator=(const BirthYearOffsetState&) = delete;

  ~BirthYearOffsetState();

  // Registers local state prefs used by this class.
  static void RegisterPrefs(PrefRegistrySimple* registry);

  // Ensures the offset pref is populated when demographics are not suppressed.
  // Leaves both already-persisted offsets and `kUnavailableValue` untouched.
  // Returns true if a new offset was written.
  bool EnsureOffset();

  // Persists `kUnavailableValue` after recovering a client ID from an external
  // backup that does not carry the Local State offset. Returns true if the pref
  // was written.
  bool OnClientIdBackupRecovered();

  // Updates the offset pref after minting a new client ID. When
  // `clear_suppression` is true (for a brand-new, unlinked client ID), clears
  // any persisted `kUnavailableValue` sentinel before ensuring an offset is
  // set. Returns true if a new offset was written.
  bool OnNewClientIdCreated(bool clear_suppression);

  // Handles a cloned-install reset. Preserves any already-persisted offset so
  // the new linked client ID uses the same noise offset; if
  // `had_prior_client_id` is true and no offset was persisted before cloning,
  // persists `kUnavailableValue` so the clone cannot roll a second offset that
  // differs from the original install.
  void OnMetricsIdsReset(bool had_prior_client_id);

 private:
  const raw_ref<PrefService> local_state_;
  const bool enabled_;
};

}  // namespace metrics

#endif  // COMPONENTS_METRICS_BIRTH_YEAR_OFFSET_STATE_H_
