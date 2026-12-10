// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BROWSER_ACTUATOR_COLOCATION_COLOCATION_TIME_SOURCE_H_
#define COMPONENTS_BROWSER_ACTUATOR_COLOCATION_COLOCATION_TIME_SOURCE_H_

#include "base/time/time.h"

namespace base {
class Clock;
}  // namespace base

namespace network_time {
class NetworkTimeTracker;
}  // namespace network_time

namespace browser_actuator {

// Timestamp and clock source for a co-location proof; see
// colocation_proof_builder.h for the proof format.
struct ColocationProofTime {
  base::Time time;
  bool used_network_time = false;

  friend bool operator==(const ColocationProofTime&,
                         const ColocationProofTime&) = default;
};

// Returns the current network time (`used_network_time = true`) when `tracker`
// is non-null and has a valid sync (`NETWORK_TIME_AVAILABLE`), else
// `clock->Now()` (`used_network_time = false`). `clock` must not be null. Must
// be called on the sequence that owns `tracker`.
ColocationProofTime GetColocationProofTime(
    network_time::NetworkTimeTracker* tracker,
    const base::Clock* clock);

}  // namespace browser_actuator

#endif  // COMPONENTS_BROWSER_ACTUATOR_COLOCATION_COLOCATION_TIME_SOURCE_H_
