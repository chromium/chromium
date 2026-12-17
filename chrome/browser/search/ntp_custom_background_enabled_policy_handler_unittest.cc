// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/search/ntp_custom_background_enabled_policy_handler.h"

#include <utility>

#include "base/values.h"
#include "chrome/common/pref_names.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_value_map.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

class TestNtpCustomBackgroundEnabledPolicyHandler
    : public NtpCustomBackgroundEnabledPolicyHandler {
 public:
  using NtpCustomBackgroundEnabledPolicyHandler::ApplyPolicySettings;
};

class NtpCustomBackgroundEnabledPolicyHandlerTest : public testing::Test {
 protected:
  void SetPolicy(base::Value value) {
    policies_.Set(policy::key::kNTPCustomBackgroundEnabled,
                  policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                  policy::POLICY_SOURCE_CLOUD, std::move(value), nullptr);
  }

  bool PrefWasSet() {
    const base::Value* value = nullptr;
    return prefs_.GetValue(prefs::kNtpCustomBackgroundDict, &value);
  }

  TestNtpCustomBackgroundEnabledPolicyHandler handler_;
  policy::PolicyMap policies_;
  PrefValueMap prefs_;
};

TEST_F(NtpCustomBackgroundEnabledPolicyHandlerTest, PolicyNotSet) {
  handler_.ApplyPolicySettings(policies_, &prefs_);
  EXPECT_FALSE(PrefWasSet());
}

TEST_F(NtpCustomBackgroundEnabledPolicyHandlerTest, PolicyEnabled) {
  // An enabled policy does not touch the user's custom background.
  SetPolicy(base::Value(true));
  handler_.ApplyPolicySettings(policies_, &prefs_);
  EXPECT_FALSE(PrefWasSet());
}

TEST_F(NtpCustomBackgroundEnabledPolicyHandlerTest, PolicyDisabled) {
  // A disabled policy forces the custom background dict to empty.
  SetPolicy(base::Value(false));
  handler_.ApplyPolicySettings(policies_, &prefs_);
  const base::Value* value = nullptr;
  ASSERT_TRUE(prefs_.GetValue(prefs::kNtpCustomBackgroundDict, &value));
  EXPECT_TRUE(value->is_dict());
  EXPECT_TRUE(value->GetDict().empty());
}

}  // namespace
