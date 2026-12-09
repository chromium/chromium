// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_GEMINI_ENTERPRISE_GEIC_ENABLING_H_
#define CHROME_BROWSER_GLIC_GEMINI_ENTERPRISE_GEIC_ENABLING_H_

#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/common/chrome_switches.h"
#include "url/gurl.h"

class Profile;

namespace content {
class BrowserContext;
}  // namespace content

// Internal helper for resolving Gemini Enterprise in Chrome (GEiC)
// configuration from Finch, enterprise policy, and the command line.
//
// This library is NOT a general purpose enablement check and must not be
// consulted directly by feature code. It only answers "how is GEiC
// configured?", not "should this profile run in GEiC mode?". The latter is
// owned by GLiC's enablement utilities (see
// GetGlicProviderSpec() / GlicKeyedService::provider_spec() /
// GlicProviderSpec), which layer profile eligibility on top of these helpers.
// The per-profile answer is resolved once, when the profile's keyed services
// are created, and latched by `GlicProviderLatch`. In particular, GEiC is
// unavailable whenever GLiC itself is disabled or ineligible for the profile,
// and that is not reflected here.
//
// Including this header is restricted to an allowlist in
// chrome/browser/glic/DEPS so that callers go through GLiC's enablement
// utilities instead. Reach out to the GEiC owners before adding a new entry to
// that allowlist.
namespace geic {

// Optional command line switch for manual developer overrides of the guest URL.
inline constexpr auto& kGeicGuestURLSwitch = switches::kGeicGuestURL;

// Optional command line switch that allows `kGeicGuestURLSwitch` to be any HTTP
// or HTTPS URL.
inline constexpr auto& kGeicAllowAnyGuestURLSwitch =
    switches::kGeicAllowAnyGuestURL;

// Returns true if the `features::kGeic` feature and its `enabled` parameter are
// enabled, independent of profile state or guest URL configuration.
bool IsGeicEnabledByFeature();

// Returns true if `browser_context` may switch between Gemini Enterprise and
// consumer Gemini (in settings and via the side-panel assistant switcher) and
// have `prefs::kGlicAssistantSelection` honored at startup.
bool CanSwitchBetweenGeminiProviders(content::BrowserContext* browser_context);

// Returns true if the machine-level `GeminiEnterpriseUrl` policy is set as a
// mandatory, non-empty string, even an invalid URL. Ignores features, Finch and
// the command line.
bool IsGeminiEnterpriseUrlSetByMachinePolicy(
    content::BrowserContext* browser_context);

// Resolves the Gemini Enterprise guest URL for `browser_context` from the
// current configuration on every call, without reading or writing the latch, or
// returns `std::nullopt` if GEiC is not enabled or no valid URL is configured.
// `GlicProviderLatchFactory` calls this when a profile's keyed services are
// created.
//
// Precedence:
// 1. Command-line switch `--geic-guest-url`.
// 2. Enterprise policy (`GeminiEnterpriseUrl`, stored in
//    `prefs::kGlicGeminiEnterpriseUrl`).
// 3. Finch parameter `features::kGeicGuestURL` (when `features::kGeic` is
//    controlled by a `google_groups`-filtered Finch study, the Finch URL
//    parameter only applies to profiles in those groups).
//
// All sources must be valid HTTPS URLs without embedded credentials, and are
// restricted to Gemini Enterprise hosts in tiers:
// - Policy: production hosts (`IsAllowedGeminiEnterpriseHost()`), or a
//   production BYOID Auth Portal URL wrapping one
//   (`ParseWorkforceAuthPortalUrl()`).
// - Finch: policy URLs plus pre-production and internal corp hosts
//   (`IsAllowedGeminiEnterprisePreProductionHost()`) and pre-production BYOID
//   Auth Portal URLs (`ParsePreProductionWorkforceAuthPortalUrl()`).
// - `--geic-guest-url`: Finch URLs, or any HTTP or HTTPS URL with
//   `--geic-allow-any-guest-url`.
// `--glic-dev` does not relax these checks.
//
// `--geic-guest-url` intentionally takes precedence over the enterprise policy
// to simplify development and local testing on managed profiles. Accessing
// GEiC still requires the user to sign in to Gemini Enterprise.
std::optional<GeicGuestUrl> ResolveGeicGuestUrl(
    content::BrowserContext* browser_context);

// Returns true if `browser_context` should latch to
// `GlicProvider::kGeminiEnterprise` at profile startup (`resolved_guest_url` is
// `nullptr` when no valid guest URL was resolved), or false to latch to
// consumer `GlicProvider::kGemini`.
bool ShouldLatchToGeminiEnterprise(content::BrowserContext* browser_context,
                                   const GeicGuestUrl* resolved_guest_url);

// Returns `GeicGuestUrl::SkillsUrl()` for `profile`'s latched Gemini Enterprise
// guest URL, or an empty `GURL` if none.
GURL GetGeicSkillsUrl(Profile* profile);

// A validated Gemini Enterprise rollout stage parsed from
// `features::kGeicSelectableStages`.
struct GeicSelectableStage {
  std::string id;
  std::string label;
  GeicGuestUrl guest_url;

  friend bool operator==(const GeicSelectableStage&,
                         const GeicSelectableStage&) = default;
};

// Returns the selectable Finch rollout stages available to `profile`. Returns
// an empty list when `profile` is null or off-the-record, GEiC is disabled,
// `features::kGeic` is filtered out by `GoogleGroupsManager` for `profile`, or
// a higher-priority source (`--geic-guest-url` or `GeminiEnterpriseUrl` policy)
// is configured.
std::vector<GeicSelectableStage> GetSelectableRolloutStages(Profile* profile);

// Returns the identifier from `stages` matching `profile`'s active rollout
// stage for the current session (from `GlicProviderLatch` when latched, or
// `ResolveGeicGuestUrl()` if unlatched), or an empty string if none matches.
std::string GetCurrentRolloutStageId(
    Profile* profile,
    base::span<const GeicSelectableStage> stages);

}  // namespace geic

#endif  // CHROME_BROWSER_GLIC_GEMINI_ENTERPRISE_GEIC_ENABLING_H_
