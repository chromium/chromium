// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_GEMINI_ENTERPRISE_GEIC_FRE_H_
#define CHROME_BROWSER_GLIC_GEMINI_ENTERPRISE_GEIC_FRE_H_

#include <optional>
#include <string_view>

#include "base/types/pass_key.h"
#include "chrome/browser/glic/gemini_enterprise/geic_pref_names.h"

class Profile;

namespace glic {
class GlicProviderLatchFactory;
}  // namespace glic

// Helpers for the Gemini Enterprise in Chrome (GEiC) first-run experience
// (FRE). The FRE is hosted by the GE side-panel web app; Chrome stores its
// completion per Chrome profile for each GE instance (guest URL) in
// `prefs::kGeicCompletedFre`, independent of the GE account signed in within
// the side panel.
//
// Like geic_enabling.h, this is GLiC-internal; includes are restricted by DEPS.
// In production, only the Gemini Enterprise `GlicFreStore` (see
// `GlicProviderSpec::GetFreStore()`, glic_fre_store_impl.cc) calls these, so
// `profile` is always latched to Gemini Enterprise. These helpers don't check
// the provider themselves.
namespace geic {

// Returns the GEiC FRE status for `profile`'s GE instance, or `std::nullopt` if
// `features::kGeicFre` is disabled. Fails closed:
// returns `kNotStarted` if the entry is missing or invalid. Returns
// `kCompleted` with `--geic-always-skip-fre`.
//
// Compare the result with `==` only: `GetFreStatus(p) != kCompleted` is also
// true when the GEiC FRE doesn't apply.
std::optional<prefs::GeicFreStatus> GetFreStatus(Profile* profile);

// Like `GetFreStatus()`, but for the GE instance with `guest_url_key` (see
// `glic::GlicProviderSpec::GetGuestUrlKey()`) instead of `profile`'s latched
// one. Only for deciding the provider at latch time, before `profile` is
// latched.
// TODO(b/593092350): Remove with the `kAuto` assistant selection migration in
// `GlicProviderLatchFactory`.
std::optional<prefs::GeicFreStatus> GetFreStatusForGuestUrlKey(
    base::PassKey<glic::GlicProviderLatchFactory>,
    Profile* profile,
    std::string_view guest_url_key);

// Marks the GEiC FRE completed for `profile`'s GE instance. No-op if
// `GetFreStatus()` is `std::nullopt`.
void CompleteFre(Profile* profile);

// Clears the GEiC FRE status for `profile`'s GE instance, so that the FRE is
// required again. The status for other GE instances is kept. No-op if
// `GetFreStatus()` is `std::nullopt`.
void ResetFre(Profile* profile);

}  // namespace geic

#endif  // CHROME_BROWSER_GLIC_GEMINI_ENTERPRISE_GEIC_FRE_H_
