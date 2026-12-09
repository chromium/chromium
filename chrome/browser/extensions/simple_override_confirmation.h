// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_SIMPLE_OVERRIDE_CONFIRMATION_H_
#define CHROME_BROWSER_EXTENSIONS_SIMPLE_OVERRIDE_CONFIRMATION_H_

#include "extensions/buildflags/buildflags.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

class Profile;

namespace user_prefs {
class PrefRegistrySyncable;
}

namespace extensions::simple_override_confirmation {

// Preference key storing the timestamp when simple-override confirmation
// enforcement began. Used to grandfather existing installations; versioned to
// ignore stale timestamps from an earlier rollout.
inline constexpr char kBeginConfirmationTimestampPref[] =
    "extensions.simple_override_begin_confirmation_timestamp_v2";

// Registers profile preferences for simple-override confirmation enforcement.
void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

// Records the enforcement start timestamp on profile startup when the
// unconditional dialog feature is enabled, or clears it when disabled.
void InitializeTimestamp(Profile& profile);

}  // namespace extensions::simple_override_confirmation

#endif  // CHROME_BROWSER_EXTENSIONS_SIMPLE_OVERRIDE_CONFIRMATION_H_
