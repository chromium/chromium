// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/input_method/assistive_prefs.h"

#include <optional>
#include <string_view>

#include "ash/constants/ash_pref_names.h"
#include "base/strings/strcat.h"
#include "base/values.h"
#include "chrome/browser/ash/input_method/input_method_settings.h"
#include "chrome/browser/ash/input_method/input_method_settings_consts.h"
#include "components/prefs/scoped_user_pref_update.h"

namespace ash {
namespace input_method {

bool IsPredictiveWritingPrefEnabled(const PrefService& pref_service,
                                    std::string_view engine_id) {
  if (!IsPhysicalKeyboardPredictiveWritingAllowed(pref_service)) {
    return false;
  }
  const base::DictValue& input_method_settings =
      pref_service.GetDict(ash::prefs::kLanguageInputMethodSpecificSettings);
  std::optional<bool> predictive_writing_setting =
      input_method_settings.FindBoolByDottedPath(
          base::StrCat({engine_id, ".", kPkEnablePredictiveWritingPrefName}));
  // If no preference has been set yet by the user then we can assume the
  // default preference as enabled.
  return predictive_writing_setting.value_or(true);
}

bool IsDiacriticsOnLongpressPrefEnabled(PrefService* pref_service,
                                        std::string_view engine_id) {
  return pref_service->GetBoolean(ash::prefs::kLongPressDiacriticsEnabled);
}

int GetPrefValue(std::string_view pref_name, PrefService& pref_service) {
  ScopedDictPrefUpdate update(&pref_service,
                              prefs::kAssistiveInputFeatureSettings);
  auto value = update->FindInt(pref_name);
  if (!value.has_value()) {
    update->Set(pref_name, 0);
    return 0;
  }
  return *value;
}

void IncrementPrefValueUntilCapped(std::string_view pref_name,
                                   int max_value,
                                   PrefService& pref_service) {
  int value = GetPrefValue(pref_name, pref_service);
  if (value < max_value) {
    ScopedDictPrefUpdate update(&pref_service,
                                ash::prefs::kAssistiveInputFeatureSettings);
    update->Set(pref_name, value + 1);
  }
}

}  // namespace input_method
}  // namespace ash
