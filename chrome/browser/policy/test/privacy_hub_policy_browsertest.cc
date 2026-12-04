// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/constants/ash_pref_names.h"
#include "ash/constants/geolocation_access_level.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chromeos/ash/components/geolocation/system_location_provider.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy {

using PrivacyHubPolicyTest = PolicyTest;

IN_PROC_BROWSER_TEST_F(PrivacyHubPolicyTest, CheckDefault) {
  const PrefService* const prefs = browser()->GetProfile()->GetPrefs();
  EXPECT_FALSE(
      prefs->IsManagedPreference(ash::prefs::kUserGeolocationAccessLevel));
  EXPECT_EQ(static_cast<int>(ash::GeolocationAccessLevel::kAllowed),
            prefs->GetInteger(ash::prefs::kUserGeolocationAccessLevel));
  EXPECT_EQ(
      ash::GeolocationAccessLevel::kAllowed,
      ash::SystemLocationProvider::GetInstance()->GetGeolocationAccessLevel());
}

}  // namespace policy
