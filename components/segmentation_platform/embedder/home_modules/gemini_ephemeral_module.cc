// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/segmentation_platform/embedder/home_modules/gemini_ephemeral_module.h"

#include <optional>
#include <string>

#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/segmentation_platform/embedder/home_modules/ephemeral_module_utils.h"
#include "components/segmentation_platform/embedder/home_modules/tips_manager/constants.h"
#include "components/segmentation_platform/internal/metadata/feature_query.h"
#include "components/segmentation_platform/public/features.h"

namespace segmentation_platform::home_modules {

namespace {

// Impression counter for the Gemini ephemeral module.
constexpr char kGeminiEphemeralModuleImpressionCounterPref[] =
    "ephemeral_pref_counter.gemini_ephemeral_module_counter";

// Interaction flag for the Gemini ephemeral module.
constexpr char kGeminiEphemeralModuleInteractedPref[] =
    "ephemeral_pref_interacted.gemini_ephemeral_module_interacted";

// Signals that must all evaluate to true (`> 0`) for `GeminiEphemeralModule` to
// be shown.
constexpr auto kRequiredSignals = base::MakeFixedFlatSet<std::string_view>({
    segmentation_platform::kGeminiLocationEligible,
    segmentation_platform::kGeminiAccountAndPolicyEligible,
    segmentation_platform::kGeminiNotUsedRecently,
    segmentation_platform::kAIModeNotUsedRecently,
});

// Signals that, if any evaluate to true (`> 0`), prevent
// `GeminiEphemeralModule` from being shown.
constexpr auto kDisqualifyingSignals =
    base::MakeFixedFlatSet<std::string_view>({
        segmentation_platform::kIsNewUser,
    });

}  // namespace

// static
void GeminiEphemeralModule::RegisterProfilePrefs(PrefRegistrySimple* registry) {
  registry->RegisterIntegerPref(kGeminiEphemeralModuleImpressionCounterPref, 0);
  registry->RegisterBooleanPref(kGeminiEphemeralModuleInteractedPref, false);
}

// static
void GeminiEphemeralModule::ClearProfilePrefs(PrefService* profile_prefs) {
  profile_prefs->ClearPref(kGeminiEphemeralModuleImpressionCounterPref);
  profile_prefs->ClearPref(kGeminiEphemeralModuleInteractedPref);
}

// static
bool GeminiEphemeralModule::IsModuleLabel(std::string_view label) {
  return label == kGeminiEphemeralModule;
}

// static
bool GeminiEphemeralModule::IsEnabled(PrefService* profile_prefs) {
  std::optional<CardSelectionInfo::ShowResult> forced_result =
      GetForcedEphemeralModuleShowResult();

  // If forced to show/hide and the module label matches this module, return
  // true/false accordingly.
  if (forced_result.has_value() &&
      forced_result.value().result_label.has_value() &&
      GeminiEphemeralModule::IsModuleLabel(
          forced_result.value().result_label.value())) {
    return forced_result.value().position != EphemeralHomeModuleRank::kNotShown;
  }

  bool has_been_interacted_with =
      profile_prefs->GetBoolean(kGeminiEphemeralModuleInteractedPref);
  int impression_count =
      profile_prefs->GetInteger(kGeminiEphemeralModuleImpressionCounterPref);

  // Check interaction state and the impression cap before the feature flag to
  // avoid triggering Finch trial exposure for ineligible profiles.
  return !has_been_interacted_with &&
         impression_count < kTipsEphemeralCardModuleMaxImpressionCount &&
         base::FeatureList::IsEnabled(features::kMagicStackGeminiTipIos);
}

void GeminiEphemeralModule::OnShow(PrefService* profile_prefs,
                                   PrefService* local_state) {
  int freshness_impression_count =
      profile_prefs->GetInteger(kGeminiEphemeralModuleImpressionCounterPref);

  profile_prefs->SetInteger(kGeminiEphemeralModuleImpressionCounterPref,
                            freshness_impression_count + 1);
}

void GeminiEphemeralModule::OnInteract(PrefService* profile_prefs,
                                       PrefService* local_state) {
  profile_prefs->SetBoolean(kGeminiEphemeralModuleInteractedPref, true);
}

std::map<SignalKey, FeatureQuery> GeminiEphemeralModule::GetInputs() {
  return {
      {segmentation_platform::kIsNewUser,
       CreateFeatureQueryFromCustomInputName(
           segmentation_platform::kIsNewUser)},
      {segmentation_platform::kGeminiLocationEligible,
       CreateFeatureQueryFromCustomInputName(
           segmentation_platform::kGeminiLocationEligible)},
      {segmentation_platform::kGeminiAccountAndPolicyEligible,
       CreateFeatureQueryFromCustomInputName(
           segmentation_platform::kGeminiAccountAndPolicyEligible)},
      {segmentation_platform::kGeminiNotUsedRecently,
       CreateFeatureQueryFromCustomInputName(
           segmentation_platform::kGeminiNotUsedRecently)},
      {segmentation_platform::kAIModeNotUsedRecently,
       CreateFeatureQueryFromCustomInputName(
           segmentation_platform::kAIModeNotUsedRecently)},
  };
}

CardSelectionInfo::ShowResult GeminiEphemeralModule::ComputeCardResult(
    const CardSelectionSignals& signals) const {
  std::optional<CardSelectionInfo::ShowResult> forced_result =
      GetForcedEphemeralModuleShowResult();

  if (forced_result.has_value() &&
      forced_result.value().result_label.has_value() &&
      GeminiEphemeralModule::IsModuleLabel(
          forced_result.value().result_label.value())) {
    return forced_result.value();
  }

  bool has_been_interacted_with =
      profile_prefs_->GetBoolean(kGeminiEphemeralModuleInteractedPref);
  int impression_count =
      profile_prefs_->GetInteger(kGeminiEphemeralModuleImpressionCounterPref);

  if (has_been_interacted_with ||
      impression_count >= kTipsEphemeralCardModuleMaxImpressionCount) {
    return CardSelectionInfo::ShowResult(EphemeralHomeModuleRank::kNotShown);
  }

  for (const auto& signal : kRequiredSignals) {
    std::optional<float> result = signals.GetSignal(std::string(signal));

    if (!result.has_value() || result.value() <= 0) {
      return ShowResult(EphemeralHomeModuleRank::kNotShown);
    }
  }

  // Fail closed when a disqualifying signal is missing so brand-new users do
  // not see the tip if signal computation fails.
  for (const auto& signal : kDisqualifyingSignals) {
    std::optional<float> result = signals.GetSignal(std::string(signal));

    if (!result.has_value() || result.value() > 0) {
      return ShowResult(EphemeralHomeModuleRank::kNotShown);
    }
  }

  return ShowResult(EphemeralHomeModuleRank::kTop, kGeminiEphemeralModule);
}

}  // namespace segmentation_platform::home_modules
