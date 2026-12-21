// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/types/optional_util.h"
#include "build/build_config.h"
#include "chrome/browser/glic/gemini_enterprise/geic_enabling.h"
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/browser/glic/gemini_enterprise/geic_sign_in_controller.h"
#include "chrome/browser/glic/gemini_enterprise/geic_url_allowlist.h"
#include "chrome/browser/glic/glic_fre_store_impl.h"
#include "chrome/browser/glic/glic_settings_util.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_fre_store.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_latch.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/browser_actuator/public/features.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/skills/features.h"
#include "net/base/url_util.h"
#include "pdf/buildflags.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/guest_view/common/guest_view_features.h"  // nogncheck
#else
#include "components/omnibox/common/omnibox_features.h"
#endif

namespace glic {

GlicIndigoFeatureParams::GlicIndigoFeatureParams() = default;
GlicIndigoFeatureParams::GlicIndigoFeatureParams(
    const GlicIndigoFeatureParams&) = default;
GlicIndigoFeatureParams& GlicIndigoFeatureParams::operator=(
    const GlicIndigoFeatureParams&) = default;
GlicIndigoFeatureParams::GlicIndigoFeatureParams(GlicIndigoFeatureParams&&) =
    default;
GlicIndigoFeatureParams& GlicIndigoFeatureParams::operator=(
    GlicIndigoFeatureParams&&) = default;
GlicIndigoFeatureParams::~GlicIndigoFeatureParams() = default;

GlicMarketingAutoOpenFeatureParams::GlicMarketingAutoOpenFeatureParams() =
    default;
GlicMarketingAutoOpenFeatureParams::GlicMarketingAutoOpenFeatureParams(
    const GlicMarketingAutoOpenFeatureParams&) = default;
GlicMarketingAutoOpenFeatureParams&
GlicMarketingAutoOpenFeatureParams::operator=(
    const GlicMarketingAutoOpenFeatureParams&) = default;
GlicMarketingAutoOpenFeatureParams::GlicMarketingAutoOpenFeatureParams(
    GlicMarketingAutoOpenFeatureParams&&) = default;
GlicMarketingAutoOpenFeatureParams&
GlicMarketingAutoOpenFeatureParams::operator=(
    GlicMarketingAutoOpenFeatureParams&&) = default;
GlicMarketingAutoOpenFeatureParams::~GlicMarketingAutoOpenFeatureParams() =
    default;

namespace {

GURL GetBaseGeminiGuestUrl(const std::optional<GURL>& latched_preset_url) {
  auto* command_line = base::CommandLine::ForCurrentProcess();
  GURL url;
  if (command_line->HasSwitch(::switches::kGlicGuestURL)) {
    url = GURL(command_line->GetSwitchValueASCII(::switches::kGlicGuestURL));
  } else if (latched_preset_url.has_value() && latched_preset_url->is_valid() &&
             latched_preset_url->SchemeIsHTTPOrHTTPS()) {
    url = *latched_preset_url;
  } else {
    url = GURL(features::kGlicGuestURL.Get());
  }

  if (url.is_empty()) {
    LOG(ERROR) << "No glic guest url";
    return GURL();
  }
  return url;
}

GURL MaybeAppendAuthUser(const GURL& guest_url, Profile* profile) {
  if (!profile) {
    return guest_url;
  }
  if (!base::FeatureList::IsEnabled(features::kGlicSetAuthUser)) {
    return guest_url;
  }
  if (!guest_url.is_valid()) {
    return GURL();
  }

  std::string unused_output;
  if (net::GetValueForKeyInQuery(guest_url, "authuser", &unused_output)) {
    return guest_url;
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager) {
    return guest_url;
  }

  std::string email =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .email;
  if (email.empty()) {
    return guest_url;
  }

  if (identity_manager->GetAccountsInCookieJar().AreAccountsFresh()) {
    std::optional<size_t> session_index =
        identity_manager->GetSessionIndexForPrimaryAccount();
    if (session_index && *session_index == 0) {
      return guest_url;
    }
  }

  return net::AppendQueryParameter(guest_url, "authuser", email);
}

class GeminiGlicProviderSpec final : public GlicProviderSpec {
 public:
  explicit GeminiGlicProviderSpec(GlicProviderInitOptions options = {})
      : can_switch_between_gemini_providers_(
            options.can_switch_between_gemini_providers),
        preset_guest_url_(std::move(options.preset_guest_url)) {}

  ~GeminiGlicProviderSpec() override = default;

  std::string_view GetSettingsSectionId() const override {
    return kGeminiSettingsSectionId;
  }

  std::string_view GetSettingsSubpage() const override {
    return chrome::kGlicSettingsSubpage;
  }

  bool CanSwitchBetweenGeminiProviders() const override {
    return can_switch_between_gemini_providers_;
  }

  int GetEntryPointIconId() const override { return IDR_GLIC_BUTTON_ALT_ICON; }

  int GetPromoBodyStringId() const override { return IDS_GLIC_PROMO_BODY; }

  std::string_view GetSyntheticTrialGroupName() const override {
    return "Gemini";
  }

  std::string_view GetMetricsInfix() const override { return "Consumer"; }

  bool IsActuationSupported() const override { return true; }

  GURL GetUnlocalizedGuestUrl(Profile* profile) const override {
    GURL url = GetBaseGeminiGuestUrl(preset_guest_url_);
    if (url.is_empty()) {
      return url;
    }

    return MaybeAppendAuthUser(url, profile);
  }

  GURL GetGuestUrl(Profile* profile) const override {
    GURL url = GetUnlocalizedGuestUrl(profile);
    return url.is_empty() ? url : GetLocalizedGuestURL(url);
  }

  GURL CanonicalizeGuestNavigationUrl(const GURL& url) const override {
    return url.is_valid() ? url : GURL();
  }

  bool ShouldRestoreGuestQueryParams(const GURL& url) const override {
    return false;
  }

  const GeicSpec* GetGeicSpec() const override { return nullptr; }

  bool SupportsAnchoredEntryPoint() const override { return true; }

  const GlicFreStore& GetFreStore() const override { return *fre_store_; }

  std::string GetGuestUrlKey() const override {
    // Only the host is needed, so resolve the base URL without calling
    // `MaybeAppendAuthUser()`. `GetGuestUrlKey()` is called during
    // `GlicKeyedService` construction, when `IdentityManager` cookie-jar
    // lookups (which require initialized ChromeOS `NetworkHandler`) must not be
    // triggered.
    GURL guest_url = GetBaseGeminiGuestUrl(preset_guest_url_);

    // Only an invalid guest URL flag or preset has no host. The web client
    // can't load then, so nothing is stored under the fallback.
    if (!guest_url.is_valid() || guest_url.host().empty()) {
      return kGeminiGuestUrlKey;
    }

    return std::string(guest_url.host());
  }

  GlicProviderKey GetProviderKeyImpl() const override {
    return GlicProviderKey::Gemini();
  }

  bool MigratesWebviewLocalStorage() const override { return true; }

  bool RequiresGeminiAccountEligibility() const override { return true; }

  bool UsesGeicSignIn() const override { return false; }

  bool SupportsFeature(GlicFeature feature) const override {
    // If a new `GlicFeature` is gated by a feature flag, declare the flag in
    // `provider_features.h` and check it here, so that any call site that
    // requires a feature check goes through the spec.
    switch (feature) {
      case GlicFeature::kLive:
        return base::FeatureList::IsEnabled(features::kGlicLiveMode);

      case GlicFeature::kShareImage:
        return base::FeatureList::IsEnabled(features::kGlicShareImage);

      case GlicFeature::kOsEntryPoints:
        // No flag: OS entry points are controlled by prefs.
        return true;

      case GlicFeature::kExperimentalTriggering:
        return base::FeatureList::IsEnabled(
            features::kGlicExperimentalTriggering);

      case GlicFeature::kExperimentalTriggeringScreenshot:
        return base::FeatureList::IsEnabled(
            features::kGlicExperimentalTriggeringScreenshot);

      case GlicFeature::kPdfSummarize:
#if BUILDFLAG(ENABLE_PDF)
        return base::FeatureList::IsEnabled(features::kPdfGlicSummarize);
#else
        return false;
#endif  // BUILDFLAG(ENABLE_PDF)

      case GlicFeature::kSelectionInlineCue:
        return base::FeatureList::IsEnabled(features::kGlicSelectionPrompt) ||
               base::FeatureList::IsEnabled(features::kSmartSelectionInlineCue);

      case GlicFeature::kCaptureRegion:
        return base::FeatureList::IsEnabled(features::kGlicCaptureRegion);

      case GlicFeature::kFirstRunShowcase:
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
        return base::FeatureList::IsEnabled(
            features::kFirstRunFeatureShowcaseGeminiStep);
#else
        return false;
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
      // Callers apply the flags: the contextual cueing helpers and glicPrivate
      // (per-source `extensions_features` flags).
      case GlicFeature::kContextualCueing:
      case GlicFeature::kZeroStateSuggestions:
      case GlicFeature::kGooglePageInvocation:
      case GlicFeature::kAutofill:
      case GlicFeature::kAiOverlay:
      case GlicFeature::kPersonalContext:
      case GlicFeature::kGeminiAppsActivity:
        return true;

      case GlicFeature::kSelectionSmallChip:
        return base::FeatureList::IsEnabled(
                   features::kGlicSelectionSmallChip) ||
               base::FeatureList::IsEnabled(features::kSmartSelectionInlineCue);

      case GlicFeature::kTextSelectionContextMenu:
        return base::FeatureList::IsEnabled(
            features::kGlicTextSelectionContextMenu);

      case GlicFeature::kSmartSuggestionContextMenu:
        // The flag stays in features.h because it also keys the item's New
        // Badge, but the menu only checks this spec.
        return base::FeatureList::IsEnabled(
            features::kGlicSuggestionContextMenu);

      case GlicFeature::kSkills:
#if BUILDFLAG(IS_ANDROID)
        // Android only supports the WebView V2 UI, which relies on <webview>
        // handling autosize in logical pixels: the host page is generally
        // zoomed on Android (the OS font scale is folded into the default
        // zoom).
        if (!base::FeatureList::IsEnabled(
                ::features::kSkillsWebViewV2Enabled) ||
            !base::FeatureList::IsEnabled(
                guest_view::kGuestViewAutoSizeInLogicalPixels)) {
          return false;
        }
#endif
        return base::FeatureList::IsEnabled(::features::kSkillsEnabled);

      case GlicFeature::kMarketingAutoOpen:
        return base::FeatureList::IsEnabled(features::kGlicMarketingAutoOpen);

      case GlicFeature::kIndigoOpenGlic:
        return base::FeatureList::IsEnabled(features::kIndigoOpenGlic);

      case GlicFeature::kDynamicChromeTools:
#if !BUILDFLAG(IS_ANDROID)
        return base::FeatureList::IsEnabled(features::kGlicDynamicChromeTools);
#else
        return false;
#endif  // !BUILDFLAG(IS_ANDROID)

      case GlicFeature::kDrivePicker:
#if BUILDFLAG(IS_ANDROID)
        return false;
#else
        return base::FeatureList::IsEnabled(features::kGlicDrivePicker) &&
               base::FeatureList::IsEnabled(omnibox::kDrivePickerV2Scope);
#endif
      case GlicFeature::kGuestUrlPresetControls:
        // Always supported for consumer Gemini; `GlicProviderLatchFactory`
        // latches the selected preset from profile prefs at startup.
        return true;
      case GlicFeature::kWakeTransportSession:
        return base::FeatureList::IsEnabled(
                   features::kGlicWakeTransportSession) &&
               base::FeatureList::IsEnabled(browser_actuator::kBrowserActuator);
      case GlicFeature::kContextMenu:
        return base::FeatureList::IsEnabled(features::kGlicContextMenu);
      case GlicFeature::kActivityHub:
        return base::FeatureList::IsEnabled(features::kGlicActivityHub);
    }

    NOTREACHED();
  }

  GlicExperimentalTriggeringFeatureParams
  GetExperimentalTriggeringFeatureParams() const override {
    return features::PopulateExperimentalTriggeringFeatureParams(
        features::kGlicExperimentalTriggering);
  }

  GlicPdfSummarizeFeatureParams GetPdfSummarizeFeatureParams() const override {
#if BUILDFLAG(ENABLE_PDF)
    return features::PopulatePdfSummarizeFeatureParams(
        features::kPdfGlicSummarize);
#else
    return {};
#endif  // BUILDFLAG(ENABLE_PDF)
  }

  GlicSelectionInlineCueFeatureParams GetSelectionInlineCueFeatureParams()
      const override {
    return features::PopulateSelectionInlineCueFeatureParams(
        features::kGlicSelectionPrompt);
  }

  GlicSelectionSmallChipFeatureParams GetSelectionSmallChipFeatureParams()
      const override {
    return features::PopulateSelectionSmallChipFeatureParams(
        features::kGlicSelectionSmallChip);
  }

  GlicIndigoFeatureParams GetIndigoFeatureParams() const override {
    return features::PopulateIndigoFeatureParams(features::kIndigoOpenGlic);
  }

  GlicMarketingAutoOpenFeatureParams GetMarketingAutoOpenFeatureParams()
      const override {
    return features::PopulateMarketingAutoOpenFeatureParams(
        features::kGlicMarketingAutoOpen);
  }

  GlicTextSelectionContextMenuFeatureParams
  GetTextSelectionContextMenuFeatureParams() const override {
    return features::PopulateTextSelectionContextMenuFeatureParams(
        features::kGlicTextSelectionContextMenu);
  }

  GlicContextMenuFeatureParams GetContextMenuFeatureParams() const override {
    return features::PopulateContextMenuFeatureParams(
        features::kGlicContextMenu);
  }

  GlicNetworkWarmupFeatureParams GetNetworkWarmupFeatureParams()
      const override {
    return features::PopulateNetworkWarmupFeatureParams(
        features::kGlicNetworkWarmup);
  }

  bool SupportsSsr() const override {
    return base::FeatureList::IsEnabled(features::kGlicSsr);
  }

  bool SupportsFreSsr() const override {
    return base::FeatureList::IsEnabled(features::kGlicFreSsr);
  }

  bool SupportsApiBundleResource() const override {
    return base::FeatureList::IsEnabled(features::kGlicApiBundleResource) ||
           base::FeatureList::IsEnabled(features::kGlicCic);
  }

  bool PinOnBindEnabled() const override { return true; }

  bool RequiresExplicitConversationStatus() const override { return false; }

  bool CanSwitchToProvider(Profile& profile,
                           GlicProvider target) const override {
    return target == GlicProvider::kGeminiEnterprise &&
           geic::CanSwitchBetweenGeminiProviders(&profile);
  }

  int GetWebActuationStringId(WebActuationStringId key) const override {
    switch (key) {
      case WebActuationStringId::kSublabel:
        return IDS_SETTINGS_GLIC_PERMISSIONS_CHROME_WEB_ACTUATION_TOGGLE_SUBLABEL_V2;
      case WebActuationStringId::kSublabelLearnMoreAriaLabel:
        return IDS_SETTINGS_GLIC_PERMISSIONS_CHROME_WEB_ACTUATION_TOGGLE_LEARN_MORE_ARIA_LABEL;
      case WebActuationStringId::kWhenOn1:
        return IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_WHEN_ON_1;
      case WebActuationStringId::kWhenOn2:
        return IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_WHEN_ON_2;
      case WebActuationStringId::kConsider1:
        return IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_CONSIDER_1;
      case WebActuationStringId::kConsider2:
        return IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_CONSIDER_2_V2;
    }

    NOTREACHED();
  }

  GlicWebActuationOptionalSettings GetWebActuationOptionalSettings()
      const override {
    return {
        .consider_2_country_variant_id =
            IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_CONSIDER_2_V2_COUNTRY_VARIANT,
        .consider_2_links =
            GlicWebActuationOptionalSettings::Consider2Links{
                .safely_url =
                    features::kGlicWebActuationToggleConsiderSafelyURL.Get(),
                .unexpected_results_url =
                    features::
                        kGlicWebActuationToggleConsiderUnexpectedResultsURL
                            .Get(),
                .safely_aria_label_id =
                    IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_CONSIDER_SAFELY_ARIA_LABEL,
                .unexpected_results_aria_label_id =
                    IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_CONSIDER_UNEXPECTED_RESULTS_ARIA_LABEL,
            },
    };
  }

  GURL GetWebActuationLearnMoreUrl() const override {
    return GetHelpCenterUrl(
        features::kGlicWebActuationToggleLearnMoreURL.Get());
  }

  std::string_view GetWebActuationAction(
      WebActuationAction action) const override {
    switch (action) {
      case WebActuationAction::kEnabled:
        return "Glic.Settings.WebActuation.Enabled";
      case WebActuationAction::kDisabled:
        return "Glic.Settings.WebActuation.Disabled";
      case WebActuationAction::kLearnMore:
        return "Settings.AiPage.GlicShortcuts."
               "WebActuationToggleLearnMoreClicked";
    }

    NOTREACHED();
  }

 private:
  const bool can_switch_between_gemini_providers_;
  const std::optional<GURL> preset_guest_url_;
  const std::unique_ptr<GlicFreStore> fre_store_ = CreateGeminiFreStore();
};

class GeminiEnterpriseGlicProviderSpec final : public GlicProviderSpec,
                                               public GeicSpec {
 public:
  explicit GeminiEnterpriseGlicProviderSpec(GlicProviderInitOptions options)
      : guest_url_(std::move(options.geic_guest_url)),
        can_switch_between_gemini_providers_(
            options.can_switch_between_gemini_providers) {}

  ~GeminiEnterpriseGlicProviderSpec() override = default;

  std::string_view GetSettingsSectionId() const override {
    return kGeminiEnterpriseSettingsSectionId;
  }

  std::string_view GetSettingsSubpage() const override {
    return chrome::kGlicEnterpriseSettingsSubpage;
  }

  bool CanSwitchBetweenGeminiProviders() const override {
    return can_switch_between_gemini_providers_;
  }

  int GetEntryPointIconId() const override { return IDR_GEIC_BUTTON_ICON; }

  int GetPromoBodyStringId() const override { return IDS_GEIC_PROMO_BODY; }

  std::string_view GetSyntheticTrialGroupName() const override {
    return "GeminiEnterprise";
  }

  std::string_view GetMetricsInfix() const override { return "Enterprise"; }

  bool IsActuationSupported() const override {
    return base::FeatureList::IsEnabled(features::kGeicActuation);
  }

  GURL GetUnlocalizedGuestUrl(Profile* profile) const override {
    if (!guest_url_) {
      VLOG(1) << "GEiC is enabled but no guest URL was provided.";
      return GURL();
    }

    GURL url = guest_url_->url();
    if (const GeicSignInController* controller =
            GeicSignInController::GetIfExists(profile)) {
      url = controller->ResolveGuestUrl(std::move(url));
    }

    return url;
  }

  GURL GetGuestUrl(Profile* profile) const override {
    GURL url = GetUnlocalizedGuestUrl(profile);
    return url.is_empty() ? url : GetLocalizedGuestURL(url);
  }

  GURL CanonicalizeGuestNavigationUrl(const GURL& url) const override {
    if (!url.is_valid()) {
      return GURL();
    }

    const bool is_same_origin_as_guest = IsSameOriginAsGuest(url);
    if (!IsAllowedOrSameOriginGuestHost(url, is_same_origin_as_guest)) {
      return url;
    }

    GURL canonical = geic::CanonicalizeGuestUrl(url);
    if (!canonical.is_valid()) {
      return canonical;
    }
    if (canonical == url && !geic::IsSidePanelPath(canonical.path())) {
      return canonical;
    }

    // Restore `idp` from `guest_url_` if the server redirect stripped it.
    if (is_same_origin_as_guest) {
      std::string guest_idp;
      std::string existing_idp;
      if (net::GetValueForKeyInQuery(guest_url_->url(),
                                     geic::kWorkforceProviderQueryParam,
                                     &guest_idp) &&
          !guest_idp.empty() &&
          (!net::GetValueForKeyInQuery(
               canonical, geic::kWorkforceProviderQueryParam, &existing_idp) ||
           existing_idp.empty())) {
        canonical = net::AppendOrReplaceQueryParameter(
            canonical, geic::kWorkforceProviderQueryParam, guest_idp);
      }
    }

    return canonical;
  }

  bool ShouldRestoreGuestQueryParams(const GURL& url) const override {
    return url.is_valid() &&
           IsAllowedOrSameOriginGuestHost(url, IsSameOriginAsGuest(url)) &&
           geic::IsSidePanelPath(url.path());
  }

  const GeicSpec* GetGeicSpec() const override { return this; }

  // TODO(b/589847184): The anchored error state uses the consumer copy and help
  // link; switch to Gemini Enterprise ones.
  bool SupportsAnchoredEntryPoint() const override {
    return base::FeatureList::IsEnabled(
        features::kGeicAnchorEntryPointForOnboardedUsers);
  }

  const GlicFreStore& GetFreStore() const override { return *fre_store_; }

  std::string GetGuestUrlKey() const override {
    // GE profiles are only latched with a valid guest URL (see
    // `GlicProviderLatchFactory`).
    CHECK(guest_url_.has_value());
    return guest_url_->GetGuestUrlKey();
  }

  GlicProviderKey GetProviderKeyImpl() const override {
    return GlicProviderKey::GeminiEnterprise(GetGuestUrlKey());
  }

  // GEiC never ran in the webview, so it never used the webview partition.
  bool MigratesWebviewLocalStorage() const override { return false; }

  bool RequiresGeminiAccountEligibility() const override { return false; }

  bool UsesGeicSignIn() const override { return true; }

  bool SupportsFeature(GlicFeature feature) const override {
    // If a new `GlicFeature` is gated by a feature flag, declare the flag in
    // `provider_features.h` and check it here, so that any call site that
    // requires a feature check goes through the spec.
    switch (feature) {
      case GlicFeature::kLive:
      case GlicFeature::kShareImage:
      case GlicFeature::kOsEntryPoints:
      case GlicFeature::kExperimentalTriggering:
      case GlicFeature::kExperimentalTriggeringScreenshot:
      case GlicFeature::kPdfSummarize:
      case GlicFeature::kSelectionInlineCue:
      case GlicFeature::kCaptureRegion:
      case GlicFeature::kFirstRunShowcase:
      case GlicFeature::kContextualCueing:
      case GlicFeature::kZeroStateSuggestions:
      case GlicFeature::kSkills:
      case GlicFeature::kGooglePageInvocation:
      case GlicFeature::kMarketingAutoOpen:
      case GlicFeature::kIndigoOpenGlic:
      case GlicFeature::kAutofill:
      case GlicFeature::kAiOverlay:
      case GlicFeature::kDynamicChromeTools:
      case GlicFeature::kPersonalContext:
      case GlicFeature::kTextSelectionContextMenu:
      case GlicFeature::kDrivePicker:
      case GlicFeature::kSmartSuggestionContextMenu:
      case GlicFeature::kGeminiAppsActivity:
      case GlicFeature::kGuestUrlPresetControls:
      case GlicFeature::kSelectionSmallChip:
      case GlicFeature::kWakeTransportSession:
        return false;
      case GlicFeature::kContextMenu:
        // Gemini Enterprise keeps the page context menu item, including its
        // kill switch, but not its consumer experiment arms.
        return base::FeatureList::IsEnabled(features::kGlicContextMenu);

      case GlicFeature::kActivityHub:
        return base::FeatureList::IsEnabled(features::kGeicActivityHub);
    }

    NOTREACHED();
  }

  GlicExperimentalTriggeringFeatureParams
  GetExperimentalTriggeringFeatureParams() const override {
    return {};
  }

  GlicPdfSummarizeFeatureParams GetPdfSummarizeFeatureParams() const override {
    return {};
  }

  GlicSelectionInlineCueFeatureParams GetSelectionInlineCueFeatureParams()
      const override {
    return {};
  }

  GlicSelectionSmallChipFeatureParams GetSelectionSmallChipFeatureParams()
      const override {
    return {};
  }

  GlicIndigoFeatureParams GetIndigoFeatureParams() const override { return {}; }

  GlicMarketingAutoOpenFeatureParams GetMarketingAutoOpenFeatureParams()
      const override {
    return {};
  }

  GlicTextSelectionContextMenuFeatureParams
  GetTextSelectionContextMenuFeatureParams() const override {
    return {};
  }

  GlicContextMenuFeatureParams GetContextMenuFeatureParams() const override {
    return {};
  }

  GlicNetworkWarmupFeatureParams GetNetworkWarmupFeatureParams()
      const override {
    return {};
  }

  // TODO(b/576365433): Enable `kGeicSsr` once the webapp supports it.
  bool SupportsSsr() const override {
    return base::FeatureList::IsEnabled(features::kGeicSsr);
  }

  // TODO(b/576365433): Enable FRE SSR for GEiC once the webapp supports it.
  bool SupportsFreSsr() const override { return false; }

  bool SupportsApiBundleResource() const override {
    return base::FeatureList::IsEnabled(features::kGeicApiBundleResource) ||
           base::FeatureList::IsEnabled(features::kGlicCic);
  }

  // Whether tabs created via `CreateTab()` or link clicks are auto-pinned as
  // shared tab context. Gated by `kGeicPinOnBind` for rollout parity with
  // consumer Gemini.
  bool PinOnBindEnabled() const override {
    return base::FeatureList::IsEnabled(features::kGeicPinOnBind);
  }

  bool RequiresExplicitConversationStatus() const override { return true; }

  bool CanSwitchToProvider(Profile& profile,
                           GlicProvider target) const override {
    return target == GlicProvider::kGemini &&
           geic::CanSwitchBetweenGeminiProviders(&profile);
  }

  int GetWebActuationStringId(WebActuationStringId key) const override {
    switch (key) {
      case WebActuationStringId::kSublabel:
        return IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_SUBLABEL;
      case WebActuationStringId::kSublabelLearnMoreAriaLabel:
        return IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_LEARN_MORE_ARIA_LABEL;
      case WebActuationStringId::kWhenOn1:
        return IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_WHEN_ON_1;
      case WebActuationStringId::kWhenOn2:
        return IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_WHEN_ON_2;
      case WebActuationStringId::kConsider1:
        return IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_CONSIDER_1;
      case WebActuationStringId::kConsider2:
        return IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_CONSIDER_2;
    }

    NOTREACHED();
  }

  GlicWebActuationOptionalSettings GetWebActuationOptionalSettings()
      const override {
    return {};
  }

  GURL GetWebActuationLearnMoreUrl() const override {
    return GURL(features::kGeicWebActuationToggleLearnMoreURL.Get());
  }

  std::string_view GetWebActuationAction(
      WebActuationAction action) const override {
    switch (action) {
      case WebActuationAction::kEnabled:
        return "Geic.Settings.WebActuation.Enabled";
      case WebActuationAction::kDisabled:
        return "Geic.Settings.WebActuation.Disabled";
      case WebActuationAction::kLearnMore:
        return "Settings.AiPage.Geic.WebActuationToggleLearnMoreClicked";
    }

    NOTREACHED();
  }

  // GeicSpec impl.
  const geic::GeicGuestUrl* GetGeicGuestUrl() const override {
    return base::OptionalToPtr(guest_url_);
  }

 private:
  bool IsSameOriginAsGuest(const GURL& url) const {
    return guest_url_ && url::Origin::Create(url).IsSameOriginWith(
                             url::Origin::Create(guest_url_->url()));
  }

  bool IsAllowedOrSameOriginGuestHost(const GURL& url,
                                      bool is_same_origin_as_guest) const {
    return geic::IsAllowedGeminiEnterpriseHost(url) ||
           geic::IsAllowedGeminiEnterprisePreProductionHost(url) ||
           is_same_origin_as_guest;
  }

  const std::optional<geic::GeicGuestUrl> guest_url_;
  const bool can_switch_between_gemini_providers_;
  const std::unique_ptr<GlicFreStore> fre_store_ =
      CreateGeminiEnterpriseFreStore();
};

}  // namespace

const GlicProviderSpec& GetGlicProviderSpec(Profile* profile) {
  if (profile) {
    return GlicProviderLatch::Get(*profile).GetSpec();
  }

  static base::NoDestructor<GeminiGlicProviderSpec> gemini_spec;
  return *gemini_spec;
}

std::unique_ptr<const GlicProviderSpec> CreateGlicProviderSpec(
    GlicProvider provider,
    GlicProviderInitOptions options) {
  switch (provider) {
    case GlicProvider::kGemini:
      return std::make_unique<GeminiGlicProviderSpec>(std::move(options));
    case GlicProvider::kGeminiEnterprise:
      return std::make_unique<GeminiEnterpriseGlicProviderSpec>(
          std::move(options));
  }
}

}  // namespace glic
