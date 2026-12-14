// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_METRICS_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_METRICS_H_

#include <MacTypes.h>

#include "base/metrics/histogram_functions.h"

namespace browser_actuator {

// Outcome of building `ProfileRegistryService` for a regular profile when
// `kBrowserActuatorProfileRegistry` is enabled.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ProfileRegistryServiceCreationResult)
enum class ProfileRegistryServiceCreationResult {
  kCreated = 0,
  kNonDefaultUserDataDir = 1,
  kMissingKeychainEntitlement = 2,
  kMissingDependencies = 3,
  kMaxValue = kMissingDependencies,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/browser_actuator/enums.xml:BrowserActuatorProfileRegistryServiceCreationResult)

// Why `ProfileRegistryService` or the startup sweep deleted a profile's
// Keychain registry item.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ProfileRegistryDeleteReason)
enum class ProfileRegistryDeleteReason {
  kSignOut = 0,
  // DEPRECATED: kAccountSwitched = 1,
  kLocalDeviceInfoCleared = 2,
  kProfileDeleted = 3,
  kForcedEphemeral = 4,
  kSweepOrphan = 5,
  kSweepSignedOut = 6,
  kSweepEphemeral = 7,
  kSweepEntryMismatch = 8,
  kMaxValue = kSweepEntryMismatch,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/browser_actuator/enums.xml:BrowserActuatorProfileRegistryDeleteReason)

inline void RecordProfileRegistryServiceCreationResult(
    ProfileRegistryServiceCreationResult result) {
  base::UmaHistogramEnumeration(
      "Browser.Actuator.ProfileRegistry.ServiceCreationResult", result);
}

inline void RecordProfileRegistryKeychainWriteStatus(OSStatus status) {
  base::UmaHistogramSparse(
      "Browser.Actuator.ProfileRegistry.Keychain.WriteStatus", status);
}

inline void RecordProfileRegistryKeychainDeleteStatus(OSStatus status) {
  base::UmaHistogramSparse(
      "Browser.Actuator.ProfileRegistry.Keychain.DeleteStatus", status);
}

inline void RecordProfileRegistryKeychainReadAllStatus(OSStatus status) {
  base::UmaHistogramSparse(
      "Browser.Actuator.ProfileRegistry.Keychain.ReadAllStatus", status);
}

inline void RecordProfileRegistryDeleteReason(
    ProfileRegistryDeleteReason reason) {
  base::UmaHistogramEnumeration("Browser.Actuator.ProfileRegistry.DeleteReason",
                                reason);
}

inline void RecordProfileRegistrySweepRemovedCount(int count) {
  base::UmaHistogramCounts100(
      "Browser.Actuator.ProfileRegistry.Sweep.RemovedCount", count);
}

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_METRICS_H_
