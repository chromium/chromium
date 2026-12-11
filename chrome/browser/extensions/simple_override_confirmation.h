// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_SIMPLE_OVERRIDE_CONFIRMATION_H_
#define CHROME_BROWSER_EXTENSIONS_SIMPLE_OVERRIDE_CONFIRMATION_H_

#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_id.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

class Profile;

namespace user_prefs {
class PrefRegistrySyncable;
}

namespace extensions::simple_override_confirmation {

// Profile preference recording whether pre-existing simple-override
// default-search extensions have already been marked to suppress confirmation
// prompts for this profile.
inline constexpr char kMarkedExistingSearchOverrideExtensions[] =
    "extensions.marked_existing_search_override_extensions";

// Per-extension preference suppressing confirmation prompts for a
// simple-override extension that was already overriding the default search
// engine when confirmation enforcement was enabled.
inline constexpr char kExtensionSuppressSearchAck[] = "suppress_search_ack";

// Registers profile preferences for simple-override confirmation enforcement.
void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

// Runs a one-time snapshot on profile startup when the unconditional dialog
// feature is enabled, marking currently installed simple-override
// default-search extensions to suppress confirmation prompts, or clears the
// completion flag when disabled.
void MarkPreExistingExtensions(Profile& profile);

// Returns whether simple-override confirmation prompts are suppressed for the
// extension.
bool IsSearchAckSuppressed(Profile& profile, const ExtensionId& extension_id);

}  // namespace extensions::simple_override_confirmation

#endif  // CHROME_BROWSER_EXTENSIONS_SIMPLE_OVERRIDE_CONFIRMATION_H_
