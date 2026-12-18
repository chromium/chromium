// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"

#include <string>
#include <utility>
#include <vector>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/version.h"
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
BaseModelRecipeArgs GenericRecipeArgs(
    std::vector<proto::PromptTemplateOverride> prompt_template_overrides = {}) {
  return BaseModelRecipeArgs(
      proto::BaseModelRecipe::BACKEND_TYPE_CPU,
      proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE, {1}, 1024,
      /*model_interfaces=*/{}, std::move(prompt_template_overrides));
}

// There is no special behavior for different device categories, so we do
// most testing with CPU arbitrarily.
auto CreateCpuManifest(
    ManifestBuilder builder,
    const base::Version& chrome_version = base::Version("160.0.0.0")) {
  return Manifest::CreateForTesting(base::FilePath(), builder.Build(),
                                    DeviceCategory::kCpu, chrome_version);
}

TEST_F(ManifestTest, ManifestDeviceCategory) {
  EXPECT_EQ(base::ToString(DeviceCategory::kGpuHighTier), "gpu_high_tier");
  EXPECT_EQ(base::ToString(DeviceCategory::kGpuLowTier), "gpu_low_tier");
  EXPECT_EQ(base::ToString(DeviceCategory::kCpu), "cpu");
}

// A manifest that defines some valid elements of each type, so that tests
// can reference them.
ManifestBuilder ValidManifest(
    std::vector<proto::PromptTemplateOverride> prompt_template_overrides = {}) {
  return ManifestBuilder()
      .Add("valid_component", OnDemandComponent("valid_key", "1.0"))
      .Add("valid_base",
           BaseModelRecipe(
               FileReference("valid_component", "valid_base.bin"),
               GenericRecipeArgs(std::move(prompt_template_overrides))))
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

TEST_F(ManifestTest, InvalidWithDisallowedAssetPlacement) {
  // Model weight assets may never live in the manifest asset.
  EXPECT_EQ(
      CreateCpuManifest(ValidManifest().Add(
          "manifest_base",
          BaseModelRecipe(FileReference(kManifestAssetName, "weights.bin"),
                          GenericRecipeArgs()))),
      base::unexpected(Manifest::ParseError::kMissingIdentifier));
  EXPECT_EQ(CreateCpuManifest(ValidManifest().Add(
                "manifest_adaptation",
                AdaptationRecipe("valid_base", FileReference(kManifestAssetName,
                                                             "adapt.bin")))),
            base::unexpected(Manifest::ParseError::kMissingIdentifier));
  // Solution configs must currently live in the manifest asset.
  EXPECT_EQ(CreateCpuManifest(ValidManifest().Add(
                "non_manifest_config_solution",
                SolutionRecipe("valid_base",
                               FileReference("valid_component", "config.pb")))),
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
          .Add("foo_base", BaseModelRecipe(FileReference("foo", "foo.bin"),
                                           GenericRecipeArgs()))
          .Add("bar_base", BaseModelRecipe(FileReference("bar", "bar.bin"),
                                           GenericRecipeArgs()))
          // Make both used by adding dependencies.
          .Add({DeviceCategory::kCpu, "foo_feature"},
               SolutionRecipe("foo_base",
                              FileReference(kManifestAssetName, "config.pb")))
          .Add({DeviceCategory::kCpu, "bar_feature"},
               SolutionRecipe("bar_base",
                              FileReference(kManifestAssetName, "config.pb"))));
  EXPECT_EQ(result,
            base::unexpected(Manifest::ParseError::kConflictingComponent));
}

TEST_F(ManifestTest, ValidWithConflictingComponentForDifferentDevices) {
  auto result = CreateCpuManifest(
      ValidManifest()
          // Add two components with the same public key.
          .Add("foo", OnDemandComponent("foo_key", "1.0"))
          .Add("bar", OnDemandComponent("foo_key", "1.0"))
          .Add("foo_base", BaseModelRecipe(FileReference("foo", "foo.bin"),
                                           GenericRecipeArgs()))
          .Add("bar_base", BaseModelRecipe(FileReference("bar", "bar.bin"),
                                           GenericRecipeArgs()))
          // Split the use cases between devices to avoid conflict.
          .Add({DeviceCategory::kCpu, "foo_feature"},
               SolutionRecipe("foo_base",
                              FileReference(kManifestAssetName, "config.pb")))
          .Add({DeviceCategory::kGpuHighTier, "bar_feature"},
               SolutionRecipe("bar_base",
                              FileReference(kManifestAssetName, "config.pb"))));
  ASSERT_TRUE(result.has_value());
}

TEST_F(ManifestTest, GetAssetByIdAndUseCasesRequiringAsset) {
  auto result = CreateCpuManifest(
      ValidManifest()
          .Add("second_component", OnDemandComponent("second_key", "2.0"))
          .Add(
              "second_adaptation",
              AdaptationRecipe("valid_base", FileReference("second_component",
                                                           "second_adapt.bin")))
          .Add({DeviceCategory::kCpu, "second_feature"},
               SolutionRecipe("second_adaptation",
                              FileReference(kManifestAssetName, "config.pb"))));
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
          .Add("gpu_component", OnDemandComponent("gpu_key", "1.0"))
          .Add("multi_asset_adaptation",
               AdaptationRecipe("valid_base",
                                FileReference("adapt_component", "adapt.bin")))
          .Add("cpu_solution",
               SolutionRecipe("multi_asset_adaptation",
                              FileReference(kManifestAssetName, "config.pb")))
          .Add({DeviceCategory::kCpu, "multi_asset_feature"}, "cpu_solution")
          .Add("gpu_base",
               BaseModelRecipe(FileReference("gpu_component", "gpu_base.bin"),
                               GenericRecipeArgs()))
          .Add("gpu_only_solution",
               SolutionRecipe("gpu_base", FileReference(kManifestAssetName,
                                                        "gpu_config.pb")))
          .Add({DeviceCategory::kGpuHighTier, "gpu_feature"},
               "gpu_only_solution"));
  ASSERT_TRUE(manifest.has_value());

  base::optional_ref<const absl::flat_hash_set<Manifest::AssetId>> cpu_assets =
      manifest->GetRequiredAssetsForSolution("cpu_solution");
  ASSERT_TRUE(cpu_assets.has_value());
  EXPECT_THAT(*cpu_assets,
              UnorderedElementsAre(kManifestAssetName, "adapt_component",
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
          .Add("nano_base",
               BaseModelRecipe(FileReference("nano_v3_gpu_component", "n.bin"),
                               GenericRecipeArgs()))
          .Add("classifier_base",
               BaseModelRecipe(FileReference("classifier_component", "c.bin"),
                               GenericRecipeArgs()))
          .Add("hidden_base",
               BaseModelRecipe(FileReference("explicit_hidden", "h.bin"),
                               GenericRecipeArgs()))
          .Add("future_base",
               BaseModelRecipe(FileReference("future_category", "f.bin"),
                               GenericRecipeArgs()))
          .Add({DeviceCategory::kCpu, "nano_feature"},
               SolutionRecipe("nano_base",
                              FileReference(kManifestAssetName, "c.pb")))
          .Add({DeviceCategory::kCpu, "classifier_feature"},
               SolutionRecipe("classifier_base",
                              FileReference(kManifestAssetName, "c.pb")))
          .Add({DeviceCategory::kCpu, "hidden_feature"},
               SolutionRecipe("hidden_base",
                              FileReference(kManifestAssetName, "c.pb")))
          .Add({DeviceCategory::kCpu, "future_feature"},
               SolutionRecipe("future_base",
                              FileReference(kManifestAssetName, "c.pb"))));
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

TEST_F(ManifestTest, PromptTemplateOverrideMatchesExactAndWildcardBounds) {
  ManifestBuilder builder = ValidManifest(
      {PromptTemplateOverride(ManifestFileReference("gemma4.jinja"),
                              "gemma4_v1", "160.0.0.0", "160.*")});

  // Lower bound inclusive, middle of range, and upper wildcard inclusive.
  for (const char* matching_version :
       {"160.0.0.0", "160.0.7500.12", "160.99.9999.99"}) {
    auto result = CreateCpuManifest(builder, base::Version(matching_version));
    ASSERT_TRUE(result.has_value()) << matching_version;
    const proto::PromptTemplateOverride* selected =
        result->GetPromptTemplateOverride("valid_base");
    ASSERT_NE(selected, nullptr) << matching_version;
    EXPECT_EQ(selected->template_id(), "gemma4_v1");
    EXPECT_EQ(selected->file().asset_id(), kManifestAssetName);
    EXPECT_EQ(selected->file().relative_path(), "gemma4.jinja");
  }

  // Below lower bound and above upper bound return nullptr.
  for (const char* non_matching_version : {"159.0.9999.99", "161.0.0.0"}) {
    auto result =
        CreateCpuManifest(builder, base::Version(non_matching_version));
    ASSERT_TRUE(result.has_value()) << non_matching_version;
    EXPECT_EQ(result->GetPromptTemplateOverride("valid_base"), nullptr)
        << non_matching_version;
  }

  // Exact upper bound inclusive, one patch above excluded.
  ManifestBuilder exact_builder = ValidManifest(
      {PromptTemplateOverride(ManifestFileReference("exact.jinja"), "exact_v1",
                              "160.0.100.0", "160.0.100.5")});
  auto at_max = CreateCpuManifest(exact_builder, base::Version("160.0.100.5"));
  ASSERT_TRUE(at_max.has_value());
  ASSERT_NE(at_max->GetPromptTemplateOverride("valid_base"), nullptr);
  EXPECT_EQ(at_max->GetPromptTemplateOverride("valid_base")->template_id(),
            "exact_v1");
  EXPECT_EQ(at_max->GetPromptTemplateOverride("unknown_base"), nullptr);

  auto above_max =
      CreateCpuManifest(exact_builder, base::Version("160.0.100.6"));
  ASSERT_TRUE(above_max.has_value());
  EXPECT_EQ(above_max->GetPromptTemplateOverride("valid_base"), nullptr);
}

TEST_F(ManifestTest, PromptTemplateOverrideUnboundedMaxMatchesFutureVersions) {
  ManifestBuilder builder = ValidManifest({PromptTemplateOverride(
      ManifestFileReference("gemma4.jinja"), "gemma4_v1", "160.0.0.0")});

  // Below lower bound returns nullptr.
  auto below = CreateCpuManifest(builder, base::Version("159.99.9999.99"));
  ASSERT_TRUE(below.has_value());
  EXPECT_EQ(below->GetPromptTemplateOverride("valid_base"), nullptr);

  // Lower bound and arbitrarily higher future milestones match when
  // max_chrome_version is empty.
  for (const char* matching_version :
       {"160.0.0.0", "160.0.7500.12", "161.0.0.0", "200.5.0.1"}) {
    auto result = CreateCpuManifest(builder, base::Version(matching_version));
    ASSERT_TRUE(result.has_value()) << matching_version;
    const proto::PromptTemplateOverride* selected =
        result->GetPromptTemplateOverride("valid_base");
    ASSERT_NE(selected, nullptr) << matching_version;
    EXPECT_EQ(selected->template_id(), "gemma4_v1");
  }
}

TEST_F(ManifestTest, PromptTemplateOverrideFirstMatchingWins) {
  ManifestBuilder builder = ValidManifest({
      PromptTemplateOverride(ManifestFileReference("m159.jinja"), "tmpl_m159",
                             "159.0.0.0", "159.*"),
      PromptTemplateOverride(ManifestFileReference("m160_first.jinja"),
                             "tmpl_m160_first", "160.0.0.0", "160.*"),
      PromptTemplateOverride(ManifestFileReference("m160_second.jinja"),
                             "tmpl_m160_second", "160.0.0.0", "161.*"),
  });

  auto result = CreateCpuManifest(builder, base::Version("160.0.500.0"));
  ASSERT_TRUE(result.has_value());
  const proto::PromptTemplateOverride* selected =
      result->GetPromptTemplateOverride("valid_base");
  ASSERT_NE(selected, nullptr);
  EXPECT_EQ(selected->template_id(), "tmpl_m160_first");
  EXPECT_EQ(result->GetRecipes()
                .base_models()
                .at("valid_base")
                .prompt_template_overrides_size(),
            1);
}

TEST_F(ManifestTest, PromptTemplateOverrideInvalidEntriesSkippedWithoutError) {
  base::HistogramTester histograms;
  ManifestBuilder builder = ValidManifest({
      // Empty template_id.
      PromptTemplateOverride(ManifestFileReference("a.jinja"), "", "160.0.0.0",
                             "160.*"),
      // Unsupported asset_id (unknown asset — must not fail manifest load).
      PromptTemplateOverride(FileReference("missing_asset", "a.jinja"),
                             "missing_asset_id", "160.0.0.0", "160.*"),
      // Unsupported asset_id (defined on-demand component, not "manifest").
      PromptTemplateOverride(FileReference("valid_component", "a.jinja"),
                             "component_asset_id", "160.0.0.0", "160.*"),
      // Empty relative_path.
      PromptTemplateOverride(ManifestFileReference(""), "empty_path",
                             "160.0.0.0", "160.*"),
      // Parent directory traversal relative_path.
      PromptTemplateOverride(ManifestFileReference("../escape.jinja"),
                             "parent_traversal", "160.0.0.0", "160.*"),
      // POSIX absolute relative_path.
      PromptTemplateOverride(ManifestFileReference("/abs.jinja"), "abs_path",
                             "160.0.0.0", "160.*"),
      // Windows rooted / backslash / drive-relative paths.
      PromptTemplateOverride(ManifestFileReference("\\abs.jinja"),
                             "win_root_path", "160.0.0.0", "160.*"),
      PromptTemplateOverride(ManifestFileReference("C:abs.jinja"),
                             "win_drive_path", "160.0.0.0", "160.*"),
      PromptTemplateOverride(ManifestFileReference("dir\\a.jinja"),
                             "win_sep_path", "160.0.0.0", "160.*"),
      // Embedded NUL relative_path.
      PromptTemplateOverride(
          ManifestFileReference(std::string("a\0b.jinja", 9)), "nul_path",
          "160.0.0.0", "160.*"),
      // Non-ASCII relative_path.
      PromptTemplateOverride(ManifestFileReference("caf\xc3\xa9.jinja"),
                             "non_ascii_path", "160.0.0.0", "160.*"),
      // Missing min_chrome_version.
      PromptTemplateOverride(ManifestFileReference("b.jinja"), "missing_min",
                             "", "160.*"),
      // Malformed wildcard min bound.
      PromptTemplateOverride(ManifestFileReference("c.jinja"), "malformed_min",
                             "160.*.0", "160.*"),
      // Malformed wildcard max bound.
      PromptTemplateOverride(ManifestFileReference("c2.jinja"), "malformed_max",
                             "160.0.0.0", "160.*.0"),
      // Inverted bounds (min > max).
      PromptTemplateOverride(ManifestFileReference("d.jinja"), "inverted",
                             "161.0.0.0", "160.*"),
      // Inverted wildcard bounds (160.2.* > 160.1.*).
      PromptTemplateOverride(ManifestFileReference("e.jinja"), "inverted_wild",
                             "160.2.*", "160.1.*"),
      // Valid nested relative_path fallback entry that should still match.
      PromptTemplateOverride(ManifestFileReference("templates/good.jinja"),
                             "good_v1", "160.0.0.0", "160.*"),
  });

  auto result = CreateCpuManifest(builder, base::Version("160.0.10.0"));
  ASSERT_TRUE(result.has_value());
  const proto::PromptTemplateOverride* selected =
      result->GetPromptTemplateOverride("valid_base");
  ASSERT_NE(selected, nullptr);
  EXPECT_EQ(selected->template_id(), "good_v1");
  EXPECT_EQ(selected->file().relative_path(), "templates/good.jinja");

  using Reason = Manifest::PromptTemplateOverrideSkipReason;
  histograms.ExpectTotalCount(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason", 16);
  histograms.ExpectBucketCount(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason",
      Reason::kEmptyTemplateId, 1);
  histograms.ExpectBucketCount(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason",
      Reason::kUnsupportedAssetId, 2);
  histograms.ExpectBucketCount(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason",
      Reason::kInvalidRelativePath, 8);
  histograms.ExpectBucketCount(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason",
      Reason::kMissingMinVersion, 1);
  histograms.ExpectBucketCount(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason",
      Reason::kMalformedBounds, 2);
  histograms.ExpectBucketCount(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason",
      Reason::kInvertedBounds, 2);
}

TEST_F(ManifestTest,
       PromptTemplateOverrideInvalidEntriesAfterMatchStillRecorded) {
  base::HistogramTester histograms;
  ManifestBuilder builder = ValidManifest({
      PromptTemplateOverride(ManifestFileReference("m160.jinja"), "good_v1",
                             "160.0.0.0", "160.*"),
      PromptTemplateOverride(ManifestFileReference("bad.jinja"), "bad_after",
                             "160.*.0", "160.*"),
      PromptTemplateOverride(ManifestFileReference("empty_id.jinja"), "",
                             "161.0.0.0"),
      PromptTemplateOverride(ManifestFileReference("m160_second.jinja"),
                             "good_v2", "160.0.0.0"),
  });

  auto result = CreateCpuManifest(builder, base::Version("160.0.10.0"));
  ASSERT_TRUE(result.has_value());
  const proto::PromptTemplateOverride* selected =
      result->GetPromptTemplateOverride("valid_base");
  ASSERT_NE(selected, nullptr);
  EXPECT_EQ(selected->template_id(), "good_v1");

  using Reason = Manifest::PromptTemplateOverrideSkipReason;
  histograms.ExpectTotalCount(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason", 2);
  histograms.ExpectBucketCount(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason",
      Reason::kMalformedBounds, 1);
  histograms.ExpectBucketCount(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason",
      Reason::kEmptyTemplateId, 1);
}

TEST_F(ManifestTest,
       PromptTemplateOverrideUnsupportedAssetIdNotIncludedInAssets) {
  base::HistogramTester histograms;
  // An on-demand component referenced only by a PromptTemplateOverride is
  // skipped and never added to the manifest's assets or required assets, even
  // if its public key would otherwise collide with the base model component.
  ManifestBuilder builder =
      ValidManifest(
          {PromptTemplateOverride(FileReference("tmpl_component", "m160.jinja"),
                                  "m160_tmpl", "160.0.0.0", "160.*")})
          .Add("tmpl_component", OnDemandComponent("valid_key", "2.0"));

  auto result = CreateCpuManifest(builder, base::Version("160.0.1.0"));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->GetPromptTemplateOverride("valid_base"), nullptr);
  EXPECT_FALSE(
      result->GetAssets().on_demand_components().contains("tmpl_component"));
  auto required = result->GetRequiredAssets("feature");
  ASSERT_TRUE(required.has_value());
  EXPECT_THAT(*required,
              UnorderedElementsAre(kManifestAssetName, "valid_component"));
  histograms.ExpectUniqueSample(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason",
      Manifest::PromptTemplateOverrideSkipReason::kUnsupportedAssetId, 1);
}

TEST_F(ManifestTest, PromptTemplateOverrideUnreachableBaseModelIgnored) {
  base::HistogramTester histograms;
  // Base model reachable only on GPU has malformed and unsupported overrides.
  // Building a CPU manifest must ignore it completely (no skip UMA, no assets).
  ManifestBuilder builder =
      ValidManifest()
          .Add("gpu_component", OnDemandComponent("gpu_key", "1.0"))
          .Add("gpu_tmpl_component", OnDemandComponent("gpu_tmpl_key", "1.0"))
          .Add("gpu_base",
               BaseModelRecipe(
                   FileReference("gpu_component", "gpu_base.bin"),
                   GenericRecipeArgs({
                       PromptTemplateOverride(
                           FileReference("nonexistent", "bad.jinja"), "",
                           "161.0.0.0", "160.*"),
                       PromptTemplateOverride(
                           FileReference("gpu_tmpl_component", "/abs.jinja"),
                           "gpu_bad", "160.0.0.0", "160.*"),
                       PromptTemplateOverride(
                           ManifestFileReference("templates/gpu.jinja"),
                           "gpu_good", "160.0.0.0"),
                   })))
          .Add({DeviceCategory::kGpuHighTier, "feature"},
               SolutionRecipe("gpu_base", FileReference(kManifestAssetName,
                                                        "gpu_config.pb")));

  auto result = CreateCpuManifest(builder, base::Version("160.0.1.0"));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->GetPromptTemplateOverride("gpu_base"), nullptr);
  EXPECT_FALSE(
      result->GetAssets().on_demand_components().contains("gpu_component"));
  EXPECT_FALSE(result->GetAssets().on_demand_components().contains(
      "gpu_tmpl_component"));
  histograms.ExpectTotalCount(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason", 0);
}

}  // namespace

}  // namespace optimization_guide
