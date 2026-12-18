// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_H_

#include <optional>
#include <string>
#include <vector>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/task/task_runner.h"
#include "base/types/expected.h"
#include "base/types/optional_ref.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom-shared.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

namespace optimization_guide {

// Controls whether the optional polisher postprocessor model is enabled for
// speech recognition solutions in the manifest.
BASE_DECLARE_FEATURE(kOnDeviceWebSpeechPolisherModel);

// Global emergency killswitch that marks matching `Recipes.solutions` keys as
// quarantined in memory via the `solution_recipe_ids` feature param.
BASE_DECLARE_FEATURE(kOnDeviceModelQuarantine);

enum class DeviceCategory {
  kGpuHighTier = 1,
  kGpuLowTier = 2,
  kCpu = 3,
};

// Stringifies a device category as a key into the manifest's category_configs.
extern std::ostream& operator<<(std::ostream& stream,
                                DeviceCategory device_category);

inline constexpr std::string kManifestAssetName = "manifest";
// File name of the manifest proto within the manifest component directory.
inline constexpr const base::FilePath::CharType kManifestFileName[] =
    FILE_PATH_LITERAL("manifest.binarypb");

// Manifest is a C++ representation of the manifest proto. It provides APIs for
// getting the information needed by the model broker implementation.
//
// Invariants for all valid `Manifest` instances:
// - Model weight assets (`BaseModelRecipe::weights_file`,
//   `AdaptationRecipe::weights_file`) always reference an
//   `on_demand_components` asset (never `kManifestAssetName`).
// - `SolutionRecipe::config_file` always references `kManifestAssetName`.
//   Note: this second constraint is temporary; configs may move to separate
//   components later with dedicated handling, so code assuming it should
//   document the dependency.
class Manifest final {
 public:
  using AssetId = std::string;
  using SolutionRecipeId = std::string;
  using UseCaseName = std::string;

  enum class ParseError {
    kFileNotFound,
    kProtoParseError,
    kDuplicateIdentifier,
    kMissingIdentifier,
    kConflictingComponent,
    kInvalidUiMetadata,
    kInvalidTargetVersion,
  };

  // LINT.IfChange(UninstallReason)
  enum class UninstallReason {
    kUnknown = 0,
    kInsufficientDisk = 1,
    kDisallowedByPolicy = 2,
    kDeviceNotCapable = 3,
    // kParseError = 4,  // Obsolete: load errors no longer uninstall assets.
    kDisallowedByUser = 5,
    kObsolete = 6,
    kEvicted = 7,
    kUserRequested = 8,
    kInterruptedUninstallOrInvalidDir = 9,
    kTargetVersionChanged = 10,
    kIncompleteDownload = 11,
    kMaxValue = kIncompleteDownload,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OnDeviceModelUninstallReason)

  // Reasons a PromptTemplateOverride entry in a reachable BaseModelRecipe was
  // skipped during manifest resolution. These values are persisted to logs.
  // Entries should not be renumbered and numeric values should never be reused.
  // LINT.IfChange(PromptTemplateOverrideSkipReason)
  enum class PromptTemplateOverrideSkipReason {
    kMissingMinVersion = 0,
    kMalformedBounds = 1,
    kInvertedBounds = 2,
    kEmptyTemplateId = 3,
    kInvalidRelativePath = 4,
    kUnsupportedAssetId = 5,
    kMaxValue = kUnsupportedAssetId,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/on_device_model/enums.xml:PromptTemplateOverrideSkipReason)

  static base::expected<Manifest, ParseError> Create(
      const base::FilePath& directory,
      proto::Manifest manifest,
      DeviceCategory device_category);

  static base::expected<Manifest, ParseError> CreateForTesting(
      const base::FilePath& directory,
      proto::Manifest manifest,
      DeviceCategory device_category,
      const base::Version& chrome_version);

  static void Load(
      base::TaskRunner& task_runner,
      const base::FilePath& directory,
      DeviceCategory device_category,
      base::OnceCallback<void(base::expected<Manifest, ParseError>)> callback);

  // Constructs an empty manifest indicating no recipes are supported and all
  // assets should be uninstalled, for the indicated `uninstall_reason`.
  explicit Manifest(UninstallReason uninstall_reason);
  ~Manifest();

  Manifest(const Manifest&);
  Manifest& operator=(const Manifest&);
  Manifest(Manifest&&);
  Manifest& operator=(Manifest&&);

  // Returns true if the manifest defines any assets.
  bool HasAssets() const;

  UninstallReason uninstall_reason() const { return uninstall_reason_; }

  // Returns the OnDemandComponent for the given asset ID, or nullptr if it is
  // not found in the manifest.
  const proto::OnDemandComponent* GetAssetById(const AssetId& asset_id) const;

  // Returns the OnDemandComponent for the given public key, or nullptr if it is
  // not found in the manifest.
  const proto::OnDemandComponent* GetAssetByPublicKey(
      const std::string& public_key) const;

  // Returns the names of all use cases in the device category config that
  // require `asset_id`.
  std::vector<UseCaseName> GetUseCasesRequiringAsset(
      const AssetId& asset_id) const;

  // Returns true if `solution_id` is quarantined by the manifest or via
  // `kOnDeviceModelQuarantine`.
  bool IsSolutionQuarantined(const SolutionRecipeId& solution_id) const;

  // Returns the identifiers of the Assets required by `solution_id`, or nullopt
  // if `solution_id` is not defined in the narrowed manifest.
  base::optional_ref<const absl::flat_hash_set<AssetId>>
  GetRequiredAssetsForSolution(const SolutionRecipeId& solution_id) const;

  // Returns the identifiers of the Assets required for a single use case's
  // configured solution. Returns nullopt if the use case is not defined in the
  // manifest.
  base::optional_ref<const absl::flat_hash_set<AssetId>> GetRequiredAssets(
      const UseCaseName& use_case) const;
  // Returns the identifiers of all of the Assets for the given use_cases.
  // If a use case is not defined in the manifest, it is ignored.
  absl::flat_hash_set<AssetId> GetRequiredAssets(
      const std::vector<UseCaseName>& use_cases) const;

  const proto::DeviceCategoryConfig& GetDeviceCategoryConfig() const {
    return device_category_config_;
  }
  const proto::Recipes& GetRecipes() const { return recipes_; }
  const proto::Assets& GetAssets() const { return assets_; }
  const base::FilePath& GetDirectory() const { return directory_; }

  // Returns the resolved PromptTemplateOverride for `base_model_id` matching
  // the running Chrome version, or nullptr if none matched.
  const proto::PromptTemplateOverride* GetPromptTemplateOverride(
      const std::string& base_model_id) const;

 private:
  static base::expected<Manifest, ParseError> CreateInternal(
      const base::FilePath& directory,
      proto::Manifest manifest,
      DeviceCategory device_category,
      const base::Version& chrome_version);

  Manifest(base::FilePath directory,
           proto::DeviceCategoryConfig device_category_config,
           proto::Recipes recipes,
           proto::Assets assets);

  base::FilePath directory_;
  // Manifest content narrowed down to what is relevant for the device category.
  proto::DeviceCategoryConfig device_category_config_;
  proto::Recipes recipes_;
  proto::Assets assets_;
  // A map from public key to the factory's manifest's OnDemandComponent.
  absl::flat_hash_map<std::string, std::string> asset_id_by_public_key_;
  // Precomputed required assets for each solution in `recipes_`.
  absl::flat_hash_map<SolutionRecipeId, absl::flat_hash_set<AssetId>>
      required_assets_by_solution_;

  // The reason to give for uninstalling an asset not listed in this manifest.
  UninstallReason uninstall_reason_ = UninstallReason::kObsolete;
};

struct ManifestUiMetadata {
  OnDeviceModelCategory category;
  std::string display_name;
};

// Resolves the OnDeviceBaseModel for a manifest component, preferring the
// explicit `component.model_id()` field and falling back to `asset_id` for
// legacy manifests.
// TODO(crbug.com/582309438): Remove fallback once a new manifest is synced.
OnDeviceBaseModel GetBaseModelForComponent(
    const std::string& asset_id,
    const proto::OnDemandComponent& component);

// Returns parsed UI metadata for `component` if its `category` is recognized
// and its `display_name` is non-empty, or std::nullopt otherwise.
std::optional<ManifestUiMetadata> GetManifestUiMetadata(
    const proto::OnDemandComponent& component);

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_H_
