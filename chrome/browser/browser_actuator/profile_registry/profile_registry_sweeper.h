// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_SWEEPER_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_SWEEPER_H_

#include "base/functional/callback_forward.h"
#include "base/time/time.h"

class ProfileAttributesStorage;

namespace base {
class FilePath;
}  // namespace base

namespace browser_actuator {

// The shortest time `MaybeSweepProfileRegistryOnStartup()` waits before it
// sweeps.
inline constexpr base::TimeDelta kProfileRegistryStartupSweepDelay =
    base::Minutes(2);

// Deletes this Chrome install's stale profile registry items from the
// Keychain, no sooner than `kProfileRegistryStartupSweepDelay` after the
// call. An item is stale if it parses as a `ChromeProfileRegistryEntry` and
// no longer matches a non-ephemeral signed-in profile. Does nothing unless
// `kBrowserActuatorProfileRegistry` is enabled, Chrome uses the default user
// data directory, and the build may access
// `kLocalActuationKeychainAccessGroup`. Must be called on the UI thread.
void MaybeSweepProfileRegistryOnStartup();

// Runs the same sweep now, without those checks, for the install at
// `user_data_dir` and the profiles in `storage`. Runs `done`, which must be
// non-null, on the UI thread once the sweep finishes. Must be called on the UI
// thread.
void SweepProfileRegistryForTesting(const ProfileAttributesStorage& storage,
                                    const base::FilePath& user_data_dir,
                                    base::OnceClosure done);

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_SWEEPER_H_
