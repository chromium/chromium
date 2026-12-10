// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/test/scenario_builder.h"

#include <memory>
#include <utility>

#include "components/optimization_guide/core/model_execution/configs/manifest_builder.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_solution_factory.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/manifest_component_directory.h"
#include "components/optimization_guide/core/model_execution/test/fake_model_assets.h"
#include "components/optimization_guide/core/model_execution/test/feature_config_builder.h"
#include "components/optimization_guide/proto/manifest.pb.h"

namespace optimization_guide {

ScenarioBuilder::ScenarioBuilder(
    TestManifestAssetManagerComponentState& component_state)
    : state_(component_state) {
  manifest_directory_ =
      std::make_unique<ManifestComponentDirectory>(proto::Manifest{});
}

ScenarioBuilder::~ScenarioBuilder() = default;

ScenarioBuilder& ScenarioBuilder::AddBaseModel(const std::string& name) {
  AddBaseModel(
      name,
      BaseModelRecipeArgs(
          proto::BaseModelRecipe::BACKEND_TYPE_GPU,
          proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY, {}, 100));
  return *this;
}

ScenarioBuilder& ScenarioBuilder::AddBaseModel(
    const std::string& name,
    const FakeBaseModelAsset::Content& content) {
  AddBaseModel(
      name,
      BaseModelRecipeArgs(
          proto::BaseModelRecipe::BACKEND_TYPE_GPU,
          proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY, {}, 100),
      content, "1.0.0.0");
  return *this;
}

ScenarioBuilder& ScenarioBuilder::AddBaseModel(const std::string& name,
                                               BaseModelRecipeArgs args) {
  AddBaseModel(name, args,
               FakeBaseModelAsset::Content{
                   .cache_weight = 1015,
                   .encoder_cache_weight = 1016,
                   .adapter_cache_weight = 1017,
               },
               "1.0.0.0");
  return *this;
}

ScenarioBuilder& ScenarioBuilder::AddBaseModel(
    const std::string& name,
    BaseModelRecipeArgs args,
    const FakeBaseModelAsset::Content& content,
    const std::string& version) {
  state_->UpdateBaseModel(name + "_key", [&]() {
    FakeBaseModelAsset::Content asset_content = content;
    if (!asset_content.weight_cache_fingerprint) {
      // Match the recipe so the fake weight caches are used.
      asset_content.weight_cache_fingerprint =
          GetWeightCacheFingerprint(args.backend_type);
    }
    auto base_model_asset =
        std::make_unique<FakeBaseModelAsset>(std::move(asset_content));
    base_model_asset->set_version(version);
    return base_model_asset;
  }());
  builder.Add(name, OnDemandComponent(name + "_key", version));
  builder.Add(name + "_recipe",
              BaseModelRecipe(FileReference(name, "weights.bin"), args));
  return *this;
}

ScenarioBuilder& ScenarioBuilder::AddAdaptation(const std::string& name,
                                                const std::string& base_model) {
  state_->UpdateModelAdaptation(
      name + "_key",
      std::make_unique<FakeAdaptationAsset>(FakeAdaptationAsset::Content{
          .config = SimpleComposeConfig(),
          .weight = 1,
      }));
  builder.Add(name + "_asset", OnDemandComponent(name + "_key", "12345"));
  builder.Add(name + "_recipe",
              AdaptationRecipe(
                  base_model + "_recipe",
                  FileReference(name + "_asset", "adaptation_weights.bin")));
  return *this;
}

ScenarioBuilder& ScenarioBuilder::AddPostprocessedModel(
    const std::string& name,
    const std::string& base_model,
    const std::string& postprocessor_model) {
  builder.Add(name + "_recipe",
              PostprocessedModelRecipe(base_model + "_recipe",
                                       postprocessor_model + "_recipe"));
  return *this;
}

ScenarioBuilder& ScenarioBuilder::AddUnsafeSolution(const std::string& use_case,
                                                    const std::string& model) {
  proto::SolutionConfig solution_config;
  *solution_config.mutable_feature() = SimpleTestFeatureConfig();
  return AddUnsafeSolution(use_case, model, std::move(solution_config));
}

ScenarioBuilder& ScenarioBuilder::AddUnsafeSolution(
    const std::string& use_case,
    const std::string& model,
    proto::SolutionConfig config) {
  return AddUnsafeSolution(use_case, model, std::move(config),
                           proto::SolutionRecipe::SERVING_POLICY_UNSPECIFIED);
}

ScenarioBuilder& ScenarioBuilder::AddUnsafeSolution(
    const std::string& use_case,
    const std::string& model,
    proto::SolutionConfig config,
    proto::SolutionRecipe::ServingPolicy serving_policy) {
  manifest_directory_->Add(use_case + "config.pb", std::move(config));
  builder.Add(use_case + "_solution",
              SolutionRecipe(model + "_recipe",
                             FileReference("manifest", use_case + "config.pb"),
                             serving_policy));
  builder.Add(DeviceUseCase{DeviceCategory::kGpuHighTier, use_case},
              use_case + "_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kGpuLowTier, use_case},
              use_case + "_solution");
  builder.Add(DeviceUseCase{DeviceCategory::kCpu, use_case},
              use_case + "_solution");
  return *this;
}

ScenarioBuilder& ScenarioBuilder::SetFeatureConfig(DeviceCategory category,
                                                   const std::string& use_case,
                                                   const proto::Any& config) {
  builder.SetFeatureConfig(category, use_case, config);
  return *this;
}

ScenarioBuilder& ScenarioBuilder::SetFeatureConfig(const std::string& use_case,
                                                   const proto::Any& config) {
  SetFeatureConfig(DeviceCategory::kGpuHighTier, use_case, config);
  SetFeatureConfig(DeviceCategory::kGpuLowTier, use_case, config);
  SetFeatureConfig(DeviceCategory::kCpu, use_case, config);
  return *this;
}

ScenarioBuilder& ScenarioBuilder::SetValidationTask(
    DeviceCategory category,
    proto::ValidationTask task) {
  builder.SetValidationTask(category, std::move(task));
  return *this;
}

void ScenarioBuilder::Finish() {
  manifest_directory_->Add(builder.Build());
  state_->UpdateManifest(std::move(manifest_directory_));
}

// static
void ScenarioBuilder::MinimalTestScenario(
    TestManifestAssetManagerComponentState& component_state) {
  ScenarioBuilder(component_state)
      .AddBaseModel("model_A")
      .AddUnsafeSolution("test", "model_A")
      .Finish();
}

}  // namespace optimization_guide
