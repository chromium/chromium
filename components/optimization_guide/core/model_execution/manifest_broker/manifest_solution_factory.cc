// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_solution_factory.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

#include "base/barrier_closure.h"
#include "base/byte_size.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/thread_pool.h"
#include "base/trace_event/trace_event.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/disk_space_status.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/solution_states.h"
#include "components/optimization_guide/core/model_execution/on_device_model_feature_adapter.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/core/model_execution/performance_class.h"
#include "components/optimization_guide/core/model_execution/usage_tracker.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/proto/model_execution.pb.h"
#include "mojo/public/cpp/bindings/message.h"
#include "services/on_device_model/public/cpp/capabilities.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/cpp/model_assets.h"

namespace optimization_guide {

// Feature and parameter controlling the idle timeout before loaded on-device
// models (base models and adaptations) disconnect and unload.
// NOTE: This feature and parameter are actively used by automated benchmarks
// and tests (e.g. Web-Workloads ChiaPerf, see crbug.com/562517320) via
// `--enable-features=OnDeviceModelIdleTimeout:on_device_model_idle_timeout/10s`
// to lower model offload latency between test runs. Do not remove as a dead
// feature.
BASE_FEATURE(kOnDeviceModelIdleTimeout, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta> kOnDeviceModelIdleTimeoutParam{
    &kOnDeviceModelIdleTimeout, "on_device_model_idle_timeout",
    base::Minutes(1)};

BASE_FEATURE(kOnDeviceModelCacheEviction, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta>
    kOnDeviceModelCacheEvictionUnusedPeriod{&kOnDeviceModelCacheEviction,
                                            "unused_period", base::Days(30)};

// TODO(crbug.com/585215282): Remove backend weight-cache fingerprinting once
// ML Drift validates a backend header and truncates open cache FDs on rebuild.
const char* GetWeightCacheFingerprint(
    proto::BaseModelRecipe::BackendType backend_type) {
  // Keep in sync with `ConvertBackendType`, which falls back to GPU.
  return backend_type == proto::BaseModelRecipe::BACKEND_TYPE_CPU ? "cpu"
                                                                  : "gpu";
}

namespace {

// Returns whether any of the caches in `paths` exist. If `evict` is true, the
// caches and their fingerprint files are deleted first.
bool CheckCachesExistOnWorkerThread(
    const on_device_model::ModelAssetPaths& paths,
    bool evict) {
  bool caches_exist = false;
  for (const auto& path :
       {paths.cache, paths.program_cache, paths.encoder_cache,
        paths.adapter_cache, paths.mtp_drafter_cache,
        paths.mtp_drafter_program_cache}) {
    if (path.empty()) {
      continue;
    }
    if (evict) {
      base::DeleteFile(path);
      base::DeleteFile(on_device_model::GetCacheFingerprintPath(path));
    }
    if (base::GetFileSize(path).value_or(0) > 0) {
      caches_exist = true;
    }
  }
  return caches_exist;
}

ml::ModelBackendType ConvertBackendType(
    proto::BaseModelRecipe::BackendType type) {
  switch (type) {
    case proto::BaseModelRecipe::BACKEND_TYPE_GPU:
      return ml::ModelBackendType::kGpuBackend;
    case proto::BaseModelRecipe::BACKEND_TYPE_CPU:
      return ml::ModelBackendType::kCpuBackend;
    default:
      return ml::ModelBackendType::kGpuBackend;
  }
}

ml::ModelPerformanceHint ConvertPerformanceHint(
    proto::BaseModelRecipe::PerformanceHint hint) {
  switch (hint) {
    case proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE:
      return ml::ModelPerformanceHint::kFastestInference;
    case proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY:
      return ml::ModelPerformanceHint::kHighestQuality;
    default:
      // Default to something reasonable if unspecified, though explicit is
      // better.
      return ml::ModelPerformanceHint::kFastestInference;
  }
}

// Returns the priority of `reason`; higher values take precedence when multiple
// required assets are unavailable.
int GetAssetUnavailableReasonPriority(
    ManifestSolutionFactory::AssetUnavailableReason reason) {
  using Reason = ManifestSolutionFactory::AssetUnavailableReason;
  switch (reason) {
    case Reason::kUninitialized:
    case Reason::kNotDownloaded:
      return 0;
    case Reason::kMeteredNetwork:
      return 1;
    case Reason::kInsufficientDiskSpace:
      return 2;
  }
}

base::flat_map<std::string, ManifestSolutionFactory::AssetState> MakeAssetsMap(
    const proto::Assets& assets) {
  std::vector<std::pair<std::string, ManifestSolutionFactory::AssetState>>
      states;
  states.reserve(assets.on_demand_components().size() + 1);
  states.emplace_back(
      kManifestAssetName,
      base::unexpected(
          ManifestSolutionFactory::AssetUnavailableReason::kUninitialized));
  for (const auto& [name, _] : assets.on_demand_components()) {
    states.emplace_back(
        name,
        base::unexpected(
            ManifestSolutionFactory::AssetUnavailableReason::kUninitialized));
  }
  return base::flat_map<std::string, ManifestSolutionFactory::AssetState>(
      std::move(states));
}

base::flat_map<std::string, ManifestSolutionFactory::BaseModelState>
MakeBaseModelsMap(const proto::Recipes& recipes) {
  std::vector<std::pair<std::string, ManifestSolutionFactory::BaseModelState>>
      states;
  states.reserve(recipes.base_models().size());
  for (const auto& [name, recipe] : recipes.base_models()) {
    states.emplace_back(name, ManifestSolutionFactory::BaseModelState());
  }
  return base::flat_map<std::string, ManifestSolutionFactory::BaseModelState>(
      std::move(states));
}

base::flat_map<std::string, ManifestSolutionFactory::AdaptationState>
MakeAdaptationsMap(const proto::Recipes& recipes) {
  std::vector<std::pair<std::string, ManifestSolutionFactory::AdaptationState>>
      states;
  states.reserve(recipes.adaptations().size());
  for (const auto& [name, recipe] : recipes.adaptations()) {
    states.emplace_back(name, ManifestSolutionFactory::AdaptationState());
  }
  return base::flat_map<std::string, ManifestSolutionFactory::AdaptationState>(
      std::move(states));
}

base::flat_map<std::string, ManifestSolutionFactory::PostprocessedModelState>
MakePostprocessedModelsMap(const proto::Recipes& recipes) {
  std::vector<
      std::pair<std::string, ManifestSolutionFactory::PostprocessedModelState>>
      states;
  states.reserve(recipes.postprocessed_models().size());
  for (const auto& [name, recipe] : recipes.postprocessed_models()) {
    states.emplace_back(name,
                        ManifestSolutionFactory::PostprocessedModelState());
  }
  return base::flat_map<std::string,
                        ManifestSolutionFactory::PostprocessedModelState>(
      std::move(states));
}

void CloseAssetsInBackground(on_device_model::ModelAssets assets) {
  // Close the files on a background thread.
  base::ThreadPool::PostTask(FROM_HERE, {base::MayBlock()},
                             base::DoNothingWithBoundArgs(std::move(assets)));
}

void CloseAssetsInBackground(on_device_model::AdaptationAssets assets) {
  // Close the files on a background thread.
  base::ThreadPool::PostTask(FROM_HERE, {base::MayBlock()},
                             base::DoNothingWithBoundArgs(std::move(assets)));
}

mojo_base::ProtoWrapper MakeModelVersions(
    const proto::SolutionConfig& solution_config,
    const Manifest& manifest,
    const std::string& base_model_id) {
  proto::OnDeviceModelVersions model_versions =
      solution_config.model_versions();
  const std::string& base_model_asset_id = manifest.GetRecipes()
                                               .base_models()
                                               .at(base_model_id)
                                               .weights_file()
                                               .asset_id();
  auto* base_model_metadata =
      model_versions.mutable_on_device_model_service_version()
          ->mutable_on_device_base_model_metadata();
  if (base_model_metadata->base_model_name().empty()) {
    base_model_metadata->set_base_model_name(base_model_asset_id);
  }
  if (base_model_metadata->base_model_version().empty()) {
    const auto& components = manifest.GetAssets().on_demand_components();
    if (auto it = components.find(base_model_asset_id);
        it != components.end()) {
      base_model_metadata->set_base_model_version(it->second.target_version());
    }
  }
  return mojo_base::ProtoWrapper(model_versions);
}

}  // namespace

// A Solution for backed by a ManifestSolutionFactory.
class ManifestSolutionFactory::Solution : public ModelBrokerImpl::Solution {
 public:
  // Constructs a Solution for the given `solution_id`.
  // Constructing this implies all of the required assets are available.
  Solution(base::WeakPtr<ManifestSolutionFactory> factory,
           std::string solution_id)
      : ModelBrokerImpl::Solution(
            factory->solutions_->states.at(solution_id).id),
        factory_(std::move(factory)),
        solution_id_(std::move(solution_id)) {
    CHECK(!id().is_null());
    ++factory_->solutions_->states.at(solution_id_).active_count;
  }

  ~Solution() override {
    if (factory_) {
      int& active_count =
          factory_->solutions_->states.at(solution_id_).active_count;
      CHECK_GT(active_count, 0);
      --active_count;
      // TODO(crbug.com/582837652): Trigger cleanups when active_count hits 0.
    }
  }

  const proto::SolutionRecipe& recipe() const {
    return factory_->manifest_->GetRecipes().solutions().at(solution_id_);
  }

  const SolutionState& state() const {
    return factory_->solutions_->states.at(solution_id_);
  }

  bool IsValid() const override {
    return factory_ && factory_->IsSolutionReady(solution_id_);
  }

  mojom::ModelSolutionConfigPtr MakeConfig() const override {
    if (!IsValid()) {
      return nullptr;
    }
    auto config = mojom::ModelSolutionConfig::New();
    config->feature_config = mojo_base::ProtoWrapper(state().config.feature());
    config->model_versions =
        MakeModelVersions(state().config, *factory_->manifest_,
                          factory_->GetBaseModelRecipeId(solution_id_));
    config->model_capabilities = GetCapabilities();
    config->supports_decision_sessions = SupportsModelInterface(
        proto::BaseModelRecipe::MODEL_INTERFACE_DECISION);
    return config;
  }

  on_device_model::Capabilities GetCapabilities() const override {
    if (!IsValid()) {
      return {};
    }
    on_device_model::Capabilities capabilities;
    for (int c : state().config.capabilities()) {
      switch (c) {
        case proto::OnDeviceModelCapability::
            ON_DEVICE_MODEL_CAPABILITY_IMAGE_INPUT:
          capabilities.Put(on_device_model::CapabilityFlags::kImageInput);
          break;
        case proto::OnDeviceModelCapability::
            ON_DEVICE_MODEL_CAPABILITY_AUDIO_INPUT:
          capabilities.Put(on_device_model::CapabilityFlags::kAudioInput);
          break;
        case proto::OnDeviceModelCapability::
            ON_DEVICE_MODEL_CAPABILITY_THINKING:
          capabilities.Put(on_device_model::CapabilityFlags::kThinking);
          break;
        default:
          break;
      }
    }
    return capabilities;
  }

  void CreateSession(
      mojo::PendingReceiver<on_device_model::mojom::Session> pending,
      on_device_model::mojom::SessionParamsPtr params) override {
    if (!IsValid()) {
      return;
    }
    if (!SupportsModelInterface(
            proto::BaseModelRecipe::MODEL_INTERFACE_LANGUAGE)) {
      mojo::ReportBadMessage(base::StrCat(
          {"Model recipe ", factory_->GetBaseModelRecipeId(solution_id_),
           " does not support the language interface"}));
      return;
    }
    factory_->GetOrLoadModel(recipe().model_recipe_id())
        ->StartSession(std::move(pending), std::move(params));
  }

  void CreateDecisionSession(
      on_device_model::mojom::DecisionQueryPtr query,
      mojo::PendingReceiver<on_device_model::mojom::DecisionSession> pending)
      override {
    if (!IsValid()) {
      return;
    }
    if (!SupportsModelInterface(
            proto::BaseModelRecipe::MODEL_INTERFACE_DECISION)) {
      mojo::ReportBadMessage(base::StrCat(
          {"Model recipe ", factory_->GetBaseModelRecipeId(solution_id_),
           " does not support the decision interface"}));
      return;
    }
    factory_->GetOrLoadDecisionModel(recipe().model_recipe_id())
        ->StartSession(std::move(query), std::move(pending));
  }

  void ReportHealthyCompletion() override {
    TRACE_EVENT("optimization_guide",
                "ManifestSolutionFactory::Solution::ReportHealthyCompletion");
    if (!factory_) {
      return;
    }
    factory_->access_controller_->OnResponseCompleted();
  }

  bool SupportsModelInterface(
      proto::BaseModelRecipe::ModelInterface required_interface) const {
    // `GetOrLoadDecisionModel()` only loads base models, not adaptations or
    // postprocessed models of a base model with the decision interface.
    if (required_interface ==
            proto::BaseModelRecipe::MODEL_INTERFACE_DECISION &&
        !factory_->base_models_.contains(recipe().model_recipe_id())) {
      return false;
    }
    const std::string& base_model_id =
        factory_->GetBaseModelRecipeId(solution_id_);
    const auto& base_model_recipe =
        factory_->manifest_->GetRecipes().base_models().at(base_model_id);
    if (base_model_recipe.model_interfaces().empty()) {
      return required_interface ==
             proto::BaseModelRecipe::MODEL_INTERFACE_LANGUAGE;
    }
    return std::ranges::contains(base_model_recipe.model_interfaces(),
                                 static_cast<int>(required_interface));
  }

 private:
  base::WeakPtr<ManifestSolutionFactory> factory_;
  std::string solution_id_;
};

ManifestSolutionFactory::BaseModelState::BaseModelState() = default;
ManifestSolutionFactory::BaseModelState::~BaseModelState() = default;
ManifestSolutionFactory::BaseModelState::BaseModelState(
    BaseModelState&& other) = default;
ManifestSolutionFactory::BaseModelState&
ManifestSolutionFactory::BaseModelState::operator=(BaseModelState&& other) =
    default;

ManifestSolutionFactory::AdaptationState::AdaptationState() = default;
ManifestSolutionFactory::AdaptationState::~AdaptationState() = default;
ManifestSolutionFactory::AdaptationState::AdaptationState(
    AdaptationState&& other) = default;
ManifestSolutionFactory::AdaptationState&
ManifestSolutionFactory::AdaptationState::operator=(AdaptationState&& other) =
    default;

ManifestSolutionFactory::PostprocessedModelState::PostprocessedModelState() =
    default;
ManifestSolutionFactory::PostprocessedModelState::~PostprocessedModelState() =
    default;
ManifestSolutionFactory::PostprocessedModelState::PostprocessedModelState(
    PostprocessedModelState&& other) = default;
ManifestSolutionFactory::PostprocessedModelState&
ManifestSolutionFactory::PostprocessedModelState::operator=(
    PostprocessedModelState&& other) = default;

ManifestSolutionFactory::ManifestSolutionFactory(
    const Manifest& manifest,
    SolutionStates& solutions,
    ModelBrokerImpl& broker_impl,
    UsageTracker& usage_tracker,
    on_device_model::ServiceClient& service_client,
    OnDeviceModelAccessController& access_controller,
    PerformanceClassifier& performance_classifier,
    base::OnceClosure on_init_complete,
    base::RepeatingClosure on_solutions_updated)
    : manifest_(manifest),
      solutions_(solutions),
      broker_impl_(broker_impl),
      service_client_(service_client),
      usage_tracker_(usage_tracker),
      access_controller_(access_controller),
      performance_classifier_(performance_classifier),
      assets_(MakeAssetsMap(manifest_->GetAssets())),
      base_models_(MakeBaseModelsMap(manifest_->GetRecipes())),
      adaptations_(MakeAdaptationsMap(manifest_->GetRecipes())),
      postprocessed_models_(
          MakePostprocessedModelsMap(manifest_->GetRecipes())),
      on_asset_init_(
          base::BarrierClosure(assets_.size(), std::move(on_init_complete))),
      on_solutions_updated_(std::move(on_solutions_updated)) {}
ManifestSolutionFactory::~ManifestSolutionFactory() = default;

void ManifestSolutionFactory::UpdateAssetState(const std::string& asset_id,
                                               AssetState new_state) {
  TRACE_EVENT("optimization_guide", "ManifestSolutionFactory::UpdateAssetState",
              "asset_id", asset_id, "is_available", new_state.has_value());
  CHECK(new_state != base::unexpected(AssetUnavailableReason::kUninitialized));
  auto it = assets_.find(asset_id);
  // We already know all possible assets from the manifest.
  CHECK(it != assets_.end());

  const bool was_available = it->second.has_value();
  if (was_available && new_state.has_value()) {
    // Ignore duplicate notifications that an asset is available.
    return;
  }

  // Call UpdateSolutions (and track initialization progress on the initial
  // state transition) after any config loads complete.
  const bool is_initial_state =
      it->second == base::unexpected(AssetUnavailableReason::kUninitialized);
  base::OnceClosure on_complete =
      base::BindOnce(&ManifestSolutionFactory::OnAssetStateUpdated,
                     weak_ptr_factory_.GetWeakPtr(), is_initial_state);
  it->second = new_state;

  if (it->second.has_value()) {
    // Start loading configs and checking cache existence concurrently.
    base::RepeatingClosure barrier =
        base::BarrierClosure(2, std::move(on_complete));
    CheckCachesExist(asset_id, barrier);
    LoadSolutionConfigsFrom(asset_id, barrier);
  } else {
    if (was_available) {
      UnloadAsset(asset_id);
    }
    // No asset to load things from, so we're done.
    std::move(on_complete).Run();
  }
}

void ManifestSolutionFactory::OnAssetStateUpdated(bool is_initial_state) {
  UpdateSolutions();
  if (is_initial_state) {
    on_asset_init_.Run();
  }
}

bool ManifestSolutionFactory::IsAssetInitialized(
    const std::string& asset_id) const {
  auto it = assets_.find(asset_id);
  return it != assets_.end() &&
         it->second != base::unexpected(AssetUnavailableReason::kUninitialized);
}

bool ManifestSolutionFactory::IsSolutionReady(
    const Manifest::SolutionRecipeId& solution_id) const {
  if (!solutions_->IsConfigReady(solution_id)) {
    return false;
  }
  return AreAllAssetsAvailable(solution_id);
}

bool ManifestSolutionFactory::AreAllAssetsAvailable(
    const Manifest::SolutionRecipeId& solution_id) const {
  auto required_assets = manifest_->GetRequiredAssetsForSolution(solution_id);
  if (!required_assets) {
    return false;
  }
  for (const auto& asset : *required_assets) {
    if (!assets_.at(asset).has_value()) {
      return false;
    }
  }
  return true;
}

void ManifestSolutionFactory::UnloadAsset(const std::string& asset_id) {
  // Reset all objects that depend on the asset.
  for (const auto& [model_id, recipe] : manifest_->GetRecipes().base_models()) {
    if (recipe.weights_file().asset_id() == asset_id) {
      base_models_.at(model_id).remote_.reset();
      base_models_.at(model_id).decision_remote_.reset();
      base_models_.at(model_id).has_caches = std::nullopt;
      for (const auto& [adaptation_id, adaptation_recipe] :
           manifest_->GetRecipes().adaptations()) {
        if (adaptation_recipe.base_model_recipe_id() == model_id) {
          adaptations_.at(adaptation_id).remote_.reset();
        }
      }
      for (const auto& [postprocessed_id, postprocessed_recipe] :
           manifest_->GetRecipes().postprocessed_models()) {
        if (postprocessed_recipe.base_model_recipe_id() == model_id ||
            postprocessed_recipe.postprocessor_model_recipe_id() == model_id) {
          postprocessed_models_.at(postprocessed_id).remote_.reset();
        }
      }
    }
  }
  for (const auto& [adaptation_id, recipe] :
       manifest_->GetRecipes().adaptations()) {
    if (recipe.weights_file().asset_id() == asset_id) {
      adaptations_.at(adaptation_id).remote_.reset();
    }
  }
  for (const auto& [solution_id, recipe] :
       manifest_->GetRecipes().solutions()) {
    if (recipe.config_file().asset_id() == asset_id) {
      solutions_->states.at(solution_id).status = SolutionState::kNotLoaded;
      solutions_->states.at(solution_id).config.Clear();
    }
  }
}

void ManifestSolutionFactory::UpdateFreeDiskSpace(
    std::optional<base::ByteSize> free_disk_space) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  free_disk_space_ = free_disk_space;
  UpdateSolutions();
}

on_device_model::ModelAssetPaths ManifestSolutionFactory::GetModelAssetPaths(
    const proto::BaseModelRecipe& recipe) const {
  on_device_model::ModelAssetPaths paths;
  // We should not get here unless the asset is available.
  paths.weights = *ResolveFile(recipe.weights_file());
  const bool enable_speculative_decoding = base::FeatureList::IsEnabled(
      on_device_model::features::kOnDeviceModelSpeculativeDecoding);
  if (recipe.backend_type() == proto::BaseModelRecipe::BACKEND_TYPE_CPU ||
      base::FeatureList::IsEnabled(
          on_device_model::features::kOnDeviceModelGpuWeightCache)) {
    paths.cache = paths.weights.DirName().Append(kWeightCacheFile);
    if (enable_speculative_decoding) {
      paths.mtp_drafter_cache =
          paths.weights.DirName().Append(kMtpDrafterCacheFile);
    }
  }
  paths.encoder_cache = paths.weights.DirName().Append(kEncoderCacheFile);
  paths.adapter_cache = paths.weights.DirName().Append(kAdapterCacheFile);
  // The backend can change for the same weights (e.g. after the performance
  // class is re-evaluated), so invalidate weight caches written by another
  // backend.
  paths.weight_cache_fingerprint =
      GetWeightCacheFingerprint(recipe.backend_type());
  if (base::FeatureList::IsEnabled(
          on_device_model::features::kOnDeviceModelGpuProgramCache) &&
      recipe.backend_type() == proto::BaseModelRecipe::BACKEND_TYPE_GPU) {
    paths.program_cache = paths.weights.DirName().Append(kProgramCacheFile);
    if (enable_speculative_decoding) {
      paths.mtp_drafter_program_cache =
          paths.weights.DirName().Append(kMtpDrafterProgramCacheFile);
    }
  }
  return paths;
}

void ManifestSolutionFactory::CheckCachesExist(const std::string& asset_id,
                                               base::OnceClosure on_complete) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(assets_.at(asset_id).has_value());
  std::vector<std::string> matching_model_ids;
  for (const auto& [model_id, recipe] : manifest_->GetRecipes().base_models()) {
    if (recipe.weights_file().asset_id() == asset_id) {
      matching_model_ids.push_back(model_id);
    }
  }

  base::RepeatingClosure barrier =
      base::BarrierClosure(matching_model_ids.size(), std::move(on_complete));

  const bool evict = ShouldEvictCaches(asset_id);
  for (const std::string& model_id : matching_model_ids) {
    const auto& recipe = manifest_->GetRecipes().base_models().at(model_id);
    on_device_model::ModelAssetPaths paths = GetModelAssetPaths(recipe);
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(&CheckCachesExistOnWorkerThread, std::move(paths),
                       evict),
        base::BindOnce(&ManifestSolutionFactory::OnCachesExistChecked,
                       weak_ptr_factory_.GetWeakPtr(), model_id, barrier));
  }
}

void ManifestSolutionFactory::OnCachesExistChecked(
    const std::string& model_id,
    base::OnceClosure on_complete,
    bool caches_exist) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(base_models_.contains(model_id));
  const auto& recipe = manifest_->GetRecipes().base_models().at(model_id);
  if (assets_.at(recipe.weights_file().asset_id()).has_value()) {
    // Only update cache status if the model was not uninstalled while checking.
    base_models_.at(model_id).has_caches = caches_exist;
  }
  std::move(on_complete).Run();
}

bool ManifestSolutionFactory::ShouldEvictCaches(
    const std::string& asset_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!base::FeatureList::IsEnabled(kOnDeviceModelCacheEviction)) {
    return false;
  }
  // This runs when the asset becomes available, before any model built from it
  // is loaded, so its cache files are not in use.
  for (const auto& use_case_name :
       manifest_->GetUseCasesRequiringAsset(asset_id)) {
    if (usage_tracker_->WasUseCaseUsedWithin(
            use_case_name, kOnDeviceModelCacheEvictionUnusedPeriod.Get())) {
      return false;
    }
  }
  return true;
}

void ManifestSolutionFactory::UpdateSolutions() {
  TRACE_EVENT("optimization_guide", "ManifestSolutionFactory::UpdateSolutions");
  const auto& use_cases = manifest_->GetDeviceCategoryConfig().use_cases();
  for (const auto& [use_case_name, _] : use_cases) {
    broker_impl_->GetSolutionProvider(use_case_name)
        .Update(CreateSolutionForUseCase(use_case_name));
  }
  for (auto feature : OnDeviceFeatureSet::All()) {
    std::string use_case_name = ToUseCaseName(feature);
    if (!use_cases.contains(use_case_name)) {
      broker_impl_->GetSolutionProvider(use_case_name)
          .Update(base::unexpected(
              OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled));
    }
  }
  if (on_solutions_updated_) {
    on_solutions_updated_.Run();
  }
}

std::vector<std::pair<mojom::BrokerModelInfoPtr, base::FilePath>>
ManifestSolutionFactory::GetBrokerModels() const {
  std::vector<std::pair<mojom::BrokerModelInfoPtr, base::FilePath>> result;
  for (const auto& [model_id, state] : base_models_) {
    const auto& recipe = manifest_->GetRecipes().base_models().at(model_id);
    auto info = mojom::BrokerModelInfo::New();
    info->name = model_id;
    auto it = assets_.find(recipe.weights_file().asset_id());
    base::FilePath path_to_measure;
    if (it != assets_.end() && it->second.has_value()) {
      path_to_measure = it->second->path;
    }
    if (auto path = ResolveFile(recipe.weights_file())) {
      info->weights_path = path->AsUTF8Unsafe();
    }

    switch (recipe.backend_type()) {
      case proto::BaseModelRecipe::BACKEND_TYPE_CPU:
        info->backend_type = "CPU";
        break;
      case proto::BaseModelRecipe::BACKEND_TYPE_GPU:
      default:
        switch (recipe.performance_hint()) {
          case proto::BaseModelRecipe::PERFORMANCE_HINT_HIGHEST_QUALITY:
            info->backend_type = "GPU (highest quality)";
            break;
          case proto::BaseModelRecipe::PERFORMANCE_HINT_FASTEST_INFERENCE:
          default:
            // Default to fastest inference per `ConvertPerformanceHint`.
            info->backend_type = "GPU (fastest inference)";
            break;
        }
        break;
    }

    result.emplace_back(std::move(info), std::move(path_to_measure));
  }
  return result;
}

bool ManifestSolutionFactory::HasLoadedModel() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto is_remote_loaded = [](const auto& remote) {
    return remote.is_bound() && remote.is_connected();
  };
  const auto is_model_loaded = [&](const auto& entry) {
    return is_remote_loaded(entry.second.remote_);
  };
  return std::ranges::any_of(
             base_models_,
             [&](const auto& entry) {
               return is_remote_loaded(entry.second.remote_) ||
                      is_remote_loaded(entry.second.decision_remote_);
             }) ||
         std::ranges::any_of(adaptations_, is_model_loaded) ||
         std::ranges::any_of(postprocessed_models_, is_model_loaded);
}

std::optional<base::FilePath> ManifestSolutionFactory::ResolveFile(
    const proto::FileReference& file) const {
  auto it = assets_.find(file.asset_id());
  if (it == assets_.end() || !it->second.has_value()) {
    return std::nullopt;
  }
  return it->second->path.AppendASCII(file.relative_path());
}

void ManifestSolutionFactory::LoadSolutionConfigsFrom(
    const std::string& asset_id,
    base::OnceClosure on_complete) {
  TRACE_EVENT("optimization_guide",
              "ManifestSolutionFactory::LoadSolutionConfigsFrom", "asset_id",
              asset_id);
  int count = 0;
  for (const auto& [solution_id, recipe] :
       manifest_->GetRecipes().solutions()) {
    if (recipe.config_file().asset_id() == asset_id) {
      ++count;
    }
  }
  base::RepeatingClosure barrier_closure =
      base::BarrierClosure(count, std::move(on_complete));
  for (const auto& [solution_id, recipe] :
       manifest_->GetRecipes().solutions()) {
    if (recipe.config_file().asset_id() == asset_id) {
      LoadSolutionConfig(solution_id, *ResolveFile(recipe.config_file()),
                         barrier_closure);
    }
  }
}

void ManifestSolutionFactory::LoadSolutionConfig(
    const std::string& solution_id,
    const base::FilePath& config_path,
    base::OnceClosure on_complete) {
  TRACE_EVENT("optimization_guide",
              "ManifestSolutionFactory::LoadSolutionConfig", "solution_id",
              solution_id);
  solutions_->states.at(solution_id).status = SolutionState::kLoading;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(
          [](base::FilePath config_path)
              -> std::unique_ptr<proto::SolutionConfig> {
            TRACE_EVENT("optimization_guide",
                        "ManifestSolutionFactory::LoadSolutionConfig");
            std::string config_data;
            if (!base::ReadFileToString(config_path, &config_data)) {
              return nullptr;
            }
            auto config = std::make_unique<proto::SolutionConfig>();
            if (!config->ParseFromString(config_data)) {
              return nullptr;
            }
            return config;
          },
          std::move(config_path)),
      base::BindOnce(
          [](base::WeakPtr<ManifestSolutionFactory> factory,
             const std::string& solution_id,
             std::unique_ptr<proto::SolutionConfig> config) {
            TRACE_EVENT("optimization_guide",
                        "ManifestSolutionFactory::OnSolutionConfigLoaded",
                        "solution_id", solution_id);
            if (!factory) {
              return;
            }
            const auto& recipe =
                factory->manifest_->GetRecipes().solutions().at(solution_id);
            if (!factory->assets_.at(recipe.config_file().asset_id())
                     .has_value()) {
              // Handle the case where the model was uninstalled while loading
              // the config.
              return;
            }
            auto& state = factory->solutions_->states.at(solution_id);
            if (config) {
              state.config = std::move(*config);
              state.status = SolutionState::kReady;
              state.id = factory->broker_impl_->GenerateSolutionId();
            } else {
              state.status = SolutionState::kFailed;
            }
            // Note: There should already be a deferred UpdateSolutions call
            // from UpdateAssetState that will be called after this.
          },
          weak_ptr_factory_.GetWeakPtr(), solution_id)
          .Then(std::move(on_complete)));
}

std::optional<OnDeviceModelEligibilityReason>
ManifestSolutionFactory::GetUnavailableAssetsReason(
    const std::string& use_case_name,
    const Manifest::SolutionRecipeId& solution_id) const {
  auto required_assets = manifest_->GetRequiredAssetsForSolution(solution_id);
  CHECK(required_assets);
  std::optional<AssetUnavailableReason> highest_reason;
  for (const auto& asset : *required_assets) {
    const AssetState& state = assets_.at(asset);
    if (state.has_value()) {
      continue;
    }
    if (!highest_reason ||
        GetAssetUnavailableReasonPriority(state.error()) >
            GetAssetUnavailableReasonPriority(*highest_reason)) {
      highest_reason = state.error();
    }
  }
  if (!highest_reason) {
    return std::nullopt;
  }
  switch (*highest_reason) {
    case AssetUnavailableReason::kInsufficientDiskSpace:
      return OnDeviceModelEligibilityReason::kInsufficientDiskSpace;
    case AssetUnavailableReason::kMeteredNetwork:
      return OnDeviceModelEligibilityReason::kMeteredNetwork;
    case AssetUnavailableReason::kUninitialized:
    case AssetUnavailableReason::kNotDownloaded:
      // `kUninitialized` tracks initial asset state; report the same
      // eligibility as `kNotDownloaded`.
      return usage_tracker_->GetPriority(use_case_name) <
                     UsageTracker::Priority::kBestEffort
                 ? OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed
                 : OnDeviceModelEligibilityReason::kModelToBeInstalled;
  }
}

ModelBrokerImpl::MaybeSolution
ManifestSolutionFactory::TryCreateSolutionForRecipe(
    const std::string& use_case_name,
    const Manifest::SolutionRecipeId& solution_id) {
  if (manifest_->IsSolutionQuarantined(solution_id)) {
    return base::unexpected(
        OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled);
  }
  if (std::optional<OnDeviceModelEligibilityReason> reason =
          GetUnavailableAssetsReason(use_case_name, solution_id)) {
    return base::unexpected(*reason);
  }
  switch (solutions_->states.at(solution_id).status) {
    case SolutionState::kNotLoaded:
    case SolutionState::kLoading:
      return base::unexpected(
          OnDeviceModelEligibilityReason::kModelToBeInstalled);
    case SolutionState::kFailed:
      return base::unexpected(
          OnDeviceModelEligibilityReason::kModelAdaptationNotAvailable);
    case SolutionState::kReady:
      break;
  }

  const std::string& base_model_id = GetBaseModelRecipeId(solution_id);

  const std::optional<bool> has_caches =
      base_models_.at(base_model_id).has_caches;
  if (!has_caches.has_value()) {
    return base::unexpected(
        OnDeviceModelEligibilityReason::kModelToBeInstalled);
  }
  if (!*has_caches && free_disk_space_.has_value() &&
      IsFreeDiskSpaceTooLowForOnDeviceModelCachesBuild(*free_disk_space_)) {
    return base::unexpected(
        OnDeviceModelEligibilityReason::kInsufficientDiskSpaceForCaches);
  }

  // Everything is available, create the solution.
  return std::make_unique<Solution>(weak_ptr_factory_.GetWeakPtr(),
                                    solution_id);
}

ModelBrokerImpl::MaybeSolution
ManifestSolutionFactory::CreateSolutionForUseCase(
    const std::string& use_case_name) {
  auto reason = access_controller_->ShouldStartNewSession();
  if (reason != OnDeviceModelEligibilityReason::kSuccess) {
    return base::unexpected(reason);
  }
  auto use_case_it =
      manifest_->GetDeviceCategoryConfig().use_cases().find(use_case_name);
  if (use_case_it == manifest_->GetDeviceCategoryConfig().use_cases().end()) {
    // Use case not found in manifest.
    return base::unexpected(
        OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled);
  }
  return TryCreateSolutionForRecipe(use_case_name,
                                    use_case_it->second.solution_recipe_id());
}

const std::string& ManifestSolutionFactory::GetBaseModelRecipeId(
    const std::string& solution_id) const {
  const auto& solution_recipe =
      manifest_->GetRecipes().solutions().at(solution_id);
  const std::string* model_recipe_id = &solution_recipe.model_recipe_id();
  if (auto it = manifest_->GetRecipes().adaptations().find(*model_recipe_id);
      it != manifest_->GetRecipes().adaptations().end()) {
    model_recipe_id = &it->second.base_model_recipe_id();
  } else if (auto postprocessed_it =
                 manifest_->GetRecipes().postprocessed_models().find(
                     *model_recipe_id);
             postprocessed_it !=
             manifest_->GetRecipes().postprocessed_models().end()) {
    model_recipe_id = &postprocessed_it->second.base_model_recipe_id();
  }
  return *model_recipe_id;
}

void ManifestSolutionFactory::LogBaseModelInitialization(
    const std::string& model_id,
    const proto::BaseModelRecipe& recipe,
    const BaseModelState& state) const {
  auto* logger = OptimizationGuideLogger::GetInstance();
  if (!logger || !logger->ShouldEnableDebugLogs()) {
    return;
  }
  OPTIMIZATION_GUIDE_LOGGER(
      optimization_guide_common::mojom::LogSource::MODEL_EXECUTION, logger)
      << "Loading model [" << model_id << "] on backend ["
      << (recipe.backend_type() == proto::BaseModelRecipe::BACKEND_TYPE_CPU
              ? "CPU"
              : "GPU")
      << "], max tokens [" << base::NumberToString(recipe.max_tokens())
      << "]; model cache files ["
      << (state.has_caches.value_or(false) ? "exist" : "do not exist")
      << "], GPU weight cache ["
      << (base::FeatureList::IsEnabled(
              on_device_model::features::kOnDeviceModelGpuWeightCache)
              ? "enabled"
              : "disabled")
      << "], GPU program cache ["
      << (base::FeatureList::IsEnabled(
              on_device_model::features::kOnDeviceModelGpuProgramCache)
              ? "enabled"
              : "disabled")
      << "]";
}

mojo::Remote<on_device_model::mojom::OnDeviceModel>&
ManifestSolutionFactory::GetOrLoadModel(const std::string& model_id) {
  if (auto it = base_models_.find(model_id); it != base_models_.end()) {
    auto& state = it->second;
    if (!state.remote_) {
      LoadBaseModel(model_id, state);
    }
    return state.remote_;
  }
  if (auto it = adaptations_.find(model_id); it != adaptations_.end()) {
    auto& state = it->second;
    if (!state.remote_) {
      LoadAdaptation(model_id, state);
    }
    return state.remote_;
  }
  if (auto it = postprocessed_models_.find(model_id);
      it != postprocessed_models_.end()) {
    auto& state = it->second;
    if (!state.remote_) {
      LoadPostProcessor(model_id, state);
    }
    return state.remote_;
  }
  NOTREACHED();
}

mojo::Remote<on_device_model::mojom::DecisionModel>&
ManifestSolutionFactory::GetOrLoadDecisionModel(const std::string& model_id) {
  auto it = base_models_.find(model_id);
  CHECK(it != base_models_.end());
  auto& state = it->second;
  if (!state.decision_remote_) {
    LoadDecisionModel(model_id, state);
  }
  return state.decision_remote_;
}

void ManifestSolutionFactory::LoadBaseModel(const std::string& model_id,
                                            BaseModelState& state) {
  TRACE_EVENT("optimization_guide", "ManifestSolutionFactory::LoadBaseModel",
              "model_id", model_id);
  const auto& recipe = manifest_->GetRecipes().base_models().at(model_id);
  on_device_model::ModelAssetPaths paths = GetModelAssetPaths(recipe);

  LogBaseModelInitialization(model_id, recipe, state);

  service_client_->AddPendingUsage();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&on_device_model::LoadModelAssets, std::move(paths)),
      base::BindOnce(
          [](base::WeakPtr<ManifestSolutionFactory> factory,
             const std::string& model_id,
             mojo::PendingReceiver<on_device_model::mojom::OnDeviceModel> model,
             on_device_model::ModelAssets assets) {
            TRACE_EVENT("optimization_guide",
                        "ManifestSolutionFactory::OnBaseModelAssetsLoaded",
                        "model_id", model_id);
            if (!factory) {
              CloseAssetsInBackground(std::move(assets));
              return;
            }
            const auto& recipe =
                factory->manifest_->GetRecipes().base_models().at(model_id);
            if (!factory->assets_.at(recipe.weights_file().asset_id())
                     .has_value() ||
                !factory->base_models_.at(model_id).remote_.is_bound()) {
              // Handle the case where the model was uninstalled while loading
              // assets.
              CloseAssetsInBackground(std::move(assets));
              factory->service_client_->RemovePendingUsage();
              return;
            }
            auto params = on_device_model::mojom::LoadModelParams::New();
            params->max_tokens = recipe.max_tokens();
            if (params->max_tokens == 0) {
              LOG(ERROR) << "Model recipe " << model_id << " has 0 max_tokens, "
                         << "using fallback value " << kOnDeviceModelMaxTokens;
              params->max_tokens = kOnDeviceModelMaxTokens;
            }
            params->performance_hint =
                ConvertPerformanceHint(recipe.performance_hint());
            params->vram_mb =
                factory->performance_classifier_->GetDeviceVramMb();
            for (int32_t rank : recipe.supported_adaptation_ranks()) {
              params->adaptation_ranks.push_back(rank);
            }
            params->backend_type = ConvertBackendType(recipe.backend_type());
            params->assets = std::move(assets);
            factory->service_client_->Get()->LoadModel(
                std::move(params), std::move(model), base::DoNothing());
            factory->service_client_->RemovePendingUsage();
          },
          weak_ptr_factory_.GetWeakPtr(), model_id,
          state.remote_.BindNewPipeAndPassReceiver()));
  state.remote_.set_disconnect_with_reason_handler(
      base::BindOnce(&ManifestSolutionFactory::OnBaseModelDisconnect,
                     base::Unretained(this), model_id));
  state.remote_.reset_on_idle_timeout(kOnDeviceModelIdleTimeoutParam.Get());
}

void ManifestSolutionFactory::LoadAdaptation(const std::string& model_id,
                                             AdaptationState& state) {
  TRACE_EVENT("optimization_guide", "ManifestSolutionFactory::LoadAdaptation",
              "model_id", model_id);
  const auto& recipe = manifest_->GetRecipes().adaptations().at(model_id);
  on_device_model::AdaptationAssetPaths paths;
  // We should not get here unless the asset is available.
  paths.weights = *ResolveFile(recipe.weights_file());

  // TODO(holte): Warm up base model remote and add pending usage for
  // adaptations.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&on_device_model::LoadAdaptationAssets, std::move(paths)),
      base::BindOnce(
          [](base::WeakPtr<ManifestSolutionFactory> factory,
             const std::string& model_id,
             mojo::PendingReceiver<on_device_model::mojom::OnDeviceModel> model,
             on_device_model::AdaptationAssets assets) {
            TRACE_EVENT("optimization_guide",
                        "ManifestSolutionFactory::OnAdaptationAssetsLoaded",
                        "model_id", model_id);
            if (!factory) {
              CloseAssetsInBackground(std::move(assets));
              return;
            }
            const auto& recipe =
                factory->manifest_->GetRecipes().adaptations().at(model_id);
            if (!factory->assets_.at(recipe.weights_file().asset_id())
                     .has_value() ||
                !factory->adaptations_.at(model_id).remote_.is_bound()) {
              // Handle the case where the model was uninstalled while loading
              // assets.
              CloseAssetsInBackground(std::move(assets));
              return;
            }
            auto params = on_device_model::mojom::LoadAdaptationParams::New();
            params->assets = std::move(assets);
            factory->GetOrLoadModel(recipe.base_model_recipe_id())
                ->LoadAdaptation(std::move(params), std::move(model),
                                 base::DoNothing());
            // TODO(holte): Remove pending usage for adaptations.
          },
          weak_ptr_factory_.GetWeakPtr(), model_id,
          state.remote_.BindNewPipeAndPassReceiver()));
  state.remote_.reset_on_disconnect();
  state.remote_.reset_on_idle_timeout(kOnDeviceModelIdleTimeoutParam.Get());
}

void ManifestSolutionFactory::LoadPostProcessor(
    const std::string& model_id,
    PostprocessedModelState& state) {
  TRACE_EVENT("optimization_guide",
              "ManifestSolutionFactory::LoadPostProcessor", "model_id",
              model_id);
  const auto& recipe =
      manifest_->GetRecipes().postprocessed_models().at(model_id);
  const std::string& postprocessor_id = recipe.postprocessor_model_recipe_id();
  const auto& postprocessor_recipe =
      manifest_->GetRecipes().base_models().at(postprocessor_id);
  on_device_model::ModelAssetPaths full_paths =
      GetModelAssetPaths(postprocessor_recipe);
  // Only populate `weights` and `cache` so `LoadModelAssets` does not create
  // or open unused `encoder_cache`, `adapter_cache`, or `program_cache` files.
  on_device_model::ModelAssetPaths paths;
  paths.weights = std::move(full_paths.weights);
  paths.cache = std::move(full_paths.cache);
  paths.weight_cache_fingerprint =
      std::move(full_paths.weight_cache_fingerprint);

  LogBaseModelInitialization(postprocessor_id, postprocessor_recipe,
                             base_models_.at(postprocessor_id));

  // Warm up the base model remote concurrently while loading the postprocessor
  // assets.
  // Ideally we should prevent the base model remote from idling out before
  // `LoadModelAssets` completes.
  GetOrLoadModel(recipe.base_model_recipe_id());
  service_client_->AddPendingUsage();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&on_device_model::LoadModelAssets, std::move(paths)),
      base::BindOnce(
          [](base::WeakPtr<ManifestSolutionFactory> factory,
             const std::string& model_id,
             mojo::PendingReceiver<on_device_model::mojom::OnDeviceModel> model,
             on_device_model::ModelAssets assets) {
            TRACE_EVENT("optimization_guide",
                        "ManifestSolutionFactory::OnPostProcessorAssetsLoaded",
                        "model_id", model_id);
            if (!factory) {
              CloseAssetsInBackground(std::move(assets));
              return;
            }
            const auto& recipe =
                factory->manifest_->GetRecipes().postprocessed_models().at(
                    model_id);
            const auto& postprocessor_recipe =
                factory->manifest_->GetRecipes().base_models().at(
                    recipe.postprocessor_model_recipe_id());
            if (!factory->assets_
                     .at(postprocessor_recipe.weights_file().asset_id())
                     .has_value() ||
                !factory->postprocessed_models_.at(model_id)
                     .remote_.is_bound()) {
              // Handle the case where the model was uninstalled while loading
              // assets.
              CloseAssetsInBackground(std::move(assets));
              factory->service_client_->RemovePendingUsage();
              return;
            }
            auto params =
                on_device_model::mojom::LoadPostProcessorParams::New();
            params->weights = std::move(assets.weights.file());
            if (assets.cache.IsValid()) {
              params->cache = std::move(assets.cache);
            }
            params->max_tokens = postprocessor_recipe.max_tokens();
            factory->GetOrLoadModel(recipe.base_model_recipe_id())
                ->LoadPostProcessor(std::move(params), std::move(model),
                                    base::DoNothing());
            factory->service_client_->RemovePendingUsage();
          },
          weak_ptr_factory_.GetWeakPtr(), model_id,
          state.remote_.BindNewPipeAndPassReceiver()));
  state.remote_.set_disconnect_with_reason_handler(
      base::BindOnce(&ManifestSolutionFactory::OnPostprocessedModelDisconnect,
                     base::Unretained(this), model_id));
  state.remote_.reset_on_idle_timeout(kOnDeviceModelIdleTimeoutParam.Get());
}

void ManifestSolutionFactory::LoadDecisionModel(const std::string& model_id,
                                                BaseModelState& state) {
  TRACE_EVENT("optimization_guide",
              "ManifestSolutionFactory::LoadDecisionModel", "model_id",
              model_id);
  const auto& recipe = manifest_->GetRecipes().base_models().at(model_id);
  on_device_model::ModelAssetPaths full_paths = GetModelAssetPaths(recipe);
  // Only populate `weights` and `cache` so `LoadModelAssets` does not create
  // or open unused `encoder_cache`, `adapter_cache`, or `program_cache` files.
  on_device_model::ModelAssetPaths paths;
  paths.weights = std::move(full_paths.weights);
  paths.cache = std::move(full_paths.cache);

  LogBaseModelInitialization(model_id, recipe, state);

  service_client_->AddPendingUsage();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(&on_device_model::LoadModelAssets, std::move(paths)),
      base::BindOnce(
          [](base::WeakPtr<ManifestSolutionFactory> factory,
             const std::string& model_id,
             mojo::PendingReceiver<on_device_model::mojom::DecisionModel> model,
             on_device_model::ModelAssets assets) {
            TRACE_EVENT("optimization_guide",
                        "ManifestSolutionFactory::OnDecisionModelAssetsLoaded",
                        "model_id", model_id);
            if (!factory) {
              CloseAssetsInBackground(std::move(assets));
              return;
            }
            const auto& recipe =
                factory->manifest_->GetRecipes().base_models().at(model_id);
            if (!factory->assets_.at(recipe.weights_file().asset_id())
                     .has_value() ||
                !factory->base_models_.at(model_id)
                     .decision_remote_.is_bound()) {
              // Handle the case where the model was uninstalled while loading
              // assets.
              CloseAssetsInBackground(std::move(assets));
              factory->service_client_->RemovePendingUsage();
              return;
            }
            auto params = on_device_model::mojom::DecisionModelParams::New();
            params->backend_type = ConvertBackendType(recipe.backend_type());
            params->assets = std::move(assets);
            factory->service_client_->Get()->LoadDecisionModel(
                std::move(params), std::move(model), base::DoNothing());
            factory->service_client_->RemovePendingUsage();
          },
          weak_ptr_factory_.GetWeakPtr(), model_id,
          state.decision_remote_.BindNewPipeAndPassReceiver()));
  state.decision_remote_.set_disconnect_with_reason_handler(
      base::BindOnce(&ManifestSolutionFactory::OnBaseModelDisconnect,
                     base::Unretained(this), model_id));
  state.decision_remote_.reset_on_idle_timeout(
      kOnDeviceModelIdleTimeoutParam.Get());
}

void ManifestSolutionFactory::OnBaseModelDisconnect(
    const std::string& model_id,
    uint32_t reason,
    const std::string& description) {
  TRACE_EVENT("optimization_guide",
              "ManifestSolutionFactory::OnModelDisconnect");
  auto it = base_models_.find(model_id);
  CHECK(it != base_models_.end())
      << "Base model disconnect for unknown model id: " << model_id;
  it->second.remote_.reset();
  it->second.decision_remote_.reset();
  const bool is_idle =
      reason == static_cast<uint32_t>(
                    on_device_model::ModelDisconnectReason::kIdleShutdown);
  base::UmaHistogramBoolean(
      "OptimizationGuide.ModelExecution.OnDeviceBaseModelIdleDisconnect",
      is_idle);
  if (is_idle) {
    return;
  }
  LOG(ERROR) << "Base model disconnected unexpectedly; reason: " << reason
             << ", description: " << description;
  base::TimeDelta delay =
      access_controller_->OnDisconnectedFromRemote() - base::Time::Now();
  if (delay.is_positive()) {
    // Notify providers that solutions are disabled.
    UpdateSolutions();
    // Check again once the delay elapses.
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&ManifestSolutionFactory::UpdateSolutions,
                       weak_ptr_factory_.GetWeakPtr()),
        delay);
  }
}

void ManifestSolutionFactory::OnPostprocessedModelDisconnect(
    const std::string& model_id,
    uint32_t reason,
    const std::string& description) {
  TRACE_EVENT("optimization_guide",
              "ManifestSolutionFactory::OnPostprocessedModelDisconnect");
  auto it = postprocessed_models_.find(model_id);
  CHECK(it != postprocessed_models_.end())
      << "Postprocessed model disconnect for unknown model id: " << model_id;
  it->second.remote_.reset();
  const bool is_idle =
      reason == static_cast<uint32_t>(
                    on_device_model::ModelDisconnectReason::kIdleShutdown);
  base::UmaHistogramBoolean(
      "OptimizationGuide.ModelExecution."
      "OnDevicePostprocessedModelIdleDisconnect",
      is_idle);
  if (is_idle) {
    return;
  }
  LOG(ERROR) << "Postprocessed model disconnected unexpectedly; reason: "
             << reason << ", description: " << description;
}

}  // namespace optimization_guide
