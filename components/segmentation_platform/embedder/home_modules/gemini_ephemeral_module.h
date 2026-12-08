// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEGMENTATION_PLATFORM_EMBEDDER_HOME_MODULES_GEMINI_EPHEMERAL_MODULE_H_
#define COMPONENTS_SEGMENTATION_PLATFORM_EMBEDDER_HOME_MODULES_GEMINI_EPHEMERAL_MODULE_H_

#include <map>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "components/segmentation_platform/embedder/home_modules/card_selection_info.h"
#include "components/segmentation_platform/embedder/home_modules/card_selection_signals.h"
#include "components/segmentation_platform/embedder/home_modules/constants.h"
#include "components/segmentation_platform/internal/metadata/feature_query.h"

class PrefRegistrySimple;
class PrefService;

namespace segmentation_platform::home_modules {

// `GeminiEphemeralModule` is an ephemeral Magic Stack module representing the
// Gemini tip. It determines whether the module should be shown to the user
// based on eligibility/recency signals, impression cap, and interaction
// history.
class GeminiEphemeralModule : public CardSelectionInfo {
 public:
  // Constructs a `GeminiEphemeralModule` backed by `profile_prefs`.
  explicit GeminiEphemeralModule(PrefService* profile_prefs)
      : CardSelectionInfo(kGeminiEphemeralModule),
        profile_prefs_(profile_prefs) {}
  ~GeminiEphemeralModule() override = default;

  // Registers the profile prefs used to track impressions and interactions for
  // `GeminiEphemeralModule`.
  static void RegisterProfilePrefs(PrefRegistrySimple* registry);

  // Clears the profile prefs for `GeminiEphemeralModule`.
  static void ClearProfilePrefs(PrefService* profile_prefs);

  // Returns `true` if `label` corresponds to `GeminiEphemeralModule`.
  static bool IsModuleLabel(std::string_view label);

  // Returns `true` if `GeminiEphemeralModule` should be enabled based on forced
  // overrides, interaction state, impression cap, and feature flag state.
  static bool IsEnabled(PrefService* profile_prefs);

  // `CardSelectionInfo` overrides:
  std::map<SignalKey, FeatureQuery> GetInputs() override;
  ShowResult ComputeCardResult(
      const CardSelectionSignals& signals) const override;
  void OnShow(PrefService* profile_prefs, PrefService* local_state) override;
  void OnInteract(PrefService* profile_prefs,
                  PrefService* local_state) override;

 private:
  // Non-owning pointer to the profile prefs used to check impression count and
  // interaction state.
  raw_ptr<PrefService> profile_prefs_ = nullptr;
};

}  // namespace segmentation_platform::home_modules

#endif  // COMPONENTS_SEGMENTATION_PLATFORM_EMBEDDER_HOME_MODULES_GEMINI_EPHEMERAL_MODULE_H_
