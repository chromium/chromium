// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_assistant_switcher.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/enterprise/browser_management/management_identity.h"
#include "chrome/browser/glic/common/glic_relaunch.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/glic_provider_switch_notice.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/prefs/pref_service.h"
#include "ui/base/l10n/l10n_util.h"

namespace glic {

namespace {

// LINT.IfChange(GlicAssistantTargetSuffix)
std::string_view GetAssistantTargetHistogramSuffix(
    mojom::AssistantTarget target) {
  switch (target) {
    case mojom::AssistantTarget::kUnknown:
      return "Unknown";
    case mojom::AssistantTarget::kGeminiConsumer:
      return "GeminiConsumer";
    case mojom::AssistantTarget::kGeminiEnterprise:
      return "GeminiEnterprise";
  }
  NOTREACHED();
}
// LINT.ThenChange(//chrome/browser/glic/host/glic.mojom:AssistantTarget,
// //tools/metrics/histograms/metadata/glic/histograms.xml:GlicAssistantTarget)

std::optional<GlicProvider> ToGlicProvider(mojom::AssistantTarget target) {
  switch (target) {
    case mojom::AssistantTarget::kUnknown:
      return std::nullopt;
    case mojom::AssistantTarget::kGeminiConsumer:
      return GlicProvider::kGemini;
    case mojom::AssistantTarget::kGeminiEnterprise:
      return GlicProvider::kGeminiEnterprise;
  }
  NOTREACHED();
}

}  // namespace

bool CanSwitchToAnyAssistant(Profile& profile) {
  return profile.GetPrefs() &&
         GlicEnabling::CanSwitchToEligibleProvider(&profile);
}

bool CanSwitchAssistant(Profile& profile, mojom::AssistantTarget target) {
  if (profile.IsOffTheRecord() || !profile.GetPrefs()) {
    return false;
  }
  const std::optional<GlicProvider> provider = ToGlicProvider(target);
  if (!provider) {
    return false;
  }
  // Don't offer a provider the profile couldn't use after the relaunch.
  return GetGlicProviderSpec(&profile).CanSwitchToProvider(profile,
                                                           *provider) &&
         GlicEnabling::IsEnabledForProvider(&profile, *provider);
}

void SwitchAssistant(
    Profile& profile,
    mojom::AssistantTarget target,
    base::OnceCallback<void(mojom::SwitchAssistantResponsePtr)> callback) {
  auto response = mojom::SwitchAssistantResponse::New(
      mojom::SwitchAssistantResult::kUnknown);
  if (target == mojom::AssistantTarget::kUnknown) {
    response->result = mojom::SwitchAssistantResult::kErrorInvalidTarget;
  } else if (!CanSwitchAssistant(profile, target)) {
    response->result = mojom::SwitchAssistantResult::kErrorNotAllowed;
  } else {
    switch (target) {
      case mojom::AssistantTarget::kGeminiConsumer:
        SwitchAssistantSelection(profile, prefs::AssistantSelection::kConsumer);
        break;
      case mojom::AssistantTarget::kGeminiEnterprise:
        SwitchAssistantSelection(profile,
                                 prefs::AssistantSelection::kEnterprise);
        break;
      case mojom::AssistantTarget::kUnknown:
        NOTREACHED();
    }
    response->result = mojom::SwitchAssistantResult::kSuccess;
  }

  DVLOG(1) << "[glic] SwitchAssistant target=" << target
           << " result=" << response->result;
  GlicMetricReporter(&profile).RecordEnumeration(
      base::StrCat({"SwitchAssistant.Result.",
                    GetAssistantTargetHistogramSuffix(target)}),
      response->result);

  const bool should_relaunch =
      (response->result == mojom::SwitchAssistantResult::kSuccess);
  std::move(callback).Run(std::move(response));

  if (should_relaunch) {
    RestartBrowserNow();
  }
}

void MaybeRelaunchForProviderChange(Profile* profile) {
  if (GlicEnabling::GetPendingProviderChange(profile) ==
      GlicProviderChange::kNone) {
    return;
  }

  base::RecordAction(
      base::UserMetricsAction("Glic.ProviderChange.RelaunchClicked"));
  // Only `profile` is marked: other profiles that pick up a provider change
  // from this relaunch didn't see the prompt, so they still get the notice.
  RecordUserInitiatedProviderSwitch(*profile);
  RestartBrowserNow();
}

namespace {

// Whether `profile` can be in the assistant choice at all. The relaunch prompt
// after the user chooses needs `kGeicProviderChangePrompt`.
bool IsAssistantChoiceEnabled(Profile& profile) {
  return base::FeatureList::IsEnabled(
             features::kGeicSidePanelAssistantChoice) &&
         base::FeatureList::IsEnabled(features::kGeicProviderChangePrompt) &&
         !profile.IsOffTheRecord() && profile.GetPrefs();
}

// Whether to ask the user whether to switch to Gemini Enterprise: `profile`
// hasn't chosen a provider yet and can switch between Gemini providers.
bool ShouldShowAssistantChoicePrompt(Profile& profile) {
  if (!IsAssistantChoiceEnabled(profile)) {
    return false;
  }
  // `kAuto` means the user hasn't chosen a provider. Any switch-eligible
  // profile can choose, whichever provider it's latched to.
  return profile.GetPrefs()->GetInteger(prefs::kGlicAssistantSelection) ==
             std::to_underlying(prefs::AssistantSelection::kAuto) &&
         CanSwitchToAnyAssistant(profile);
}

}  // namespace

AssistantChoiceState GetAssistantChoiceState(Profile& profile) {
  if (!IsAssistantChoiceEnabled(profile)) {
    return AssistantChoiceState::kNone;
  }
  if (ShouldShowAssistantChoicePrompt(profile)) {
    return AssistantChoiceState::kPrompt;
  }
  // The user chose the provider they aren't latched to, and a relaunch would
  // latch it.
  const int selection =
      profile.GetPrefs()->GetInteger(prefs::kGlicAssistantSelection);
  const GlicProviderChange pending_change =
      GlicEnabling::GetPendingProviderChange(&profile);
  if (selection == std::to_underlying(prefs::AssistantSelection::kEnterprise) &&
      CanSwitchAssistant(profile, mojom::AssistantTarget::kGeminiEnterprise) &&
      pending_change == GlicProviderChange::kGeminiToGeic) {
    return AssistantChoiceState::kRelaunchToGeminiEnterprise;
  }
  if (selection == std::to_underlying(prefs::AssistantSelection::kConsumer) &&
      CanSwitchAssistant(profile, mojom::AssistantTarget::kGeminiConsumer) &&
      pending_change == GlicProviderChange::kGeicToGemini) {
    return AssistantChoiceState::kRelaunchToGemini;
  }
  return AssistantChoiceState::kNone;
}

void AcceptAssistantChoice(Profile& profile) {
  if (ShouldShowAssistantChoicePrompt(profile)) {
    base::RecordAction(
        base::UserMetricsAction("Glic.AssistantChoice.SwitchClicked"));
    SwitchAssistantSelection(profile, prefs::AssistantSelection::kEnterprise);
  }
}

void DeclineAssistantChoice(Profile& profile) {
  if (ShouldShowAssistantChoicePrompt(profile)) {
    base::RecordAction(
        base::UserMetricsAction("Glic.AssistantChoice.NotNowClicked"));
    SwitchAssistantSelection(profile, prefs::AssistantSelection::kConsumer);
  }
}

std::u16string GetAssistantChoiceDescription() {
  // Uses the device manager identity (falling back to "your organization" on
  // unmanaged devices) to match the Settings switcher.
  const std::optional<std::string> device_manager = GetDeviceManagerIdentity();
  return l10n_util::GetStringFUTF16(
      IDS_GLIC_PROVIDER_SWITCH_CHOICE_GEIC_AVAILABLE_BODY_1,
      device_manager && !device_manager->empty()
          ? base::UTF8ToUTF16(*device_manager)
          : l10n_util::GetStringUTF16(
                IDS_SETTINGS_GEIC_DEFAULT_MANAGEMENT_DOMAIN));
}

}  // namespace glic
