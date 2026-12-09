// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/policy/default_sensors_setting_policy_handler.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/feature_list.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/policy/core/browser/configuration_policy_pref_store.h"
#include "components/policy/core/browser/configuration_policy_pref_store_test.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_value_map.h"
#include "services/device/public/cpp/device_features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy {

struct DefaultSensorsSettingTestCase {
  bool feature_enabled;
  std::optional<ContentSetting> input_policy;
  std::optional<ContentSetting> expected_pref;
};

class DefaultSensorsSettingPolicyHandlerTest
    : public ConfigurationPolicyPrefStoreTest,
      public testing::WithParamInterface<DefaultSensorsSettingTestCase> {
 public:
  DefaultSensorsSettingPolicyHandlerTest() {
    scoped_feature_list_.InitWithFeatureState(
        features::kSensorsAllowAskBlockPermissionModel,
        GetParam().feature_enabled);
  }

 protected:
  void SetUp() override {
    handler_list_.AddHandler(
        std::make_unique<DefaultSensorsSettingPolicyHandler>());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(DefaultSensorsSettingPolicyHandlerTest, TranslatePolicy) {
  PolicyMap values;
  if (GetParam().input_policy.has_value()) {
    values.Set(key::kDefaultSensorsSetting, POLICY_LEVEL_MANDATORY,
               POLICY_SCOPE_MACHINE, POLICY_SOURCE_CLOUD,
               base::Value(GetParam().input_policy.value()), nullptr);
  }
  UpdateProviderPolicy(values);

  const base::Value* value = nullptr;
  if (GetParam().expected_pref.has_value()) {
    ASSERT_TRUE(store_->GetValue(prefs::kManagedDefaultSensorsSetting, &value));
    EXPECT_EQ(GetParam().expected_pref.value(), value->GetInt());
  } else {
    EXPECT_FALSE(
        store_->GetValue(prefs::kManagedDefaultSensorsSetting, &value));
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    DefaultSensorsSettingPolicyHandlerTest,
    testing::Values(
        // Flag OFF: Ask (3) falls back to Allow (1).
        DefaultSensorsSettingTestCase{/*feature_enabled=*/false,
                                      CONTENT_SETTING_ALLOW,
                                      CONTENT_SETTING_ALLOW},
        DefaultSensorsSettingTestCase{/*feature_enabled=*/false,
                                      CONTENT_SETTING_BLOCK,
                                      CONTENT_SETTING_BLOCK},
        DefaultSensorsSettingTestCase{/*feature_enabled=*/false,
                                      CONTENT_SETTING_ASK,
                                      CONTENT_SETTING_ALLOW},

        // Flag ON: Ask (3) remains Ask (3).
        DefaultSensorsSettingTestCase{/*feature_enabled=*/true,
                                      CONTENT_SETTING_ALLOW,
                                      CONTENT_SETTING_ALLOW},
        DefaultSensorsSettingTestCase{/*feature_enabled=*/true,
                                      CONTENT_SETTING_BLOCK,
                                      CONTENT_SETTING_BLOCK},
        DefaultSensorsSettingTestCase{/*feature_enabled=*/true,
                                      CONTENT_SETTING_ASK, CONTENT_SETTING_ASK},

        // Unset policy.
        DefaultSensorsSettingTestCase{/*feature_enabled=*/true, std::nullopt,
                                      std::nullopt},
        DefaultSensorsSettingTestCase{/*feature_enabled=*/false, std::nullopt,
                                      std::nullopt}));

// The handler can run during early browser startup, before the FeatureList
// singleton exists; Ask (3) must then fall back to Allow (1) instead of
// crashing. See https://crbug.com/525409687.
TEST(DefaultSensorsSettingPolicyHandlerNoFeatureListTest, AskFallsBackToAllow) {
  std::unique_ptr<base::FeatureList> feature_list =
      base::FeatureList::ClearInstanceForTesting();

  DefaultSensorsSettingPolicyHandler handler;
  PolicyMap values;
  values.Set(key::kDefaultSensorsSetting, POLICY_LEVEL_MANDATORY,
             POLICY_SCOPE_MACHINE, POLICY_SOURCE_CLOUD,
             base::Value(CONTENT_SETTING_ASK), nullptr);
  PrefValueMap prefs;
  handler.ApplyPolicySettings(values, &prefs);

  base::FeatureList::RestoreInstanceForTesting(std::move(feature_list));

  int value = 0;
  ASSERT_TRUE(prefs.GetInteger(prefs::kManagedDefaultSensorsSetting, &value));
  EXPECT_EQ(CONTENT_SETTING_ALLOW, value);
}

}  // namespace policy
