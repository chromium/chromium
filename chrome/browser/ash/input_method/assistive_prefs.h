// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_INPUT_METHOD_ASSISTIVE_PREFS_H_
#define CHROME_BROWSER_ASH_INPUT_METHOD_ASSISTIVE_PREFS_H_

#include <string_view>

#include "components/prefs/pref_service.h"

namespace ash {
namespace input_method {

bool IsPredictiveWritingPrefEnabled(const PrefService& pref_service,
                                    std::string_view engine_id);

bool IsDiacriticsOnLongpressPrefEnabled(PrefService* pref_service,
                                        std::string_view engine_id);

int GetPrefValue(std::string_view pref_name, PrefService& pref_service);

// Increment int value for the given pref_name by 1 every time the function is
// called. The function has no effect after the int value becomes equal to the
// max_value.
void IncrementPrefValueUntilCapped(std::string_view pref_name,
                                   int max_value,
                                   PrefService& pref_service);

}  // namespace input_method
}  // namespace ash

#endif  // CHROME_BROWSER_ASH_INPUT_METHOD_ASSISTIVE_PREFS_H_
