// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/configs/manifest_builder.h"

#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/proto/manifest.pb.h"

namespace optimization_guide {

proto::ModelUiMetadata ModelUiMetadata(proto::ModelCategory category,
                                       const std::string& display_name) {
  proto::ModelUiMetadata metadata;
  metadata.set_category(category);
  metadata.set_display_name(display_name);
  return metadata;
}

proto::OnDemandComponent OnDemandComponent(const std::string& public_key,
                                           const std::string& target_version) {
  proto::OnDemandComponent component;
  component.set_public_key(public_key);
  component.set_target_version(target_version);
  return component;
}

proto::OnDemandComponent OnDemandComponent(
    const std::string& public_key,
    const std::string& target_version,
    proto::ModelId model_id,
    std::optional<proto::ModelUiMetadata> ui_metadata) {
  proto::OnDemandComponent component =
      OnDemandComponent(public_key, target_version);
  component.set_model_id(model_id);
  if (ui_metadata) {
    *component.mutable_ui_metadata() = std::move(*ui_metadata);
  }
  return component;
}

proto::FileReference FileReference(const std::string& asset_id,
                                   const std::string& relative_path) {
  proto::FileReference file_ref;
  file_ref.set_asset_id(asset_id);
  file_ref.set_relative_path(relative_path);
  return file_ref;
}

proto::PromptTemplateOverride PromptTemplateOverride(
    proto::FileReference file,
    const std::string& template_id,
    const std::string& min_chrome_version,
    const std::string& max_chrome_version) {
  proto::PromptTemplateOverride prompt_template_override;
  *prompt_template_override.mutable_file() = std::move(file);
  prompt_template_override.set_template_id(template_id);
  prompt_template_override.set_min_chrome_version(min_chrome_version);
  if (!max_chrome_version.empty()) {
    prompt_template_override.set_max_chrome_version(max_chrome_version);
  }
  return prompt_template_override;
}

BaseModelRecipeArgs::BaseModelRecipeArgs(
    proto::BaseModelRecipe::BackendType backend_type,
    proto::BaseModelRecipe::PerformanceHint performance_hint,
    std::vector<int32_t> supported_ranks,
    int32_t max_tokens,
    std::vector<proto::BaseModelRecipe::ModelInterface> model_interfaces,
    std::vector<proto::PromptTemplateOverride> prompt_template_overrides)
    : backend_type(backend_type),
      performance_hint(performance_hint),
      supported_ranks(std::move(supported_ranks)),
      max_tokens(max_tokens),
      model_interfaces(std::move(model_interfaces)),
      prompt_template_overrides(std::move(prompt_template_overrides)) {}

BaseModelRecipeArgs::~BaseModelRecipeArgs() = default;

BaseModelRecipeArgs::BaseModelRecipeArgs(const BaseModelRecipeArgs&) = default;

BaseModelRecipeArgs& BaseModelRecipeArgs::operator=(
    const BaseModelRecipeArgs&) = default;

proto::BaseModelRecipe BaseModelRecipe(proto::FileReference weights_file,
                                       BaseModelRecipeArgs args) {
  proto::BaseModelRecipe recipe;
  *recipe.mutable_weights_file() = std::move(weights_file);
  recipe.set_backend_type(args.backend_type);
  recipe.set_performance_hint(args.performance_hint);
  for (int32_t rank : args.supported_ranks) {
    recipe.add_supported_adaptation_ranks(rank);
  }
  recipe.set_max_tokens(args.max_tokens);
  for (proto::BaseModelRecipe::ModelInterface model_interface :
       args.model_interfaces) {
    recipe.add_model_interfaces(model_interface);
  }
  for (proto::PromptTemplateOverride& prompt_template_override :
       args.prompt_template_overrides) {
    *recipe.add_prompt_template_overrides() =
        std::move(prompt_template_override);
  }
  return recipe;
}

proto::AdaptationRecipe AdaptationRecipe(const std::string& base_model_id,
                                         proto::FileReference weights_file) {
  proto::AdaptationRecipe recipe;
  recipe.set_base_model_recipe_id(base_model_id);
  *recipe.mutable_weights_file() = std::move(weights_file);
  return recipe;
}

proto::PostprocessedModelRecipe PostprocessedModelRecipe(
    const std::string& base_model_id,
    const std::string& postprocessor_model_id) {
  proto::PostprocessedModelRecipe recipe;
  recipe.set_base_model_recipe_id(base_model_id);
  recipe.set_postprocessor_model_recipe_id(postprocessor_model_id);
  return recipe;
}

proto::SolutionRecipe SolutionRecipe(
    const std::string& model_recipe_id,
    proto::FileReference config_file,
    proto::SolutionRecipe::ServingPolicy serving_policy) {
  proto::SolutionRecipe recipe;
  recipe.set_model_recipe_id(model_recipe_id);
  *recipe.mutable_config_file() = std::move(config_file);
  if (serving_policy != proto::SolutionRecipe::SERVING_POLICY_UNSPECIFIED) {
    recipe.set_serving_policy(serving_policy);
  }
  return recipe;
}

ManifestBuilder::ManifestBuilder() = default;
ManifestBuilder::~ManifestBuilder() = default;

ManifestBuilder& ManifestBuilder::Add(const std::string& name,
                                      proto::OnDemandComponent component) {
  (*manifest_.mutable_assets()->mutable_on_demand_components())[name] =
      std::move(component);
  return *this;
}

ManifestBuilder& ManifestBuilder::Add(const std::string& name,
                                      proto::BaseModelRecipe recipe) {
  (*manifest_.mutable_recipes()->mutable_base_models())[name] =
      std::move(recipe);
  return *this;
}

ManifestBuilder& ManifestBuilder::Add(const std::string& name,
                                      proto::AdaptationRecipe recipe) {
  (*manifest_.mutable_recipes()->mutable_adaptations())[name] =
      std::move(recipe);
  return *this;
}

ManifestBuilder& ManifestBuilder::Add(const std::string& name,
                                      proto::PostprocessedModelRecipe recipe) {
  (*manifest_.mutable_recipes()->mutable_postprocessed_models())[name] =
      std::move(recipe);
  return *this;
}

ManifestBuilder& ManifestBuilder::Add(const std::string& name,
                                      proto::SolutionRecipe recipe) {
  (*manifest_.mutable_recipes()->mutable_solutions())[name] = std::move(recipe);
  return *this;
}

ManifestBuilder& ManifestBuilder::Add(const DeviceUseCase& device_use_case,
                                      const std::string& solution_recipe_id) {
  proto::DeviceCategoryConfig& config =
      (*manifest_.mutable_category_configs())[base::ToString(
          device_use_case.device)];
  (*config.mutable_use_cases())[device_use_case.use_case]
      .set_solution_recipe_id(solution_recipe_id);
  return *this;
}

ManifestBuilder& ManifestBuilder::Add(
    const std::string& name,
    proto::SolutionRecipe recipe,
    const std::vector<DeviceUseCase>& device_use_cases) {
  Add(name, std::move(recipe));
  for (const auto& device_use_case : device_use_cases) {
    Add(device_use_case, name);
  }
  return *this;
}

ManifestBuilder& ManifestBuilder::Add(const DeviceUseCase& use_case,
                                      proto::SolutionRecipe recipe) {
  std::string recipe_id =
      base::ToString(use_case.device) + "_" + use_case.use_case + "_solution";
  Add(recipe_id, std::move(recipe));
  Add(use_case, recipe_id);
  return *this;
}

ManifestBuilder& ManifestBuilder::SetFeatureConfig(DeviceCategory device,
                                                   const std::string& name,
                                                   proto::Any config) {
  proto::DeviceCategoryConfig& category_config =
      (*manifest_.mutable_category_configs())[base::ToString(device)];
  (*category_config.mutable_feature_configs())[name] = std::move(config);
  return *this;
}

ManifestBuilder& ManifestBuilder::SetValidationTask(
    DeviceCategory device,
    proto::ValidationTask task) {
  proto::DeviceCategoryConfig& category_config =
      (*manifest_.mutable_category_configs())[base::ToString(device)];
  *category_config.mutable_validations() = std::move(task);
  return *this;
}

proto::Manifest ManifestBuilder::Build() {
  return manifest_;
}

}  // namespace optimization_guide
