// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SAFETY_CHECK_SAFETY_CHECK_PREF_NAMES_H_
#define COMPONENTS_SAFETY_CHECK_SAFETY_CHECK_PREF_NAMES_H_

#include "build/build_config.h"

namespace safety_check::prefs {

// The pref that stores if the Safety Check Home Module is enabled.
inline constexpr char kSafetyCheckHomeModuleEnabled[] =
    "home.module.safety_check.enabled";

#if BUILDFLAG(IS_ANDROID)
// Int64 timestamp (milliseconds since the Unix epoch) of the last Safety check
// run from settings. 0 if it has never run. Migrated from the Android
// SharedPreferences key "Chrome.SafetyCheck.LastRunTimestamp".
inline constexpr char kSafetyCheckLastRunTimestamp[] =
    "safety_check.last_run_timestamp";
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace safety_check::prefs

#endif  // COMPONENTS_SAFETY_CHECK_SAFETY_CHECK_PREF_NAMES_H_
