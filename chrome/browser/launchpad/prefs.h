// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LAUNCHPAD_PREFS_H_
#define CHROME_BROWSER_LAUNCHPAD_PREFS_H_

class PrefRegistrySimple;

namespace launchpad::prefs {

// Wall-clock timestamp of the most recent Launchpad background task generation
// timer firing (or manual generation reset), used by
// `signin::PersistentRepeatingTimer` to pace background generation across
// browser restarts. Cleared when the primary account changes and when a prior
// background generation auth failure is resolved.
inline constexpr char kLaunchpadLastBackgroundGenerationTime[] =
    "launchpad.last_background_generation_time";

void RegisterProfilePrefs(PrefRegistrySimple* registry);

}  // namespace launchpad::prefs

#endif  // CHROME_BROWSER_LAUNCHPAD_PREFS_H_
