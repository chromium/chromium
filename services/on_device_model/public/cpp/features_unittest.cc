// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/public/cpp/features.h"

#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace on_device_model::features {
namespace {

TEST(OnDeviceModelFeaturesTest, ConversationBackendEnabledByDefault) {
  EXPECT_TRUE(IsConversationBackendEnabled());
  EXPECT_EQ(kOnDeviceModelConversationModel.Get(), ConversationModel::kAll);
}

TEST(OnDeviceModelFeaturesTest, ConversationBackendDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kOnDeviceModelConversationBackend);
  EXPECT_FALSE(IsConversationBackendEnabled());
}

TEST(OnDeviceModelFeaturesTest, ConversationBackendDefaultAll) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kOnDeviceModelConversationBackend);
  EXPECT_EQ(kOnDeviceModelConversationModel.Get(), ConversationModel::kAll);
  EXPECT_TRUE(IsConversationBackendEnabled());
}

TEST(OnDeviceModelFeaturesTest, ConversationBackendAllWithGemma4) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kOnDeviceModelConversationBackend, {{"model", "all"}}},
       {kAIApiFoundationalModel, {{"model_version", "v4"}}}},
      {});
  EXPECT_EQ(kOnDeviceModelConversationModel.Get(), ConversationModel::kAll);
  EXPECT_TRUE(IsConversationBackendEnabled());
}

TEST(OnDeviceModelFeaturesTest, ConversationBackendLegacy) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kOnDeviceModelConversationBackend, {{"model", "legacy"}});
    EXPECT_EQ(kOnDeviceModelConversationModel.Get(),
              ConversationModel::kLegacy);
    EXPECT_TRUE(IsConversationBackendEnabled());
  }
  {
    // Enabling kAIApiFoundationalModel without model_version=v4 is not Gemma 4.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kOnDeviceModelConversationBackend, {{"model", "legacy"}}},
         {kAIApiFoundationalModel, {}}},
        {});
    EXPECT_TRUE(IsConversationBackendEnabled());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kOnDeviceModelConversationBackend, {{"model", "legacy"}}},
         {kAIApiFoundationalModel, {{"model_version", "v4"}}}},
        {});
    EXPECT_FALSE(IsConversationBackendEnabled());
  }
}

TEST(OnDeviceModelFeaturesTest, ConversationBackendGemma4) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kOnDeviceModelConversationBackend, {{"model", "gemma4"}});
    EXPECT_EQ(kOnDeviceModelConversationModel.Get(),
              ConversationModel::kGemma4);
    EXPECT_FALSE(IsConversationBackendEnabled());
  }
  {
    // Enabling kAIApiFoundationalModel without model_version=v4 is not Gemma 4.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kOnDeviceModelConversationBackend, {{"model", "gemma4"}}},
         {kAIApiFoundationalModel, {}}},
        {});
    EXPECT_FALSE(IsConversationBackendEnabled());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{kOnDeviceModelConversationBackend, {{"model", "gemma4"}}},
         {kAIApiFoundationalModel, {{"model_version", "v4"}}}},
        {});
    EXPECT_TRUE(IsConversationBackendEnabled());
  }
}

}  // namespace
}  // namespace on_device_model::features
