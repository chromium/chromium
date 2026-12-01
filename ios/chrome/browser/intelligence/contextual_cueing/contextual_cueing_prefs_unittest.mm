// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_prefs.h"

#import "base/values.h"
#import "components/optimization_guide/core/feature_registry/feature_registration.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/testing_pref_service.h"
#import "testing/platform_test.h"

namespace contextual_cueing {

class ContextualCueingPrefsTest : public PlatformTest {
 protected:
  ContextualCueingPrefsTest() {
    pref_service_.registry()->RegisterIntegerPref(
        optimization_guide::prefs::kChromeSuggestionsSettings,
        static_cast<int>(optimization_guide::prefs::
                             ChromeSuggestionsSettingsPolicyState::kEnabled));
  }

  TestingPrefServiceSimple pref_service_;
};

// Tests that Chrome suggestions are allowed when the
// `ChromeSuggestionsSettings` policy is unset or explicitly enabled.
TEST_F(ContextualCueingPrefsTest, AllowedWhenPolicyUnsetOrEnabled) {
  EXPECT_TRUE(ChromeSuggestionsAllowedByPolicy(&pref_service_));

  pref_service_.SetManagedPref(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      base::Value(static_cast<int>(
          optimization_guide::prefs::ChromeSuggestionsSettingsPolicyState::
              kEnabled)));
  EXPECT_TRUE(ChromeSuggestionsAllowedByPolicy(&pref_service_));
}

// Tests that Chrome suggestions are not allowed when the
// `ChromeSuggestionsSettings` policy disables them.
TEST_F(ContextualCueingPrefsTest, NotAllowedWhenPolicyDisabled) {
  pref_service_.SetManagedPref(
      optimization_guide::prefs::kChromeSuggestionsSettings,
      base::Value(static_cast<int>(
          optimization_guide::prefs::ChromeSuggestionsSettingsPolicyState::
              kDisabled)));
  EXPECT_FALSE(ChromeSuggestionsAllowedByPolicy(&pref_service_));
}

}  // namespace contextual_cueing
