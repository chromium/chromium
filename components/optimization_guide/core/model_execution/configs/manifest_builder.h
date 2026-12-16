// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_CONFIGS_MANIFEST_BUILDER_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_CONFIGS_MANIFEST_BUILDER_H_

#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/proto/manifest.pb.h"

namespace optimization_guide {

// Well-known use case names.
inline constexpr char kLanguageModelUseCase[] = "language_model";
inline constexpr char kProofreaderUseCase[] = "proofreader";
inline constexpr char kSummarizerUseCase[] = "summarizer";
inline constexpr char kWriterUseCase[] = "writer";

proto::ModelUiMetadata ModelUiMetadata(proto::ModelCategory category,
                                       const std::string& display_name);

proto::OnDemandComponent OnDemandComponent(const std::string& public_key,
                                           const std::string& target_version);

proto::OnDemandComponent OnDemandComponent(
    const std::string& public_key,
    const std::string& target_version,
    proto::ModelId model_id,
    std::optional<proto::ModelUiMetadata> ui_metadata = std::nullopt);

proto::FileReference FileReference(const std::string& asset_id,
                                   const std::string& relative_path);

inline proto::FileReference ManifestFileReference(
    const std::string& relative_path) {
  return FileReference(kManifestAssetName, relative_path);
}

proto::PromptTemplateOverride PromptTemplateOverride(
    proto::FileReference file,
    const std::string& template_id,
    const std::string& min_chrome_version,
    const std::string& max_chrome_version = "");

struct BaseModelRecipeArgs {
  BaseModelRecipeArgs(
      proto::BaseModelRecipe::BackendType backend_type,
      proto::BaseModelRecipe::PerformanceHint performance_hint,
      std::vector<int32_t> supported_ranks,
      int32_t max_tokens,
      std::vector<proto::BaseModelRecipe::ModelInterface> model_interfaces = {},
      std::vector<proto::PromptTemplateOverride> prompt_template_overrides =
          {});
  ~BaseModelRecipeArgs();
  BaseModelRecipeArgs(const BaseModelRecipeArgs&);
  BaseModelRecipeArgs& operator=(const BaseModelRecipeArgs&);

  proto::BaseModelRecipe::BackendType backend_type;
  proto::BaseModelRecipe::PerformanceHint performance_hint;
  std::vector<int32_t> supported_ranks;
  int32_t max_tokens;
  std::vector<proto::BaseModelRecipe::ModelInterface> model_interfaces;
  std::vector<proto::PromptTemplateOverride> prompt_template_overrides;
};

proto::BaseModelRecipe BaseModelRecipe(proto::FileReference weights_file,
                                       BaseModelRecipeArgs args);

proto::AdaptationRecipe AdaptationRecipe(const std::string& base_model_id,
                                         proto::FileReference weights_file);

proto::PostprocessedModelRecipe PostprocessedModelRecipe(
    const std::string& base_model_id,
    const std::string& postprocessor_model_id);

proto::SolutionRecipe SolutionRecipe(
    const std::string& model_recipe_id,
    proto::FileReference config_file,
    proto::SolutionRecipe::ServingPolicy serving_policy =
        proto::SolutionRecipe::SERVING_POLICY_UNSPECIFIED);

// Declares a 'use_case' on 'device'.
struct DeviceUseCase {
  DeviceCategory device;
  std::string use_case;
};

// Builder for a Manifest proto.
class ManifestBuilder {
 public:
  ManifestBuilder();
  ~ManifestBuilder();

  ManifestBuilder& Add(const std::string& name,
                       proto::OnDemandComponent component);

  ManifestBuilder& Add(const std::string& name, proto::BaseModelRecipe recipe);

  ManifestBuilder& Add(const std::string& name, proto::AdaptationRecipe recipe);

  ManifestBuilder& Add(const std::string& name,
                       proto::PostprocessedModelRecipe recipe);

  ManifestBuilder& Add(const std::string& name, proto::SolutionRecipe recipe);

  ManifestBuilder& Add(const DeviceUseCase& device_use_case,
                       const std::string& solution_recipe_id);

  // Declares a recipe and the use cases it serves.
  ManifestBuilder& Add(const std::string& name,
                       proto::SolutionRecipe recipe,
                       const std::vector<DeviceUseCase>& device_use_cases);

  // Declares a device-specific use case.
  ManifestBuilder& Add(const DeviceUseCase& use_case,
                       proto::SolutionRecipe recipe);

  ManifestBuilder& SetFeatureConfig(DeviceCategory device,
                                    const std::string& name,
                                    proto::Any config);

  ManifestBuilder& SetValidationTask(DeviceCategory device,
                                     proto::ValidationTask task);

  proto::Manifest Build();

 private:
  proto::Manifest manifest_;
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_CONFIGS_MANIFEST_BUILDER_H_
