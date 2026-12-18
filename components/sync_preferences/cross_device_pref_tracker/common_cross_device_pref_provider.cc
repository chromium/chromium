// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_preferences/cross_device_pref_tracker/common_cross_device_pref_provider.h"

#include <string_view>

#include "base/containers/fixed_flat_set.h"
#include "base/containers/span.h"
#include "components/commerce/core/pref_names.h"
#include "components/ntp_tiles/pref_names.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/safety_check/safety_check_pref_names.h"

namespace sync_preferences {

CommonCrossDevicePrefProvider::CommonCrossDevicePrefProvider() = default;
CommonCrossDevicePrefProvider::~CommonCrossDevicePrefProvider() = default;

base::span<const std::string_view>
CommonCrossDevicePrefProvider::GetProfilePrefs() const {
  static constexpr auto kProfilePrefs =
      base::MakeFixedFlatSet<std::string_view>({
          // go/keep-sorted start
          commerce::kPriceTrackingHomeModuleEnabled,
          ntp_tiles::prefs::kMagicStackHomeModuleEnabled,
          ntp_tiles::prefs::kMostVisitedHomeModuleEnabled,
          ntp_tiles::prefs::kTabResumptionHomeModuleEnabled,
          ntp_tiles::prefs::kTipsHomeModuleEnabled,
          safety_check::prefs::kSafetyCheckHomeModuleEnabled,
          // go/keep-sorted end
      });
  return kProfilePrefs;
}

// These prefs should be the tracked prefs, not the ones prefixed with
// `cross_device.`
base::span<const std::string_view>
CommonCrossDevicePrefProvider::GetLocalStatePrefs() const {
  static constexpr auto kLocalStatePrefs =
      base::MakeFixedFlatSet<std::string_view>(
          {omnibox::kIsOmniboxInBottomPosition});
  return kLocalStatePrefs;
}

}  // namespace sync_preferences
