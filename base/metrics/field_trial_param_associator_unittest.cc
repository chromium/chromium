// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/field_trial_param_associator.h"

#include <optional>
#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_params.h"
#include "base/test/mock_entropy_provider.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {

namespace {

scoped_refptr<FieldTrial> CreateFieldTrial(
    const std::string& trial_name,
    int total_probability,
    const std::string& default_group_name) {
  MockEntropyProvider entropy_provider(0.9);
  return FieldTrialList::FactoryGetFieldTrial(
      trial_name, total_probability, default_group_name, entropy_provider);
}

}  // namespace

class FieldTrialParamAssociatorTest : public testing::Test {
 public:
  FieldTrialParamAssociatorTest() {
    scoped_feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  }

  FieldTrialParamAssociatorTest(const FieldTrialParamAssociatorTest&) = delete;
  FieldTrialParamAssociatorTest& operator=(
      const FieldTrialParamAssociatorTest&) = delete;

  ~FieldTrialParamAssociatorTest() override {
    FieldTrialParamAssociator::GetInstance()->ClearAllParamsForTesting();
  }

 private:
  test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(FieldTrialParamAssociatorTest,
       GetFieldTrialParamValue_MultipleParamsEmptyAndMissing) {
  auto* associator = FieldTrialParamAssociator::GetInstance();
  ASSERT_TRUE(associator->AssociateFieldTrialParams(
      "MultiParamTrial", "GroupA", {{"a", "1"}, {"b", ""}, {"c", "three"}}));
  ASSERT_TRUE(associator->AssociateFieldTrialParams("MultiParamTrial", "GroupB",
                                                    {{"a", "other"}}));

  scoped_refptr<FieldTrial> trial =
      FieldTrialList::CreateFieldTrial("MultiParamTrial", "GroupA");
  ASSERT_TRUE(trial);

  EXPECT_EQ(std::optional<std::string>("1"),
            associator->GetFieldTrialParamValue(trial.get(), "a"));
  EXPECT_EQ(std::optional<std::string>(""),
            associator->GetFieldTrialParamValue(trial.get(), "b"));
  EXPECT_EQ(std::optional<std::string>("three"),
            associator->GetFieldTrialParamValue(trial.get(), "c"));
  EXPECT_EQ(std::nullopt,
            associator->GetFieldTrialParamValue(trial.get(), "missing"));
  EXPECT_EQ(std::nullopt, associator->GetFieldTrialParamValue(nullptr, "a"));

  // Verify GetFieldTrialParamsWithoutFallback overwrites existing map contents
  // on hit and leaves them untouched on miss.
  FieldTrialParams params = {{"stale", "value"}};
  EXPECT_TRUE(associator->GetFieldTrialParamsWithoutFallback(
      "MultiParamTrial", "GroupA", &params));
  EXPECT_EQ(FieldTrialParams({{"a", "1"}, {"b", ""}, {"c", "three"}}), params);

  FieldTrialParams untouched = {{"sentinel", "keep"}};
  EXPECT_FALSE(associator->GetFieldTrialParamsWithoutFallback(
      "MissingTrial", "GroupA", &untouched));
  EXPECT_EQ(FieldTrialParams({{"sentinel", "keep"}}), untouched);
}

TEST_F(FieldTrialParamAssociatorTest,
       AssociateFieldTrialParams_EmptyMapEmptyKeyAndNonSso) {
  auto* associator = FieldTrialParamAssociator::GetInstance();

  // Empty map association succeeds and returns empty params on retrieval.
  ASSERT_TRUE(
      associator->AssociateFieldTrialParams("EmptyMapTrial", "Group", {}));
  scoped_refptr<FieldTrial> empty_trial =
      FieldTrialList::CreateFieldTrial("EmptyMapTrial", "Group");
  ASSERT_TRUE(empty_trial);
  FieldTrialParams out = {{"stale", "value"}};
  EXPECT_TRUE(associator->GetFieldTrialParamsWithoutFallback("EmptyMapTrial",
                                                             "Group", &out));
  EXPECT_TRUE(out.empty());
  EXPECT_EQ(std::nullopt,
            associator->GetFieldTrialParamValue(empty_trial.get(), "any"));

  // Empty key and non-SSO (>22 byte) keys/values survive std::map extraction.
  const std::string long_key(64, 'k');
  const std::string long_val(64, 'v');
  ASSERT_TRUE(associator->AssociateFieldTrialParams(
      "LongParamTrial", "Group",
      {{"", "empty_key_value"}, {long_key, long_val}}));
  scoped_refptr<FieldTrial> long_trial =
      FieldTrialList::CreateFieldTrial("LongParamTrial", "Group");
  ASSERT_TRUE(long_trial);
  EXPECT_EQ(std::optional<std::string>("empty_key_value"),
            associator->GetFieldTrialParamValue(long_trial.get(), ""));
  EXPECT_EQ(std::optional<std::string>(long_val),
            associator->GetFieldTrialParamValue(long_trial.get(), long_key));
}

TEST_F(FieldTrialParamAssociatorTest, GetFieldTrialParamValue_ActivatesTrial) {
  auto* associator = FieldTrialParamAssociator::GetInstance();

  const std::string no_params_trial_name = "AssociatorActivatesNoParams";
  scoped_refptr<FieldTrial> no_params_trial =
      CreateFieldTrial(no_params_trial_name, 100, "Default");
  ASSERT_FALSE(FieldTrialList::IsTrialActive(no_params_trial_name));
  EXPECT_EQ(std::nullopt,
            associator->GetFieldTrialParamValue(no_params_trial.get(), "x"));
  EXPECT_TRUE(FieldTrialList::IsTrialActive(no_params_trial_name));

  const std::string with_params_trial_name = "AssociatorActivatesWithParams";
  ASSERT_TRUE(associator->AssociateFieldTrialParams(with_params_trial_name,
                                                    "Default", {{"x", "42"}}));
  scoped_refptr<FieldTrial> with_params_trial =
      CreateFieldTrial(with_params_trial_name, 100, "Default");
  ASSERT_FALSE(FieldTrialList::IsTrialActive(with_params_trial_name));
  EXPECT_EQ(std::optional<std::string>("42"),
            associator->GetFieldTrialParamValue(with_params_trial.get(), "x"));
  EXPECT_TRUE(FieldTrialList::IsTrialActive(with_params_trial_name));
}

TEST_F(FieldTrialParamAssociatorTest,
       ClearParamsForTesting_RemovesOnlyTargetGroup) {
  auto* associator = FieldTrialParamAssociator::GetInstance();
  ASSERT_TRUE(associator->AssociateFieldTrialParams("ClearTrial", "GroupA",
                                                    {{"a", "1"}}));
  ASSERT_TRUE(associator->AssociateFieldTrialParams("ClearTrial", "GroupB",
                                                    {{"a", "2"}}));

  associator->ClearParamsForTesting("ClearTrial", "GroupA");
  associator->ClearParamsForTesting("ClearTrial", "MissingGroup");

  FieldTrialParams params;
  EXPECT_FALSE(associator->GetFieldTrialParamsWithoutFallback(
      "ClearTrial", "GroupA", &params));
  EXPECT_TRUE(associator->GetFieldTrialParamsWithoutFallback(
      "ClearTrial", "GroupB", &params));
  EXPECT_EQ(FieldTrialParams({{"a", "2"}}), params);
}

}  // namespace base
