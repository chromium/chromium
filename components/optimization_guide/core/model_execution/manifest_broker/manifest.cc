// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/task/task_runner.h"
#include "base/trace_event/trace_event.h"
#include "base/version.h"
#include "base/version_info/version_info.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

namespace optimization_guide {

BASE_FEATURE(kOnDeviceWebSpeechPolisherModel,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kOnDeviceModelQuarantine, base::FEATURE_DISABLED_BY_DEFAULT);

namespace {

BASE_FEATURE_PARAM(std::string,
                   kOnDeviceModelQuarantineSolutionRecipeIds,
                   &kOnDeviceModelQuarantine,
                   "solution_recipe_ids",
                   "");

base::expected<Manifest, Manifest::ParseError> ReadManifestFile(
    const base::FilePath& directory,
    DeviceCategory device_category) {
  TRACE_EVENT("optimization_guide", "ReadManifestFile");
  // Unpack and verify model config file.
  std::string binary_manifest_pb;
  if (!base::ReadFileToString(directory.Append(kManifestFileName),
                              &binary_manifest_pb)) {
    return base::unexpected(Manifest::ParseError::kFileNotFound);
  }

  proto::Manifest manifest;
  if (!manifest.ParseFromString(binary_manifest_pb)) {
    return base::unexpected(Manifest::ParseError::kProtoParseError);
  }
  return Manifest::Create(directory, std::move(manifest), device_category);
}

absl::flat_hash_map<std::string, std::string> ComputeAssetIdByPublicKey(
    const proto::Assets& assets) {
  absl::flat_hash_map<std::string, std::string> asset_id_by_public_key;
  for (const auto& [id, component] : assets.on_demand_components()) {
    asset_id_by_public_key[component.public_key()] = id;
  }
  return asset_id_by_public_key;
}

proto::DeviceCategoryConfig SelectDeviceCategoryConfig(
    const proto::Manifest& manifest,
    DeviceCategory device_category) {
  auto it = manifest.category_configs().find(base::ToString(device_category));
  if (it == manifest.category_configs().end()) {
    return {};
  }
  return it->second;
}

// Validates that all identifiers are unique across all types.
std::optional<Manifest::ParseError> CheckUniqueIdentifiers(
    const proto::Manifest& manifest) {
  absl::flat_hash_set<std::string> asset_identifiers;
  asset_identifiers.emplace(kManifestAssetName);
  // Check that all asset ids are unique.
  for (const auto& [id, _] : manifest.assets().on_demand_components()) {
    if (!asset_identifiers.insert(id).second) {
      return Manifest::ParseError::kDuplicateIdentifier;
    }
  }

  absl::flat_hash_set<std::string> model_identifiers;
  for (const auto& [id, _] : manifest.recipes().adaptations()) {
    if (!model_identifiers.insert(id).second) {
      return Manifest::ParseError::kDuplicateIdentifier;
    }
  }
  for (const auto& [id, _] : manifest.recipes().postprocessed_models()) {
    if (!model_identifiers.insert(id).second) {
      return Manifest::ParseError::kDuplicateIdentifier;
    }
  }
  for (const auto& [id, _] : manifest.recipes().base_models()) {
    if (!model_identifiers.insert(id).second) {
      return Manifest::ParseError::kDuplicateIdentifier;
    }
  }

  return std::nullopt;
}

// Validates that all referenced identifiers exist and are of the correct type.
std::optional<Manifest::ParseError> ValidateReferences(
    const proto::Manifest& manifest) {
  const proto::Recipes& recipes = manifest.recipes();
  const auto& on_demand_components = manifest.assets().on_demand_components();
  for (const auto& [_, solution] : manifest.recipes().solutions()) {
    if (!recipes.adaptations().contains(solution.model_recipe_id()) &&
        !recipes.postprocessed_models().contains(solution.model_recipe_id()) &&
        !recipes.base_models().contains(solution.model_recipe_id())) {
      return Manifest::ParseError::kMissingIdentifier;
    }
    // Temporarily require solution configs to live in the manifest asset.
    // Moving configs to separate components later will require dedicated
    // handling for that asset, so callers may assume this invariant if they
    // document the dependency.
    if (solution.config_file().asset_id() != kManifestAssetName) {
      return Manifest::ParseError::kMissingIdentifier;
    }
  }

  for (const auto& [_, adaptation] : manifest.recipes().adaptations()) {
    if (!recipes.base_models().contains(adaptation.base_model_recipe_id())) {
      return Manifest::ParseError::kMissingIdentifier;
    }
    if (!on_demand_components.contains(adaptation.weights_file().asset_id())) {
      return Manifest::ParseError::kMissingIdentifier;
    }
  }

  for (const auto& [_, postprocessed_model] :
       manifest.recipes().postprocessed_models()) {
    if (!recipes.base_models().contains(
            postprocessed_model.base_model_recipe_id())) {
      return Manifest::ParseError::kMissingIdentifier;
    }
    if (!recipes.base_models().contains(
            postprocessed_model.postprocessor_model_recipe_id())) {
      return Manifest::ParseError::kMissingIdentifier;
    }
  }

  for (const auto& [_, base_model] : manifest.recipes().base_models()) {
    if (!on_demand_components.contains(base_model.weights_file().asset_id())) {
      return Manifest::ParseError::kMissingIdentifier;
    }
  }

  for (const auto& [category, config] : manifest.category_configs()) {
    for (const auto& [use_case, use_case_config] : config.use_cases()) {
      if (!recipes.solutions().contains(use_case_config.solution_recipe_id())) {
        return Manifest::ParseError::kMissingIdentifier;
      }
    }
  }

  return std::nullopt;
}

void RecordPromptTemplateOverrideSkipReason(
    Manifest::PromptTemplateOverrideSkipReason reason) {
  base::UmaHistogramEnumeration(
      "OnDeviceModel.PromptTemplate.ManifestOverrideSkipReason", reason);
}

bool IsValidRelativePath(std::string_view relative_path) {
  if (relative_path.empty() || !base::IsStringASCII(relative_path) ||
      relative_path.starts_with('/') ||
      relative_path.find('\0') != std::string_view::npos ||
      relative_path.find_first_of("\\:") != std::string_view::npos) {
    return false;
  }
  return !base::FilePath::FromASCII(relative_path).ReferencesParent();
}

std::string_view StripWildcardSuffix(std::string_view wildcard_string) {
  if (wildcard_string.ends_with(".*")) {
    return wildcard_string.substr(0, wildcard_string.size() - 2);
  }
  return wildcard_string;
}

// Prunes each reachable base model recipe's `prompt_template_overrides` down to
// at most the first valid entry matching `chrome_version`. Invalid or
// unsupported entries are skipped with UMA rather than returning a ParseError
// so a bad override never rejects the whole manifest and leaves all on-device
// features unavailable.
void ResolvePromptTemplateOverrides(proto::Recipes& recipes,
                                    const base::Version& chrome_version) {
  CHECK(chrome_version.IsValid());
  for (auto& [model_id, base_model] : *recipes.mutable_base_models()) {
    if (base_model.prompt_template_overrides().empty()) {
      continue;
    }

    std::optional<proto::PromptTemplateOverride> selected;
    for (const auto& entry : base_model.prompt_template_overrides()) {
      if (entry.template_id().empty()) {
        DVLOG(1) << "Skipping prompt template override for base model "
                 << model_id << ": empty template_id";
        RecordPromptTemplateOverrideSkipReason(
            Manifest::PromptTemplateOverrideSkipReason::kEmptyTemplateId);
        continue;
      }
      if (entry.file().asset_id() != kManifestAssetName) {
        DVLOG(1) << "Skipping prompt template override " << entry.template_id()
                 << " for base model " << model_id << ": unsupported asset_id "
                 << entry.file().asset_id();
        RecordPromptTemplateOverrideSkipReason(
            Manifest::PromptTemplateOverrideSkipReason::kUnsupportedAssetId);
        continue;
      }
      if (!IsValidRelativePath(entry.file().relative_path())) {
        DVLOG(1) << "Skipping prompt template override " << entry.template_id()
                 << " for base model " << model_id << ": invalid relative_path";
        RecordPromptTemplateOverrideSkipReason(
            Manifest::PromptTemplateOverrideSkipReason::kInvalidRelativePath);
        continue;
      }
      const std::string& min_version = entry.min_chrome_version();
      const std::string& max_version = entry.max_chrome_version();
      if (min_version.empty()) {
        DVLOG(1) << "Skipping prompt template override " << entry.template_id()
                 << " for base model " << model_id
                 << ": missing min_chrome_version";
        RecordPromptTemplateOverrideSkipReason(
            Manifest::PromptTemplateOverrideSkipReason::kMissingMinVersion);
        continue;
      }
      if (!base::Version::IsValidWildcardString(min_version) ||
          (!max_version.empty() &&
           !base::Version::IsValidWildcardString(max_version))) {
        DVLOG(1) << "Skipping prompt template override " << entry.template_id()
                 << " for base model " << model_id
                 << ": malformed Chrome version bounds [" << min_version << ", "
                 << max_version << "]";
        RecordPromptTemplateOverrideSkipReason(
            Manifest::PromptTemplateOverrideSkipReason::kMalformedBounds);
        continue;
      }
      if (!max_version.empty()) {
        // The smallest valid version matching `min_version` is its prefix with
        // any trailing ".*" stripped. The range is inverted iff even that
        // minimum version exceeds `max_version`.
        base::Version min_lower(StripWildcardSuffix(min_version));
        if (min_lower.CompareToWildcardString(max_version) > 0) {
          DVLOG(1) << "Skipping prompt template override "
                   << entry.template_id() << " for base model " << model_id
                   << ": inverted Chrome version bounds [" << min_version
                   << ", " << max_version << "]";
          RecordPromptTemplateOverrideSkipReason(
              Manifest::PromptTemplateOverrideSkipReason::kInvertedBounds);
          continue;
        }
      }
      if (!selected.has_value() &&
          chrome_version.CompareToWildcardString(min_version) >= 0 &&
          (max_version.empty() ||
           chrome_version.CompareToWildcardString(max_version) <= 0)) {
        selected = entry;
      }
    }

    base_model.clear_prompt_template_overrides();
    if (selected.has_value()) {
      *base_model.add_prompt_template_overrides() = std::move(*selected);
    }
  }
}

// Replaces references to postprocessed models in solutions with their
// underlying primary base model and removes all postprocessed model recipes.
void DisablePostprocessedModels(proto::Recipes& recipes) {
  for (auto& [_, solution] : *recipes.mutable_solutions()) {
    if (auto it =
            recipes.postprocessed_models().find(solution.model_recipe_id());
        it != recipes.postprocessed_models().end()) {
      solution.set_model_recipe_id(it->second.base_model_recipe_id());
    }
  }
  recipes.clear_postprocessed_models();
}

// Marks solutions listed in `kOnDeviceModelQuarantineSolutionRecipeIds` as
// quarantined in memory.
void ApplyQuarantineOverrides(proto::Recipes& recipes) {
  if (!base::FeatureList::IsEnabled(kOnDeviceModelQuarantine)) {
    return;
  }
  for (const std::string& id :
       base::SplitString(kOnDeviceModelQuarantineSolutionRecipeIds.Get(), ",",
                         base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (auto it = recipes.mutable_solutions()->find(id);
        it != recipes.mutable_solutions()->end()) {
      it->second.set_serving_policy(
          proto::SolutionRecipe::SERVING_POLICY_QUARANTINED);
    }
  }
}

struct References {
  absl::flat_hash_set<std::string> solutions;
  absl::flat_hash_set<std::string> adaptations;
  absl::flat_hash_set<std::string> postprocessed_models;
  absl::flat_hash_set<std::string> base_models;
  absl::flat_hash_set<Manifest::AssetId> assets;

  // Adds references to the solutions for all of the use cases.
  void AddAllUseCases(const proto::DeviceCategoryConfig& config) {
    for (const auto& [_, use_case_config] : config.use_cases()) {
      solutions.insert(use_case_config.solution_recipe_id());
    }
  }

  // Adds all of the recipes and assets that are needed to support the already
  // referenced recipes.  Recipes should be a valid transitive closure, and
  // references should be valid against the recipes.
  void AddDependencies(const proto::Recipes& recipes) {
    for (const auto& id : solutions) {
      const proto::SolutionRecipe& solution = recipes.solutions().at(id);
      if (recipes.adaptations().contains(solution.model_recipe_id())) {
        adaptations.insert(solution.model_recipe_id());
      } else if (recipes.postprocessed_models().contains(
                     solution.model_recipe_id())) {
        postprocessed_models.insert(solution.model_recipe_id());
      } else {
        base_models.insert(solution.model_recipe_id());
      }
      assets.insert(solution.config_file().asset_id());
    }
    for (const auto& id : adaptations) {
      const proto::AdaptationRecipe& adaptation = recipes.adaptations().at(id);
      base_models.insert(adaptation.base_model_recipe_id());
      assets.insert(adaptation.weights_file().asset_id());
    }
    for (const auto& id : postprocessed_models) {
      const proto::PostprocessedModelRecipe& postprocessed_model =
          recipes.postprocessed_models().at(id);
      base_models.insert(postprocessed_model.base_model_recipe_id());
      base_models.insert(postprocessed_model.postprocessor_model_recipe_id());
    }
    for (const auto& id : base_models) {
      const proto::BaseModelRecipe& base_model = recipes.base_models().at(id);
      assets.insert(base_model.weights_file().asset_id());
    }
  }

  // Constructs a new Recipes message with only the referenced recipes.
  proto::Recipes CopyReferencedRecipes(const proto::Recipes& original) {
    proto::Recipes referenced;
    for (const auto& id : solutions) {
      referenced.mutable_solutions()->emplace(id, original.solutions().at(id));
    }
    for (const auto& id : adaptations) {
      referenced.mutable_adaptations()->emplace(id,
                                                original.adaptations().at(id));
    }
    for (const auto& id : postprocessed_models) {
      referenced.mutable_postprocessed_models()->emplace(
          id, original.postprocessed_models().at(id));
    }
    for (const auto& id : base_models) {
      referenced.mutable_base_models()->emplace(id,
                                                original.base_models().at(id));
    }
    return referenced;
  }

  // Constructs a new Assets message with only the referenced assets.
  proto::Assets CopyReferencedAssets(const proto::Assets& original) {
    proto::Assets referenced;
    for (const auto& id : assets) {
      if (id == kManifestAssetName) {
        continue;
      }
      referenced.mutable_on_demand_components()->emplace(
          id, original.on_demand_components().at(id));
    }
    return referenced;
  }
};

// Validates that there are no two components with the same public key.
// This would cause a conflict, as we can only download one version of a
// component.
std::optional<Manifest::ParseError> ValidateUniqueComponent(
    const proto::Assets& assets) {
  absl::flat_hash_set<std::string> public_keys;
  for (const auto& [id, component] : assets.on_demand_components()) {
    if (!public_keys.insert(component.public_key()).second) {
      return Manifest::ParseError::kConflictingComponent;
    }
  }
  return std::nullopt;
}

absl::flat_hash_map<Manifest::SolutionRecipeId,
                    absl::flat_hash_set<Manifest::AssetId>>
ComputeRequiredAssetsBySolution(const proto::Recipes& recipes) {
  absl::flat_hash_map<Manifest::SolutionRecipeId,
                      absl::flat_hash_set<Manifest::AssetId>>
      result;
  for (const auto& [solution_id, _] : recipes.solutions()) {
    References references;
    references.solutions.insert(solution_id);
    references.AddDependencies(recipes);
    result.emplace(solution_id, std::move(references.assets));
  }
  return result;
}

// LINT.IfChange(OnDeviceBaseModelEnum)
OnDeviceBaseModel ConvertProtoToBaseModel(proto::ModelId model_id) {
  switch (model_id) {
    case proto::MODEL_ID_V3_NANO_CPU:
      return OnDeviceBaseModel::kV3NanoCpu;
    case proto::MODEL_ID_V3_NANO_GPU:
      return OnDeviceBaseModel::kV3NanoGpu;
    case proto::MODEL_ID_GEMMA_4:
      return OnDeviceBaseModel::kGemma4;
    case proto::MODEL_ID_GEMMA_4_4B:
      return OnDeviceBaseModel::kGemma4_4B;
    case proto::MODEL_ID_GEMMA_4_12B:
      return OnDeviceBaseModel::kGemma4_12B;
    case proto::MODEL_ID_CLASSIFIER:
      return OnDeviceBaseModel::kClassifier;
    case proto::MODEL_ID_LANGUAGE_DETECTION:
      return OnDeviceBaseModel::kLanguageDetection;
    case proto::MODEL_ID_PROOFREADER_SMALL_EXPERT:
      return OnDeviceBaseModel::kProofreaderSmallExpert;
    case proto::MODEL_ID_SPEECH_RECOGNITION_SMALL_EXPERT:
      return OnDeviceBaseModel::kSpeechRecognitionSmallExpert;
    case proto::MODEL_ID_SPEECH_RECOGNITION_POLISHER:
      return OnDeviceBaseModel::kSpeechRecognitionPolisher;
    case proto::MODEL_ID_SUMMARIZER_SMALL_EXPERT:
      return OnDeviceBaseModel::kSummarizerSmallExpert;
    case proto::MODEL_ID_LAYA_EN_WINT8:
      return OnDeviceBaseModel::kLayaEnWint8;
    case proto::MODEL_ID_LAYA_ML_WINT8:
      return OnDeviceBaseModel::kLayaMlWint8;
    case proto::MODEL_ID_UNSPECIFIED:
    default:
      return OnDeviceBaseModel::kUnknown;
  }
}
// LINT.ThenChange(//components/optimization_guide/proto/manifest.proto:OnDeviceBaseModelEnum)

// LINT.IfChange(OnDeviceModelCategory)
std::optional<OnDeviceModelCategory> ConvertProtoToModelCategory(
    proto::ModelCategory proto_category) {
  switch (proto_category) {
    case proto::MODEL_CATEGORY_GENERAL_PURPOSE:
      return OnDeviceModelCategory::kGeneralPurpose;
    case proto::MODEL_CATEGORY_PROOFREADING:
      return OnDeviceModelCategory::kProofreading;
    case proto::MODEL_CATEGORY_SUMMARIZING:
      return OnDeviceModelCategory::kSummarizing;
    case proto::MODEL_CATEGORY_SPEECH_RECOGNITION:
      return OnDeviceModelCategory::kLiveTranscription;
    case proto::MODEL_CATEGORY_UNSPECIFIED:
    default:
      return std::nullopt;
  }
}
// LINT.ThenChange(//components/optimization_guide/proto/manifest.proto:OnDeviceModelCategory)

// TODO(crbug.com/582309438): Remove once a new manifest populating
// `OnDemandComponent::ui_metadata` is synced.
std::optional<proto::ModelCategory> GetLegacyModelCategory(
    OnDeviceBaseModel base_model) {
  switch (base_model) {
    case OnDeviceBaseModel::kGemma4:
    case OnDeviceBaseModel::kV3NanoGpu:
    case OnDeviceBaseModel::kV3NanoCpu:
      return proto::MODEL_CATEGORY_GENERAL_PURPOSE;
    case OnDeviceBaseModel::kProofreaderSmallExpert:
      return proto::MODEL_CATEGORY_PROOFREADING;
    case OnDeviceBaseModel::kSummarizerSmallExpert:
      return proto::MODEL_CATEGORY_SUMMARIZING;
    case OnDeviceBaseModel::kSpeechRecognitionSmallExpert:
      return proto::MODEL_CATEGORY_SPEECH_RECOGNITION;
    case OnDeviceBaseModel::kUnknown:
    case OnDeviceBaseModel::kGemma4_4B:
    case OnDeviceBaseModel::kGemma4_12B:
    case OnDeviceBaseModel::kClassifier:
    case OnDeviceBaseModel::kLanguageDetection:
    case OnDeviceBaseModel::kSpeechRecognitionPolisher:
    case OnDeviceBaseModel::kLayaEnWint8:
    case OnDeviceBaseModel::kLayaMlWint8:
      return std::nullopt;
  }
}

// TODO(crbug.com/582309438): Remove once a new manifest populating
// `OnDemandComponent::ui_metadata` is synced.
std::string_view GetLegacyModelDisplayName(OnDeviceBaseModel base_model) {
  switch (base_model) {
    case OnDeviceBaseModel::kGemma4:
      return "Gemma 4";
    case OnDeviceBaseModel::kV3NanoGpu:
    case OnDeviceBaseModel::kV3NanoCpu:
      return "Gemini Nano";
    case OnDeviceBaseModel::kProofreaderSmallExpert:
    case OnDeviceBaseModel::kSummarizerSmallExpert:
      return "Gemma 197M";
    case OnDeviceBaseModel::kSpeechRecognitionSmallExpert:
      return "Gemma 500M";
    case OnDeviceBaseModel::kUnknown:
    case OnDeviceBaseModel::kGemma4_4B:
    case OnDeviceBaseModel::kGemma4_12B:
    case OnDeviceBaseModel::kClassifier:
    case OnDeviceBaseModel::kLanguageDetection:
    case OnDeviceBaseModel::kSpeechRecognitionPolisher:
    case OnDeviceBaseModel::kLayaEnWint8:
    case OnDeviceBaseModel::kLayaMlWint8:
      return {};
  }
}

// Validates that any component specifying a UI category also provides a
// non-empty display name.
std::optional<Manifest::ParseError> ValidateUiMetadata(
    const proto::Assets& assets) {
  for (const auto& [_, component] : assets.on_demand_components()) {
    if (component.ui_metadata().category() !=
            proto::MODEL_CATEGORY_UNSPECIFIED &&
        component.ui_metadata().display_name().empty()) {
      return Manifest::ParseError::kInvalidUiMetadata;
    }
  }
  return std::nullopt;
}

// Validates that every on-demand component specifies a valid, non-zero
// canonical `base::Version` string as its target version.
std::optional<Manifest::ParseError> ValidateTargetVersions(
    const proto::Assets& assets) {
  for (const auto& [_, component] : assets.on_demand_components()) {
    base::Version version(component.target_version());
    if (!version.IsValid() ||
        version.GetString() != component.target_version() ||
        std::ranges::all_of(version.components(),
                            [](uint32_t c) { return c == 0; })) {
      return Manifest::ParseError::kInvalidTargetVersion;
    }
  }
  return std::nullopt;
}

// Populates `ui_metadata` from hardcoded legacy mappings for components in
// legacy manifests that set neither `model_id` nor `ui_metadata`.
// TODO(crbug.com/582309438): Remove once a new manifest populating
// `OnDemandComponent::ui_metadata` is synced.
void PatchLegacyUiMetadata(proto::Assets& assets) {
  for (auto& [asset_id, component] : *assets.mutable_on_demand_components()) {
    if (component.model_id() != proto::MODEL_ID_UNSPECIFIED ||
        component.ui_metadata().category() !=
            proto::MODEL_CATEGORY_UNSPECIFIED ||
        !component.ui_metadata().display_name().empty()) {
      continue;
    }
    OnDeviceBaseModel base_model = ConvertComponentKeyToEnum(asset_id);
    std::optional<proto::ModelCategory> category =
        GetLegacyModelCategory(base_model);
    if (!category.has_value()) {
      continue;
    }
    proto::ModelUiMetadata* ui_metadata = component.mutable_ui_metadata();
    ui_metadata->set_category(*category);
    ui_metadata->set_display_name(
        std::string(GetLegacyModelDisplayName(base_model)));
  }
}

}  // namespace

std::ostream& operator<<(std::ostream& stream, DeviceCategory device_category) {
  switch (device_category) {
    case DeviceCategory::kGpuHighTier:
      stream << "gpu_high_tier";
      break;
    case DeviceCategory::kGpuLowTier:
      stream << "gpu_low_tier";
      break;
    case DeviceCategory::kCpu:
      stream << "cpu";
      break;
  }
  return stream;
}

// static
base::expected<Manifest, Manifest::ParseError> Manifest::Create(
    const base::FilePath& directory,
    proto::Manifest manifest,
    DeviceCategory device_category) {
  return CreateInternal(directory, std::move(manifest), device_category,
                        version_info::GetVersion());
}

// static
base::expected<Manifest, Manifest::ParseError> Manifest::CreateForTesting(
    const base::FilePath& directory,
    proto::Manifest manifest,
    DeviceCategory device_category,
    const base::Version& chrome_version) {
  return CreateInternal(directory, std::move(manifest), device_category,
                        chrome_version);
}

// static
base::expected<Manifest, Manifest::ParseError> Manifest::CreateInternal(
    const base::FilePath& directory,
    proto::Manifest manifest,
    DeviceCategory device_category,
    const base::Version& chrome_version) {
  if (auto error = CheckUniqueIdentifiers(manifest); error.has_value()) {
    return base::unexpected(error.value());
  }

  if (auto error = ValidateReferences(manifest); error.has_value()) {
    return base::unexpected(error.value());
  }

  if (auto error = ValidateUiMetadata(manifest.assets()); error.has_value()) {
    return base::unexpected(error.value());
  }

  if (auto error = ValidateTargetVersions(manifest.assets());
      error.has_value()) {
    return base::unexpected(error.value());
  }

  if (!base::FeatureList::IsEnabled(kOnDeviceWebSpeechPolisherModel)) {
    DisablePostprocessedModels(*manifest.mutable_recipes());
  }

  proto::DeviceCategoryConfig device_category_config =
      SelectDeviceCategoryConfig(manifest, device_category);

  // Narrow down the recipe maps to only those recipes that are reachable for
  // the use cases relevant to the device category.
  References references;
  references.AddAllUseCases(device_category_config);
  references.AddDependencies(manifest.recipes());
  proto::Recipes recipes = references.CopyReferencedRecipes(manifest.recipes());
  ApplyQuarantineOverrides(recipes);
  ResolvePromptTemplateOverrides(recipes, chrome_version);
  proto::Assets assets = references.CopyReferencedAssets(manifest.assets());
  if (auto error = ValidateUniqueComponent(assets); error.has_value()) {
    return base::unexpected(error.value());
  }

  PatchLegacyUiMetadata(assets);

  return Manifest(directory, std::move(device_category_config),
                  std::move(recipes), std::move(assets));
}

void Manifest::Load(
    base::TaskRunner& task_runner,
    const base::FilePath& directory,
    DeviceCategory device_category,
    base::OnceCallback<void(base::expected<Manifest, ParseError>)> callback) {
  task_runner.PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ReadManifestFile, directory, device_category),
      std::move(callback));
}

Manifest::Manifest(Manifest::UninstallReason uninstall_reason)
    : uninstall_reason_(uninstall_reason) {}
Manifest::Manifest(base::FilePath directory,
                   proto::DeviceCategoryConfig device_category_config,
                   proto::Recipes recipes,
                   proto::Assets assets)
    : directory_(std::move(directory)),
      device_category_config_(std::move(device_category_config)),
      recipes_(std::move(recipes)),
      assets_(std::move(assets)),
      asset_id_by_public_key_(ComputeAssetIdByPublicKey(assets_)),
      required_assets_by_solution_(ComputeRequiredAssetsBySolution(recipes_)) {}

Manifest::~Manifest() = default;

Manifest::Manifest(const Manifest&) = default;
Manifest& Manifest::operator=(const Manifest&) = default;
Manifest::Manifest(Manifest&&) = default;
Manifest& Manifest::operator=(Manifest&&) = default;

bool Manifest::HasAssets() const {
  return !assets_.on_demand_components().empty();
}

const proto::OnDemandComponent* Manifest::GetAssetById(
    const AssetId& asset_id) const {
  auto it = assets_.on_demand_components().find(asset_id);
  if (it == assets_.on_demand_components().end()) {
    return nullptr;
  }
  return &it->second;
}

const proto::OnDemandComponent* Manifest::GetAssetByPublicKey(
    const std::string& public_key) const {
  auto it = asset_id_by_public_key_.find(public_key);
  if (it == asset_id_by_public_key_.end()) {
    return nullptr;
  }
  return &assets_.on_demand_components().at(it->second);
}

std::vector<Manifest::UseCaseName> Manifest::GetUseCasesRequiringAsset(
    const AssetId& asset_id) const {
  std::vector<UseCaseName> use_cases;
  for (const auto& [use_case_name, use_case_config] :
       device_category_config_.use_cases()) {
    if (required_assets_by_solution_.at(use_case_config.solution_recipe_id())
            .contains(asset_id)) {
      use_cases.push_back(use_case_name);
    }
  }
  return use_cases;
}

bool Manifest::IsSolutionQuarantined(
    const SolutionRecipeId& solution_id) const {
  auto it = recipes_.solutions().find(solution_id);
  return it != recipes_.solutions().end() &&
         it->second.serving_policy() ==
             proto::SolutionRecipe::SERVING_POLICY_QUARANTINED;
}

base::optional_ref<const absl::flat_hash_set<Manifest::AssetId>>
Manifest::GetRequiredAssetsForSolution(
    const SolutionRecipeId& solution_id) const {
  auto it = required_assets_by_solution_.find(solution_id);
  if (it == required_assets_by_solution_.end()) {
    return std::nullopt;
  }
  return it->second;
}

base::optional_ref<const absl::flat_hash_set<Manifest::AssetId>>
Manifest::GetRequiredAssets(const UseCaseName& use_case) const {
  auto it = device_category_config_.use_cases().find(use_case);
  if (it == device_category_config_.use_cases().end()) {
    return std::nullopt;
  }
  return GetRequiredAssetsForSolution(it->second.solution_recipe_id());
}

absl::flat_hash_set<Manifest::AssetId> Manifest::GetRequiredAssets(
    const std::vector<UseCaseName>& use_cases) const {
  absl::flat_hash_set<AssetId> assets;
  for (const auto& use_case : use_cases) {
    if (base::optional_ref<const absl::flat_hash_set<AssetId>> required =
            GetRequiredAssets(use_case)) {
      assets.insert(required->begin(), required->end());
    }
  }
  return assets;
}

const proto::PromptTemplateOverride* Manifest::GetPromptTemplateOverride(
    const std::string& base_model_id) const {
  auto it = recipes_.base_models().find(base_model_id);
  if (it == recipes_.base_models().end() ||
      it->second.prompt_template_overrides().empty()) {
    return nullptr;
  }
  return &it->second.prompt_template_overrides(0);
}

OnDeviceBaseModel GetBaseModelForComponent(
    const std::string& asset_id,
    const proto::OnDemandComponent& component) {
  if (component.model_id() != proto::MODEL_ID_UNSPECIFIED) {
    return ConvertProtoToBaseModel(component.model_id());
  }
  return ConvertComponentKeyToEnum(asset_id);
}

std::optional<ManifestUiMetadata> GetManifestUiMetadata(
    const proto::OnDemandComponent& component) {
  std::optional<OnDeviceModelCategory> category =
      ConvertProtoToModelCategory(component.ui_metadata().category());
  if (!category.has_value() || component.ui_metadata().display_name().empty()) {
    return std::nullopt;
  }
  return ManifestUiMetadata{
      .category = *category,
      .display_name = component.ui_metadata().display_name(),
  };
}

}  // namespace optimization_guide
