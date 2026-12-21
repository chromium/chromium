// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_GLIC_PROVIDER_SPEC_H_
#define CHROME_BROWSER_GLIC_PUBLIC_GLIC_PROVIDER_SPEC_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/containers/flat_set.h"
#include "base/time/time.h"
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "url/gurl.h"

class Profile;

namespace glic {

// LINT.IfChange(AiSettingsSection)
inline constexpr char kGeminiSettingsSectionId[] = "gemini";
inline constexpr char kGeminiEnterpriseSettingsSectionId[] = "geminiEnterprise";
// LINT.ThenChange(//chrome/browser/resources/settings/route.ts:AiSettingsSection)

// Guest URL key (`GlicProviderSpec::GetGuestUrlKey()`) of prod consumer Gemini:
// its guest URL host. Gemini falls back to it if its guest URL has no host, and
// v1 client data storage items are migrated to it. Persisted; must not change.
inline constexpr char kGeminiGuestUrlKey[] = "gemini.google.com";

struct GlicProviderInitOptions {
  // Validated Gemini Enterprise guest URL, set when latching to
  // `GlicProvider::kGeminiEnterprise`.
  std::optional<geic::GeicGuestUrl> geic_guest_url;
  // Latched consumer Gemini guest URL preset, set when latching to
  // `GlicProvider::kGemini` with a valid non-default preset selected.
  std::optional<GURL> preset_guest_url;
  bool can_switch_between_gemini_providers = false;
};

struct GlicExperimentalTriggeringFeatureParams {
  std::string opt_in_url = "https://gemini.google.com/glic/intro?";
  base::TimeDelta load_timeout = base::Seconds(10);
};

struct GlicPdfSummarizeFeatureParams {
  bool use_long_button_text = false;
};

struct GlicSelectionInlineCueFeatureParams {
  static constexpr char kCtaTellMe[] = "tell_me_about_this";
  static constexpr char kCtaExplain[] = "explain";

  GlicSelectionInlineCueFeatureParams();
  GlicSelectionInlineCueFeatureParams(
      const GlicSelectionInlineCueFeatureParams&);
  GlicSelectionInlineCueFeatureParams& operator=(
      const GlicSelectionInlineCueFeatureParams&);
  GlicSelectionInlineCueFeatureParams(GlicSelectionInlineCueFeatureParams&&);
  GlicSelectionInlineCueFeatureParams& operator=(
      GlicSelectionInlineCueFeatureParams&&);
  ~GlicSelectionInlineCueFeatureParams();

  bool show_copy_buttons = false;
  bool auto_send_prompt = true;
  std::string cta = kCtaExplain;
  base::flat_set<std::string> default_blocked_sites;
};

struct GlicSelectionSmallChipFeatureParams {
  // Whether the small chip appears above the selection rather than below.
  bool on_top = true;
};

struct GlicIndigoFeatureParams {
  GlicIndigoFeatureParams();
  GlicIndigoFeatureParams(const GlicIndigoFeatureParams&);
  GlicIndigoFeatureParams& operator=(const GlicIndigoFeatureParams&);
  GlicIndigoFeatureParams(GlicIndigoFeatureParams&&);
  GlicIndigoFeatureParams& operator=(GlicIndigoFeatureParams&&);
  ~GlicIndigoFeatureParams();

  // Prompt sent to Glic. Overrides `prompt_key`.
  std::string prompt;
  // Key of a prompt from the Indigo component, used if `prompt` is empty.
  std::string prompt_key;
  // Skill whose prompt is sent to Glic instead, if the skill exists.
  std::string skill_id;
  // Delay between the Glic panel opening and the Indigo agent running.
  base::TimeDelta trigger_delay = base::Milliseconds(300);
};

struct GlicMarketingAutoOpenFeatureParams {
  GlicMarketingAutoOpenFeatureParams();
  GlicMarketingAutoOpenFeatureParams(const GlicMarketingAutoOpenFeatureParams&);
  GlicMarketingAutoOpenFeatureParams& operator=(
      const GlicMarketingAutoOpenFeatureParams&);
  GlicMarketingAutoOpenFeatureParams(GlicMarketingAutoOpenFeatureParams&&);
  GlicMarketingAutoOpenFeatureParams& operator=(
      GlicMarketingAutoOpenFeatureParams&&);
  ~GlicMarketingAutoOpenFeatureParams();

  // Comma-separated URLs that auto-open Glic. Query and fragment are ignored
  // when matching.
  std::string allowlisted_urls;
  // Maximum number of auto-opens per profile.
  int max_impressions = 1;
};

struct GlicTextSelectionContextMenuFeatureParams {
  bool message_first_fre = false;
  // Whether the selected text is auto-submitted with a default prompt instead
  // of only being attached to the input area for the user to submit manually.
  bool auto_submit = false;
};

struct GlicContextMenuFeatureParams {
  // Experiment arm of the page context menu item: "arm2" labels it "Summarize
  // page" and auto-submits a summarize prompt, "arm3" opens Glic trusting the
  // first click, and anything else trusts the first inline interaction.
  std::string variant = "arm3";
};

struct GlicNetworkWarmupFeatureParams {
  bool enabled = false;
  base::TimeDelta interval = base::Days(1);
  base::TimeDelta startup_delay = base::Seconds(30);
  bool allow_cellular = false;
  bool allow_without_fre = false;
  bool use_performance_manager = false;
};

enum class WebActuationStringId {
  kSublabel,
  kSublabelLearnMoreAriaLabel,
  kWhenOn1,
  kWhenOn2,
  kConsider1,
  kConsider2,
};

enum class WebActuationAction {
  kEnabled,
  kDisabled,
  kLearnMore,
};

struct GlicWebActuationOptionalSettings {
  struct Consider2Links {
    std::string safely_url;
    std::string unexpected_results_url;
    int safely_aria_label_id = 0;
    int unexpected_results_aria_label_id = 0;
  };

  // Optional country-variant resource ID for
  // `WebActuationStringId::kConsider2`.
  std::optional<int> consider_2_country_variant_id;
  // Present when `WebActuationStringId::kConsider2` expects link placeholders
  // ($1/$2 for URLs and $3/$4/$5 for accessible labels).
  std::optional<Consider2Links> consider_2_links;
};

class GlicFreStore;
// Provider-specific data for a profile's Glic surface. Feature code reads
// values from here instead of checking which provider the profile uses.
// Holds data only. Values don't change for a given profile.
class GlicProviderSpec;

// Returns the `GlicProviderSpec` for `profile` owned by `GlicProviderLatch`
// (or a static Consumer spec when `profile` is null or not latched).
// Off-the-record profiles use the spec of their original profile.
const GlicProviderSpec& GetGlicProviderSpec(Profile* profile);

// Creates the per-profile `GlicProviderSpec` stored in `GlicProviderLatch`.
std::unique_ptr<const GlicProviderSpec> CreateGlicProviderSpec(
    GlicProvider provider,
    GlicProviderInitOptions options);

// Gemini Enterprise-specific provider configuration, exposed via
// `GlicProviderSpec::GetGeicSpec()`.
class GeicSpec {
 public:
  GeicSpec();
  GeicSpec(const GeicSpec&) = delete;
  GeicSpec& operator=(const GeicSpec&) = delete;
  virtual ~GeicSpec();

  // Returns the validated Gemini Enterprise guest URL, or `nullptr` if none is
  // configured. The pointee is owned by this spec and lives as long as it does.
  virtual const geic::GeicGuestUrl* GetGeicGuestUrl() const = 0;
};

class GlicProviderSpec {
 public:
  GlicProviderSpec() = default;
  GlicProviderSpec(const GlicProviderSpec&) = delete;
  GlicProviderSpec& operator=(const GlicProviderSpec&) = delete;
  virtual ~GlicProviderSpec() = default;

  // Id of the AI settings page section for this provider, sent to the settings
  // WebUI as "aiSettingsSection" (e.g. "gemini"). Must match AiSettingsSection
  // in chrome/browser/resources/settings/route.ts.
  virtual std::string_view GetSettingsSectionId() const = 0;
  // The settings subpage that OpenGlicSettingsPage opens, e.g. "ai/gemini".
  virtual std::string_view GetSettingsSubpage() const = 0;
  // Whether the settings UI for this provider should offer the control to
  // switch between Gemini Enterprise and consumer Gemini.
  virtual bool CanSwitchBetweenGeminiProviders() const = 0;
  // Resource ID of the entry-point (Glic button) icon.
  virtual int GetEntryPointIconId() const = 0;
  // Resource ID of the Glic IPH promo body string.
  virtual int GetPromoBodyStringId() const = 0;
  // The synthetic field trial group name for this provider.
  virtual std::string_view GetSyntheticTrialGroupName() const = 0;
  // Infix for per-provider metric names: Glic.<Infix>.X.
  virtual std::string_view GetMetricsInfix() const = 0;
  // Whether browser web actuation (Actor) is supported for this provider.
  virtual bool IsActuationSupported() const = 0;
  // Returns the guest URL before `GetLocalizedGuestURL()` appends `hl`, or an
  // empty GURL if none is configured.
  virtual GURL GetUnlocalizedGuestUrl(Profile* profile) const = 0;
  // Returns the localized guest URL to load for `profile`, or an empty GURL
  // if none is configured.
  virtual GURL GetGuestUrl(Profile* profile) const = 0;
  // Rewrites a guest navigation URL to its side-panel equivalent if needed,
  // or returns `url` unchanged (or an empty `GURL` if `url` is invalid).
  virtual GURL CanonicalizeGuestNavigationUrl(const GURL& url) const = 0;
  // Whether guest query parameters (such as `hl`) should still be restored on
  // a navigation to `url` even when `CanonicalizeGuestNavigationUrl(url)` did
  // not rewrite `url`.
  virtual bool ShouldRestoreGuestQueryParams(const GURL& url) const = 0;
  // Returns the Gemini Enterprise-specific spec, or `nullptr` for non-Gemini
  // Enterprise providers. The pointee is owned by this `GlicProviderSpec` and
  // lives as long as it does.
  virtual const GeicSpec* GetGeicSpec() const = 0;
  // Whether the entry point stays visible, in an error state, for onboarded
  // profiles that fail a Glic requirement
  // (`features::kGlicAnchorEntryPointForOnboardedUsers`).
  virtual bool SupportsAnchoredEntryPoint() const = 0;
  // The store for the FRE this provider uses for consent.
  // TODO(b/576047045): Bind the FRE store to its profile so its methods no
  // longer need a `Profile*`. Each profile's spec is owned by
  // `GlicProviderLatch`, but `CreateGlicProviderSpec()` doesn't take the
  // profile, and unlatched profiles share a fallback spec.
  virtual const GlicFreStore& GetFreStore() const = 0;
  // Key for prefs that are kept per guest URL, e.g. the web client's client
  // data storage. Gemini: the latched guest URL host, or `kGeminiGuestUrlKey`
  // if it has none. Gemini Enterprise: the latched guest URL without query
  // params that don't identify the GE instance (see `geic::GeicGuestUrl`).
  // Persisted; must not change.
  virtual std::string GetGuestUrlKey() const = 0;
  // Identifies this provider for detecting provider changes. Restricted by
  // `GlicProviderKeyPasskeyProvider`.
  GlicProviderKey GetProviderKey(GlicProviderKeyPassKey) const {
    return GetProviderKeyImpl();
  }
  // Like `GetProviderKey()`, for tests.
  GlicProviderKey GetProviderKeyForTesting() const;
  // Whether the web client's data in the webview partition's localStorage is
  // copied into `GlicClientDataStorage` (see `MaybeMigrateGlicLocalStorage()`).
  // Only true for providers whose web client was ever loaded in the webview.
  virtual bool MigratesWebviewLocalStorage() const = 0;
  // Whether enablement applies the Gemini account eligibility checks, i.e.
  // whether the profile's consumer Google account may use Gemini in Chrome:
  // the rollout (including subscription tiers), the primary account's
  // sign-in state and capabilities, the GeminiSettings policy and the
  // server-side user status. This is separate from profile eligibility
  // (GlicEnabling::IsProfileEligible()), which applies to every provider.
  //
  // Gemini Enterprise doesn't apply them: its access is decided elsewhere. A
  // profile is only latched to Gemini Enterprise if the GEiC feature is
  // enabled and a Gemini Enterprise guest URL is configured when the profile
  // is created, normally by the admin through the GeminiEnterpriseUrl policy
  // (see geic::ResolveGeicGuestUrl() and GlicProviderLatchFactory), and the
  // Gemini Enterprise web app handles the user's sign-in and access. The
  // checks shared by all providers (the Glic feature, country, locale,
  // system and OS requirements and FRE consent) still apply.
  virtual bool RequiresGeminiAccountEligibility() const = 0;
  // Whether this provider authenticates the guest via a Gemini Enterprise
  // sign-in browser tab rather than Chrome profile primary-account reauth. Also
  // lets the guest bind `mojom::GeminiEnterpriseHandler` to open its sign-in
  // and connector OAuth tabs.
  virtual bool UsesGeicSignIn() const = 0;
  // Returns whether `feature` is enabled for the profile if the provider
  // supports it, otherwise false. For the consumer provider, this checks the
  // feature's flag(s), if it has any. Callers still apply profile requirements
  // (e.g. Glic enablement or FRE consent).
  virtual bool SupportsFeature(GlicFeature feature) const = 0;
  virtual GlicExperimentalTriggeringFeatureParams
  GetExperimentalTriggeringFeatureParams() const = 0;
  virtual GlicPdfSummarizeFeatureParams GetPdfSummarizeFeatureParams()
      const = 0;
  virtual GlicSelectionInlineCueFeatureParams
  GetSelectionInlineCueFeatureParams() const = 0;
  virtual GlicSelectionSmallChipFeatureParams
  GetSelectionSmallChipFeatureParams() const = 0;
  virtual GlicIndigoFeatureParams GetIndigoFeatureParams() const = 0;
  virtual GlicMarketingAutoOpenFeatureParams GetMarketingAutoOpenFeatureParams()
      const = 0;
  virtual GlicTextSelectionContextMenuFeatureParams
  GetTextSelectionContextMenuFeatureParams() const = 0;
  virtual GlicContextMenuFeatureParams GetContextMenuFeatureParams() const = 0;
  virtual GlicNetworkWarmupFeatureParams GetNetworkWarmupFeatureParams()
      const = 0;
  // Whether this provider's guest supports server-side rendering for the
  // consented initial input area.
  virtual bool SupportsSsr() const = 0;
  // Whether this provider's guest supports server-side rendering for the
  // unconsented first-run experience (FRE).
  virtual bool SupportsFreSsr() const = 0;
  // Whether this provider's guest loads the Glic API bundle from
  // `chrome__glic_api.js` instead of the legacy `glic-bootstrap` postMessage.
  virtual bool SupportsApiBundleResource() const = 0;
  // Whether daisy-chained tabs (e.g. tabs opened via CreateTab or link clicks)
  // are automatically pinned as shared context when bound to a Glic instance.
  virtual bool PinOnBindEnabled() const = 0;
  // Whether the Activity Hub only tracks conversations whose web client
  // reports its status explicitly
  // (`WebClientHandler::UpdateConversationStatus`).
  // If true, registering a conversation and the legacy response callbacks
  // (`OnResponseStarted` / `OnResponseStopped`) don't create or update
  // Activity Hub rows; they still drive metrics and the hibernation guard.
  // Gemini Enterprise uses this so that only web clients that opt in (Gemini
  // Enterprise agents) get rows, while older Gemini Enterprise clients that
  // never report a status keep the single Glic button.
  // TODO(crbug.com/593077086): Remove once explicit conversation status is
  // required unconditionally for all providers.
  virtual bool RequiresExplicitConversationStatus() const = 0;
  // Whether `profile` is currently eligible to switch its active assistant
  // provider to `target`. Unlike `CanSwitchBetweenGeminiProviders()`, which is
  // latched at startup for the Settings UI, this checks live policy and profile
  // eligibility so mid-session policy changes are respected before committing a
  // restart. Returns false if `profile` is already latched to `target`.
  virtual bool CanSwitchToProvider(Profile& profile,
                                   GlicProvider target) const = 0;
  // Returns the localized string resource ID for `key` in the Settings Web
  // Actuation section for this provider.
  virtual int GetWebActuationStringId(WebActuationStringId key) const = 0;
  // Returns optional string IDs and links for the Settings Web Actuation
  // section for this provider.
  virtual GlicWebActuationOptionalSettings GetWebActuationOptionalSettings()
      const = 0;
  // Returns the learn-more URL for the Settings Web Actuation section for this
  // provider.
  virtual GURL GetWebActuationLearnMoreUrl() const = 0;
  // Returns the static user-action name literal for `action` in the Settings
  // Web Actuation section for this provider. The returned `std::string_view`
  // must point to static-lifetime storage.
  virtual std::string_view GetWebActuationAction(
      WebActuationAction action) const = 0;

 private:
  // Implements `GetProviderKey()`.
  virtual GlicProviderKey GetProviderKeyImpl() const = 0;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_PUBLIC_GLIC_PROVIDER_SPEC_H_
