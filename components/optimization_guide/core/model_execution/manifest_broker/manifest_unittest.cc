// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"

#include "base/test/scoped_feature_list.h"
#include "components/optimization_guide/core/model_execution/configs/manifest_builder.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace optimization_guide {

namespace {

using ::testing::ElementsAre;
using ::testing::UnorderedElementsAre;

using ManifestTest = testing::Test;

// Recipe args do not have interesting behavior, so we use the same values for
// all tests.
BaseModelRecipeArgs GenericRecipeArgs() {
  return BaseModelRecipeArgs(
      proto::BaseModelRecipe::BACKEND_TYPE_CPU,
      proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE, {1}, 1024);
}

// There is no special behavior for different device categories, so we do
// most testing with CPU arbitrarily.
auto CreateCpuManifest(ManifestBuilder builder) {
  return Manifest::Create(base::FilePath(), builder.Build(),
                          DeviceCategory::kCpu);
}

TEST_F(ManifestTest, ManifestDeviceCategory) {
  EXPECT_EQ(base::ToString(DeviceCategory::kGpuHighTier), "gpu_high_tier");
  EXPECT_EQ(base::ToString(DeviceCategory::kGpuLowTier), "gpu_low_tier");
  EXPECT_EQ(base::ToString(DeviceCategory::kCpu), "cpu");
}

// A manifest that defines some valid elements of each type, so that tests
// can reference them.
ManifestBuilder ValidManifest() {
  return ManifestBuilder()
      .Add("valid_component", OnDemandComponent("valid_key", "1.0"))
      .Add("valid_base",
           BaseModelRecipe(FileReference("valid_component", "valid_base.bin"),
                           GenericRecipeArgs()))
      .Add(
          "valid_adaptation",
          AdaptationRecipe("valid_base", FileReference("valid_component",
                                                       "valid_adaptation.bin")))
      .Add({DeviceCategory::kCpu, "feature"},
           SolutionRecipe("valid_base",
                          FileReference(kManifestAssetName, "cpu_config.pb")));
}

TEST_F(ManifestTest, ValidManifest) {
  auto result = CreateCpuManifest(ValidManifest());
  ASSERT_TRUE(result.has_value());
}

TEST_F(ManifestTest, InvalidWithDuplicateAssetId) {
  EXPECT_EQ(CreateCpuManifest(ValidManifest().Add(
                "manifest", OnDemandComponent("bar_key", "1.0"))),
            base::unexpected(Manifest::ParseError::kDuplicateIdentifier));
}

TEST_F(ManifestTest, InvalidWithDuplicateModelRecipeId) {
  EXPECT_EQ(CreateCpuManifest(
                ValidManifest()
                    .Add("foo", BaseModelRecipe(FileReference("valid_component",
                                                              "valid_base.bin"),
                                                GenericRecipeArgs()))
                    .Add("foo", AdaptationRecipe(
                                    "valid_base",
                                    FileReference("valid_component",
                                                  "valid_adaptation.bin")))),
            base::unexpected(Manifest::ParseError::kDuplicateIdentifier));
  EXPECT_EQ(CreateCpuManifest(
                ValidManifest()
                    .Add("foo", BaseModelRecipe(FileReference("valid_component",
                                                              "valid_base.bin"),
                                                GenericRecipeArgs()))
                    .Add("foo",
                         PostprocessedModelRecipe("valid_base", "valid_base"))),
            base::unexpected(Manifest::ParseError::kDuplicateIdentifier));
}

TEST_F(ManifestTest, InvalidWithMissingSolutionReference) {
  EXPECT_EQ(CreateCpuManifest(ValidManifest().Add(
                {DeviceCategory::kCpu, "use_case"}, "missing_solution")),
            base::unexpected(Manifest::ParseError::kMissingIdentifier));
  EXPECT_EQ(CreateCpuManifest(ValidManifest().Add(
                "foo", BaseModelRecipe(
                           FileReference("missing_component", "valid_base.bin"),
                           GenericRecipeArgs()))),
            base::unexpected(Manifest::ParseError::kMissingIdentifier));
  EXPECT_EQ(
      CreateCpuManifest(ValidManifest().Add(
          "foo", AdaptationRecipe("valid_base",
                                  FileReference("missing_component",
                                                "valid_adaptation.bin")))),
      base::unexpected(Manifest::ParseError::kMissingIdentifier));
  EXPECT_EQ(
      CreateCpuManifest(ValidManifest().Add(
          "foo", AdaptationRecipe("missing_base",
                                  FileReference("valid_component",
                                                "valid_adaptation.bin")))),
      base::unexpected(Manifest::ParseError::kMissingIdentifier));
  EXPECT_EQ(CreateCpuManifest(ValidManifest().Add(
                "foo", SolutionRecipe(
                           "missing_base",
                           FileReference(kManifestAssetName, "config.pb")))),
            base::unexpected(Manifest::ParseError::kMissingIdentifier));
  EXPECT_EQ(CreateCpuManifest(ValidManifest().Add(
                "foo", SolutionRecipe(
                           "valid_base",
                           FileReference("missing_component", "config.pb")))),
            base::unexpected(Manifest::ParseError::kMissingIdentifier));
  EXPECT_EQ(CreateCpuManifest(ValidManifest().Add(
                "foo", PostprocessedModelRecipe("missing_base", "valid_base"))),
            base::unexpected(Manifest::ParseError::kMissingIdentifier));
  EXPECT_EQ(CreateCpuManifest(ValidManifest().Add(
                "foo", PostprocessedModelRecipe("valid_base",
                                                "missing_postprocessor"))),
            base::unexpected(Manifest::ParseError::kMissingIdentifier));
  EXPECT_EQ(
      CreateCpuManifest(ValidManifest().Add(
          "foo", PostprocessedModelRecipe("valid_base", "valid_adaptation"))),
      base::unexpected(Manifest::ParseError::kMissingIdentifier));
}

TEST_F(ManifestTest, PostprocessorModelExcludedWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kOnDeviceWebSpeechPolisherModel);

  auto result = CreateCpuManifest(
      ValidManifest()
          .Add("polisher_component", OnDemandComponent("polisher_key", "1.0"))
          .Add("polisher_base",
               BaseModelRecipe(
                   FileReference("polisher_component", "polisher.bin"),
                   GenericRecipeArgs()))
          .Add("postprocessed_model",
               PostprocessedModelRecipe("valid_base", "polisher_base"))
          .Add({DeviceCategory::kCpu, "speech_feature"},
               SolutionRecipe("postprocessed_model",
                              FileReference(kManifestAssetName, "config.pb"))));
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE(result->GetRecipes().postprocessed_models().contains(
      "postprocessed_model"));
  EXPECT_FALSE(result->GetRecipes().base_models().contains("polisher_base"));
  EXPECT_FALSE(result->GetAssets().on_demand_components().contains(
      "polisher_component"));
  EXPECT_EQ(result->GetRecipes()
                .solutions()
                .at("cpu_speech_feature_solution")
                .model_recipe_id(),
            "valid_base");
  auto required_assets = result->GetRequiredAssets("speech_feature");
  ASSERT_TRUE(required_assets.has_value());
  EXPECT_THAT(*required_assets,
              UnorderedElementsAre(kManifestAssetName, "valid_component"));
}

TEST_F(ManifestTest, PostprocessorModelIncludedWhenFeatureEnabled) {
  base::test::ScopedFeatureList feature_list(kOnDeviceWebSpeechPolisherModel);

  auto result = CreateCpuManifest(
      ValidManifest()
          .Add("polisher_component", OnDemandComponent("polisher_key", "1.0"))
          .Add("polisher_base",
               BaseModelRecipe(
                   FileReference("polisher_component", "polisher.bin"),
                   GenericRecipeArgs()))
          .Add("postprocessed_model",
               PostprocessedModelRecipe("valid_base", "polisher_base"))
          .Add({DeviceCategory::kCpu, "speech_feature"},
               SolutionRecipe("postprocessed_model",
                              FileReference(kManifestAssetName, "config.pb"))));
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->GetRecipes().postprocessed_models().contains(
      "postprocessed_model"));
  EXPECT_TRUE(result->GetRecipes().base_models().contains("polisher_base"));
  EXPECT_TRUE(result->GetAssets().on_demand_components().contains(
      "polisher_component"));
  EXPECT_EQ(result->GetRecipes()
                .solutions()
                .at("cpu_speech_feature_solution")
                .model_recipe_id(),
            "postprocessed_model");
  auto required_assets = result->GetRequiredAssets("speech_feature");
  ASSERT_TRUE(required_assets.has_value());
  EXPECT_THAT(*required_assets,
              UnorderedElementsAre(kManifestAssetName, "valid_component",
                                   "polisher_component"));
}

TEST_F(ManifestTest, InvalidWithConflictingOnDemandComponents) {
  auto result = CreateCpuManifest(
      ValidManifest()
          // Add two components with the same public key.
          .Add("foo", OnDemandComponent("foo_key", "1.0"))
          .Add("bar", OnDemandComponent("foo_key", "1.0"))
          // Make both used by adding dependencies.
          .Add({DeviceCategory::kCpu, "foo_feature"},
               SolutionRecipe("valid_base", FileReference("foo", "config.pb")))
          .Add({DeviceCategory::kCpu, "bar_feature"},
               SolutionRecipe("valid_base", FileReference("bar", "config.pb"))));
  EXPECT_EQ(result,
            base::unexpected(Manifest::ParseError::kConflictingComponent));
}

TEST_F(ManifestTest, ValidWithConflictingComponentForDifferentDevices) {
  auto result = CreateCpuManifest(
      ValidManifest()
          // Add two components with the same public key.
          .Add("foo", OnDemandComponent("foo_key", "1.0"))
          .Add("bar", OnDemandComponent("foo_key", "1.0"))
          // Split the use cases between devices to avoid conflict.
          .Add({DeviceCategory::kCpu, "foo_feature"},
               SolutionRecipe("valid_base", FileReference("foo", "config.pb")))
          .Add({DeviceCategory::kGpuHighTier, "bar_feature"},
               SolutionRecipe("valid_base", FileReference("bar", "config.pb"))));
  ASSERT_TRUE(result.has_value());
}

TEST_F(ManifestTest, GetAssetByIdAndUseCasesRequiringAsset) {
  auto result = CreateCpuManifest(
      ValidManifest()
          .Add("second_component", OnDemandComponent("second_key", "2.0"))
          .Add("second_base", BaseModelRecipe(FileReference("second_component",
                                                            "second_base.bin"),
                                              GenericRecipeArgs()))
          .Add({DeviceCategory::kCpu, "second_feature"},
               SolutionRecipe("second_base",
                              FileReference("valid_component", "config.pb"))));
  ASSERT_TRUE(result.has_value());

  const proto::OnDemandComponent* comp =
      result->GetAssetById("valid_component");
  ASSERT_NE(comp, nullptr);
  EXPECT_EQ(comp->public_key(), "valid_key");
  EXPECT_EQ(comp->target_version(), "1.0");
  EXPECT_EQ(result->GetAssetById("non_existent_component"), nullptr);

  EXPECT_THAT(result->GetUseCasesRequiringAsset("valid_component"),
              UnorderedElementsAre("feature", "second_feature"));
  EXPECT_THAT(result->GetUseCasesRequiringAsset("second_component"),
              UnorderedElementsAre("second_feature"));
  EXPECT_TRUE(result->GetUseCasesRequiringAsset("unknown_asset").empty());
}

TEST_F(ManifestTest, BaseModelRecipeModelInterfaces) {
  auto result = CreateCpuManifest(
      ValidManifest()
          .Add("multi_interface_base",
               BaseModelRecipe(
                   FileReference("valid_component", "multi.bin"),
                   BaseModelRecipeArgs(
                       proto::BaseModelRecipe::BACKEND_TYPE_CPU,
                       proto::BaseModelRecipe::
                           PERFORMANCE_HINT_FASTEST_INFERENCE,
                       {}, 1024,
                       {proto::BaseModelRecipe::MODEL_INTERFACE_LANGUAGE,
                        proto::BaseModelRecipe::MODEL_INTERFACE_DECISION})))
          .Add({DeviceCategory::kCpu, "multi_feature"},
               SolutionRecipe(
                   "multi_interface_base",
                   FileReference(kManifestAssetName, "cpu_config.pb"))));
  ASSERT_TRUE(result.has_value());

  EXPECT_TRUE(result->GetRecipes()
                  .base_models()
                  .at("valid_base")
                  .model_interfaces()
                  .empty());
  EXPECT_THAT(result->GetRecipes()
                  .base_models()
                  .at("multi_interface_base")
                  .model_interfaces(),
              ElementsAre(proto::BaseModelRecipe::MODEL_INTERFACE_LANGUAGE,
                          proto::BaseModelRecipe::MODEL_INTERFACE_DECISION));
}

TEST_F(ManifestTest, GetRequiredAssetsForSolution) {
  auto manifest = CreateCpuManifest(
      ValidManifest()
          .Add("adapt_component", OnDemandComponent("adapt_key", "1.0"))
          .Add("config_component", OnDemandComponent("config_key", "1.0"))
          .Add("gpu_component", OnDemandComponent("gpu_key", "1.0"))
          .Add("multi_asset_adaptation",
               AdaptationRecipe("valid_base",
                                FileReference("adapt_component", "adapt.bin")))
          .Add("cpu_solution",
               SolutionRecipe("multi_asset_adaptation",
                              FileReference("config_component", "config.pb")))
          .Add({DeviceCategory::kCpu, "multi_asset_feature"}, "cpu_solution")
          .Add("gpu_only_solution",
               SolutionRecipe("valid_base",
                              FileReference("gpu_component", "gpu_config.pb")))
          .Add({DeviceCategory::kGpuHighTier, "gpu_feature"},
               "gpu_only_solution"));
  ASSERT_TRUE(manifest.has_value());

  base::optional_ref<const absl::flat_hash_set<Manifest::AssetId>> cpu_assets =
      manifest->GetRequiredAssetsForSolution("cpu_solution");
  ASSERT_TRUE(cpu_assets.has_value());
  EXPECT_THAT(*cpu_assets,
              UnorderedElementsAre("config_component", "adapt_component",
                                   "valid_component"));

  EXPECT_FALSE(
      manifest->GetRequiredAssetsForSolution("unknown_solution").has_value());
  EXPECT_FALSE(
      manifest->GetRequiredAssetsForSolution("gpu_only_solution").has_value());
}

TEST_F(ManifestTest, InvalidWithUiMetadataCategoryMissingDisplayName) {
  auto result = CreateCpuManifest(ValidManifest().Add(
      "missing_name",
      OnDemandComponent(
          "missing_name_key", "1.0", proto::MODEL_ID_SUMMARIZER_SMALL_EXPERT,
          ModelUiMetadata(proto::MODEL_CATEGORY_SUMMARIZING, ""))));
  EXPECT_EQ(result, base::unexpected(Manifest::ParseError::kInvalidUiMetadata));
}

TEST_F(ManifestTest, PatchesLegacyUiMetadata) {
  auto result = CreateCpuManifest(
      ValidManifest()
          .Add("nano_v3_gpu_component", OnDemandComponent("nano_key", "1.0"))
          .Add("classifier_component",
               OnDemandComponent("classifier_key", "1.0"))
          .Add("explicit_hidden",
               OnDemandComponent("hidden_key", "1.0", proto::MODEL_ID_GEMMA_4))
          .Add("future_category",
               OnDemandComponent(
                   "future_key", "1.0", proto::MODEL_ID_V3_NANO_CPU,
                   ModelUiMetadata(static_cast<proto::ModelCategory>(99),
                                   "Future")))
          .Add({DeviceCategory::kCpu, "nano_feature"},
               SolutionRecipe("valid_base",
                              FileReference("nano_v3_gpu_component", "c.pb")))
          .Add({DeviceCategory::kCpu, "classifier_feature"},
               SolutionRecipe("valid_base",
                              FileReference("classifier_component", "c.pb")))
          .Add({DeviceCategory::kCpu, "hidden_feature"},
               SolutionRecipe("valid_base",
                              FileReference("explicit_hidden", "c.pb")))
          .Add({DeviceCategory::kCpu, "future_feature"},
               SolutionRecipe("valid_base",
                              FileReference("future_category", "c.pb"))));
  ASSERT_TRUE(result.has_value());

  const proto::OnDemandComponent* nano =
      result->GetAssetById("nano_v3_gpu_component");
  ASSERT_NE(nano, nullptr);
  EXPECT_EQ(nano->ui_metadata().category(),
            proto::MODEL_CATEGORY_GENERAL_PURPOSE);
  EXPECT_EQ(nano->ui_metadata().display_name(), "Gemini Nano");
  auto nano_ui = GetManifestUiMetadata(*nano);
  ASSERT_TRUE(nano_ui.has_value());
  EXPECT_EQ(nano_ui->category, OnDeviceModelCategory::kGeneralPurpose);
  EXPECT_EQ(nano_ui->display_name, "Gemini Nano");

  const proto::OnDemandComponent* classifier =
      result->GetAssetById("classifier_component");
  ASSERT_NE(classifier, nullptr);
  EXPECT_FALSE(GetManifestUiMetadata(*classifier).has_value());

  const proto::OnDemandComponent* hidden =
      result->GetAssetById("explicit_hidden");
  ASSERT_NE(hidden, nullptr);
  EXPECT_FALSE(GetManifestUiMetadata(*hidden).has_value());

  const proto::OnDemandComponent* future =
      result->GetAssetById("future_category");
  ASSERT_NE(future, nullptr);
  EXPECT_FALSE(GetManifestUiMetadata(*future).has_value());
}

TEST_F(ManifestTest, InvalidWithMissingOrMalformedTargetVersion) {
  for (const std::string& bad_version :
       {"", "uninstalling", "invalid", "2026.4.*", "01.0", "2026.04.01.0", "0",
        "0.0", "0.0.0.0"}) {
    SCOPED_TRACE(bad_version);
    EXPECT_EQ(
        CreateCpuManifest(ValidManifest().Add(
            "bad_version_asset", OnDemandComponent("bad_key", bad_version))),
        base::unexpected(Manifest::ParseError::kInvalidTargetVersion));
  }
}

TEST_F(ManifestTest, QuarantineByManifestPolicyAndFinchParam) {
  auto make_manifest = []() {
    return CreateCpuManifest(
        ValidManifest()
            .Add("manifest_quarantined_solution",
                 SolutionRecipe(
                     "valid_base",
                     FileReference(kManifestAssetName, "q_config.pb"),
                     proto::SolutionRecipe::SERVING_POLICY_QUARANTINED))
            .Add({DeviceCategory::kCpu, "quarantined_feature"},
                 "manifest_quarantined_solution")
            .Add(
                "allowed_solution",
                SolutionRecipe("valid_base",
                               FileReference(kManifestAssetName, "a_config.pb"),
                               proto::SolutionRecipe::SERVING_POLICY_ALLOWED))
            .Add({DeviceCategory::kCpu, "allowed_feature"}, "allowed_solution")
            .Add(
                "other_solution",
                SolutionRecipe("valid_base",
                               FileReference(kManifestAssetName, "o_config.pb"),
                               proto::SolutionRecipe::SERVING_POLICY_ALLOWED))
            .Add({DeviceCategory::kCpu, "other_feature"}, "other_solution")
            .Add("gpu_only_solution",
                 SolutionRecipe("valid_base", FileReference(kManifestAssetName,
                                                            "gpu_config.pb")))
            .Add({DeviceCategory::kGpuHighTier, "gpu_feature"},
                 "gpu_only_solution"));
  };

  auto manifest = make_manifest();
  ASSERT_TRUE(manifest.has_value());
  EXPECT_TRUE(manifest->IsSolutionQuarantined("manifest_quarantined_solution"));
  EXPECT_FALSE(manifest->IsSolutionQuarantined("cpu_feature_solution"));
  EXPECT_FALSE(manifest->IsSolutionQuarantined("allowed_solution"));
  EXPECT_FALSE(manifest->IsSolutionQuarantined("other_solution"));
  EXPECT_FALSE(manifest->IsSolutionQuarantined("gpu_only_solution"));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kOnDeviceModelQuarantine,
      {{"solution_recipe_ids",
        " unknown_id , cpu_feature_solution , allowed_solution , "
        "gpu_only_solution , other_unknown"}});
  auto finch_quarantined = make_manifest();
  ASSERT_TRUE(finch_quarantined.has_value());
  EXPECT_TRUE(finch_quarantined->IsSolutionQuarantined(
      "manifest_quarantined_solution"));
  EXPECT_TRUE(finch_quarantined->IsSolutionQuarantined("cpu_feature_solution"));
  EXPECT_TRUE(finch_quarantined->IsSolutionQuarantined("allowed_solution"));
  EXPECT_FALSE(finch_quarantined->IsSolutionQuarantined("gpu_only_solution"));
  EXPECT_FALSE(finch_quarantined->IsSolutionQuarantined("other_solution"));
}
}  // namespace

}  // namespace optimization_guide
