// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_SOLUTION_FACTORY_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_SOLUTION_FACTORY_H_

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/model_broker_impl.h"
#include "components/optimization_guide/core/model_execution/on_device_model_access_controller.h"
#include "components/optimization_guide/core/model_execution/performance_class.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom-shared.h"
#include "services/on_device_model/public/cpp/model_assets.h"
#include "services/on_device_model/public/cpp/service_client.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"

namespace optimization_guide {

// Feature and parameter controlling the idle timeout before loaded on-device
// models (base models and adaptations) disconnect and unload.
// NOTE: This feature and parameter are actively used by automated benchmarks
// and tests (e.g. Web-Workloads ChiaPerf, see crbug.com/562517320) via
// `--enable-features=OnDeviceModelIdleTimeout:on_device_model_idle_timeout/10s`
// to lower model offload latency between test runs. Do not remove as a dead
// feature.
BASE_DECLARE_FEATURE(kOnDeviceModelIdleTimeout);
extern const base::FeatureParam<base::TimeDelta> kOnDeviceModelIdleTimeoutParam;

// Feature and parameter controlling deletion of a model's compiled caches when
// none of the use cases that need the model were used within the period. The
// model weights are kept; the caches are rebuilt on the next load.
BASE_DECLARE_FEATURE(kOnDeviceModelCacheEviction);
extern const base::FeatureParam<base::TimeDelta>
    kOnDeviceModelCacheEvictionUnusedPeriod;

// Returns the fingerprint used to validate weight caches for a model recipe
// with `backend_type`. Weight cache files are shared across backends, so this
// makes sure a cache written by one backend is invalidated before another
// backend uses it.
const char* GetWeightCacheFingerprint(
    proto::BaseModelRecipe::BackendType backend_type);

struct SolutionStates;
class UsageTracker;

class ManifestSolutionFactory {
 public:
  enum class AssetUnavailableReason {
    kUninitialized,
    kNotDownloaded,
    kDownloading,
    kInsufficientDiskSpace,
    kFailed,
    kMeteredNetwork,
  };
  struct AssetInfo {
    base::FilePath path;
  };
  using AssetState = base::expected<AssetInfo, AssetUnavailableReason>;

  struct BaseModelState {
    BaseModelState();
    ~BaseModelState();
    BaseModelState(const BaseModelState& other) = delete;
    BaseModelState& operator=(const BaseModelState& other) = delete;
    BaseModelState(BaseModelState&& other);
    BaseModelState& operator=(BaseModelState&& other);

    mojo::Remote<on_device_model::mojom::OnDeviceModel> remote_;
    mojo::Remote<on_device_model::mojom::DecisionModel> decision_remote_;
    std::optional<bool> has_caches;
  };

  struct AdaptationState {
    AdaptationState();
    ~AdaptationState();
    AdaptationState(const AdaptationState& other) = delete;
    AdaptationState& operator=(const AdaptationState& other) = delete;
    AdaptationState(AdaptationState&& other);
    AdaptationState& operator=(AdaptationState&& other);

    mojo::Remote<on_device_model::mojom::OnDeviceModel> remote_;
  };

  struct PostprocessedModelState {
    PostprocessedModelState();
    ~PostprocessedModelState();
    PostprocessedModelState(const PostprocessedModelState& other) = delete;
    PostprocessedModelState& operator=(const PostprocessedModelState& other) =
        delete;
    PostprocessedModelState(PostprocessedModelState&& other);
    PostprocessedModelState& operator=(PostprocessedModelState&& other);

    mojo::Remote<on_device_model::mojom::OnDeviceModel> remote_;
  };

  ManifestSolutionFactory(const Manifest& manifest,
                          SolutionStates& solutions,
                          ModelBrokerImpl& broker_impl,
                          UsageTracker& usage_tracker,
                          on_device_model::ServiceClient& service_client,
                          OnDeviceModelAccessController& access_controller,
                          PerformanceClassifier& performance_classifier,
                          base::OnceClosure on_init_complete,
                          base::RepeatingClosure on_solutions_updated);
  ~ManifestSolutionFactory();

  // Notifies the factory of a change in an asset's state.
  // This will may cause the factory to emit new Solutions.
  void UpdateAssetState(const std::string& asset_id, AssetState new_state);
  bool IsAssetInitialized(const std::string& asset_id) const;
  void UpdateFreeDiskSpace(std::optional<base::ByteSize> free_disk_space);

  // Flush all use cases and emit new solutions for any that are now available.
  void UpdateSolutions();

  // Get debug info about the current models.
  std::vector<std::pair<mojom::BrokerModelInfoPtr, base::FilePath>>
  GetBrokerModels() const;

  // Returns whether any base model, adaptation, or postprocessed model
  // currently has an active loaded model remote.
  bool HasLoadedModel() const;

 private:
  class Solution;

  // Finishes handling an asset state update and notifies `on_asset_init_` if
  // this was the asset's initial state transition.
  void OnAssetStateUpdated(bool is_initial_state);

  // Returns whether all required assets for `solution_id` are available.
  bool AreAllAssetsAvailable(
      const Manifest::SolutionRecipeId& solution_id) const;

  // Returns true if `solution_id`'s config is ready and all required assets
  // are available. Does not apply Quarantine checks.
  bool IsSolutionReady(const Manifest::SolutionRecipeId& solution_id) const;

  // Attempts to construct a Solution for `solution_id` implementing
  // `use_case_name`.
  ModelBrokerImpl::MaybeSolution TryCreateSolutionForRecipe(
      const std::string& use_case_name,
      const Manifest::SolutionRecipeId& solution_id);

  // Checks asset readiness/errors for `solution_id`, returning the eligibility
  // reason if any asset is unavailable or nullopt if all are ready.
  std::optional<OnDeviceModelEligibilityReason> GetUnavailableAssetsReason(
      const std::string& use_case_name,
      const Manifest::SolutionRecipeId& solution_id) const;

  // Unloads models and resets state associated with the given asset.
  void UnloadAsset(const std::string& asset_id);

  // Resolves a file reference to a file path.
  // Returns nullopt if the asset is not available.
  std::optional<base::FilePath> ResolveFile(
      const proto::FileReference& file) const;

  // Arrange for Solution configs stored in the given asset to be loaded.
  void LoadSolutionConfigsFrom(const std::string& asset_id,
                               base::OnceClosure on_complete);

  // Arrange for the SolutionState to be loaded from its config file.
  void LoadSolutionConfig(const std::string& solution_id,
                          const base::FilePath& config_path,
                          base::OnceClosure on_complete);

  // Creates a solution for the given use case, if possible.
  ModelBrokerImpl::MaybeSolution CreateSolutionForUseCase(
      const std::string& use_case_name);

  // Resolves the base model recipe ID for a given solution recipe ID,
  // unwrapping adaptations and postprocessed models.
  const std::string& GetBaseModelRecipeId(const std::string& solution_id) const;

  // Logs the model's version, backend and cache configuration to the
  // optimization guide internals page.
  void LogBaseModelInitialization(const std::string& model_id,
                                  const proto::BaseModelRecipe& recipe,
                                  const BaseModelState& state) const;

  // Gets or loads the model.
  mojo::Remote<on_device_model::mojom::OnDeviceModel>& GetOrLoadModel(
      const std::string& model_id);
  mojo::Remote<on_device_model::mojom::DecisionModel>& GetOrLoadDecisionModel(
      const std::string& model_id);

  void LoadBaseModel(const std::string& model_id, BaseModelState& state);
  void LoadDecisionModel(const std::string& model_id, BaseModelState& state);
  void LoadAdaptation(const std::string& model_id, AdaptationState& state);
  void LoadPostProcessor(const std::string& model_id,
                         PostprocessedModelState& state);

  // Called when a base model disconnects unexpectedly.
  void OnBaseModelDisconnect(const std::string& model_id,
                             uint32_t reason,
                             const std::string& description);

  // Called when a postprocessed model disconnects unexpectedly.
  void OnPostprocessedModelDisconnect(const std::string& model_id,
                                      uint32_t reason,
                                      const std::string& description);

  on_device_model::ModelAssetPaths GetModelAssetPaths(
      const proto::BaseModelRecipe& recipe) const;
  void CheckCachesExist(const std::string& asset_id,
                        base::OnceClosure on_complete);
  // Returns whether the caches built from `asset_id` should be deleted because
  // no use case requiring it was used recently.
  bool ShouldEvictCaches(const std::string& asset_id) const;
  void OnCachesExistChecked(const std::string& model_id,
                            base::OnceClosure on_complete,
                            bool caches_exist);

  const raw_ref<const Manifest> manifest_;
  const raw_ref<SolutionStates> solutions_;
  const raw_ref<ModelBrokerImpl> broker_impl_;
  const raw_ref<on_device_model::ServiceClient> service_client_;
  const raw_ref<UsageTracker> usage_tracker_;
  const raw_ref<OnDeviceModelAccessController> access_controller_;
  const raw_ref<PerformanceClassifier> performance_classifier_;

  base::flat_map<std::string, AssetState> assets_;
  base::flat_map<std::string, BaseModelState> base_models_;
  base::flat_map<std::string, AdaptationState> adaptations_;
  base::flat_map<std::string, PostprocessedModelState> postprocessed_models_;

  base::RepeatingClosure on_asset_init_;
  base::RepeatingClosure on_solutions_updated_;

  std::optional<base::ByteSize> free_disk_space_;
  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<ManifestSolutionFactory> weak_ptr_factory_{this};
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_MANIFEST_SOLUTION_FACTORY_H_
