// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/android/model_broker_android.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/token.h"
#include "base/types/expected.h"
#include "build/branding_buildflags.h"
#include "components/optimization_guide/core/model_execution/android/android_manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_provider.h"
#include "components/optimization_guide/core/model_execution/on_device_features.h"
#include "components/optimization_guide/core/model_execution/on_device_model_download_progress_manager.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/android_solution_config.pb.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/proto/model_quality_metadata.pb.h"
#include "components/optimization_guide/proto/on_device_model_execution_config.pb.h"
#include "components/optimization_guide/public/mojom/model_broker.mojom.h"
#include "services/on_device_model/android/backend_model_impl_android.h"
#include "services/on_device_model/android/downloader_params.mojom.h"
#include "services/on_device_model/android/model_downloader_android.h"
#include "services/on_device_model/on_device_model_mojom_impl.h"
#include "services/on_device_model/public/cpp/capabilities.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace optimization_guide {

namespace {

using AICoreModelSpec = on_device_model::AICoreModelSpec;
using DownloadFailureReason =
    on_device_model::ModelDownloaderAndroid::DownloadFailureReason;
using ModelStatus = on_device_model::ModelDownloaderAndroid::ModelStatus;
using AICoreFeature = proto::ModelExecutionFeature;

// Returns the AICore feature for the given OnDeviceFeature, or std::nullopt if
// the feature is not supported on Android via AICore. Each supported feature is
// gated by a BASE_FEATURE flag defined below. To enable a new
// Android-supported feature, add a case here.
std::optional<AICoreFeature> GetAICoreFeatureFor(
    mojom::OnDeviceFeature feature) {
  switch (feature) {
    // The kSummarize on-device feature currently uses AICore Prompt feature
    // serving model execution on Android.
    case mojom::OnDeviceFeature::kSummarize:
    case mojom::OnDeviceFeature::kPromptApi:
      if (base::FeatureList::IsEnabled(features::kAICorePrompt)) {
        return proto::MODEL_EXECUTION_FEATURE_PROMPT_API;
      }
      break;
    case mojom::OnDeviceFeature::kTest:
      if (base::FeatureList::IsEnabled(features::kAICoreTest)) {
        return proto::MODEL_EXECUTION_FEATURE_TEST;
      }
      break;
    default:
      break;
  }
  return std::nullopt;
}

bool IsModelAllowed(PrefService* local_state) {
  return features::IsOnDeviceExecutionEnabled() &&
         model_execution::prefs::
                 GetGenAILocalFoundationalModelEnterprisePolicySettings(
                     local_state) ==
             model_execution::prefs::
                 GenAILocalFoundationalModelEnterprisePolicySettings::kAllowed;
}

proto::OnDeviceModelVersions GetModelVersions(const AICoreModelSpec& spec) {
  proto::OnDeviceModelVersions versions;
  auto* on_device_model_version =
      versions.mutable_on_device_model_service_version();
  // Manifest configs do not have a downloaded adaptation version. Use 0 to
  // preserve the existing ModelSolutionConfig version shape.
  on_device_model_version->set_model_adaptation_version(0);
  auto* base_model_metadata =
      on_device_model_version->mutable_on_device_base_model_metadata();
  base_model_metadata->set_base_model_name(spec.name);
  base_model_metadata->set_base_model_version(spec.version);
  return versions;
}

on_device_model::Capabilities AICoreModelCapabilities() {
  // AICore interface supports image input but doesn't support audio input.
  // Ideally the capabilities should be queried from AICore, but AICore doesn't
  // provide an API for this yet, so we hardcode them here based on AICore
  // documentation.
  return {on_device_model::CapabilityFlags::kImageInput};
}

OnDeviceModelEligibilityReason GetEligibilityReasonForModelStatus(
    ModelStatus status) {
  switch (status) {
    // The device is not eligible to have the on-device model capability.
    // Return kModelNotEligible to indicate the ineligibility specifically.
    case ModelStatus::kUnavailable:
      return OnDeviceModelEligibilityReason::kModelNotEligible;
    // The model is not yet available but can be downloaded. Return
    // kNoOnDeviceFeatureUsed which may prompt the caller to trigger the
    // download.
    case ModelStatus::kDownloadable:
      return OnDeviceModelEligibilityReason::kNoOnDeviceFeatureUsed;
    // The model downloading is in progress but not completed. Return
    // kModelToBeInstalled to indicate the model is on the way.
    case ModelStatus::kDownloading:
      return OnDeviceModelEligibilityReason::kModelToBeInstalled;
    // CheckStatus does not return the model specification, so report pending
    // until StartDownload supplies it.
    case ModelStatus::kAvailable:
      return OnDeviceModelEligibilityReason::kModelToBeInstalled;
    // The backend API is not constructed. This usually happens in
    // Chrome-branded builds that do not check model status via MLKit. Callers
    // must bypass eligibility mapping and use the normal download path.
    case ModelStatus::kApiNotAvailable:
      NOTREACHED();
  }
}

class SolutionImpl : public ModelBrokerImpl::Solution {
 public:
  SolutionImpl(base::WeakPtr<ModelBrokerAndroid> parent,
               proto::SolutionConfig config,
               AICoreFeature aicore_feature,
               const AICoreModelSpec& spec,
               base::Token manifest_id);
  ~SolutionImpl() override;

 private:
  // ModelBrokerImpl::Solution:
  bool IsValid() const override;
  mojom::ModelSolutionConfigPtr MakeConfig() const override;
  on_device_model::Capabilities GetCapabilities() const override;

  // mojom::ModelSolution
  void CreateSession(
      mojo::PendingReceiver<on_device_model::mojom::Session> pending,
      on_device_model::mojom::SessionParamsPtr params) override;
  void CreateDecisionSession(
      on_device_model::mojom::DecisionQueryPtr query,
      mojo::PendingReceiver<on_device_model::mojom::DecisionSession> pending)
      override;
  void ReportHealthyCompletion() override;

  base::WeakPtr<ModelBrokerAndroid> parent_;
  const proto::SolutionConfig config_;
  const AICoreFeature aicore_feature_;
  const AICoreModelSpec spec_;
  const base::Token manifest_id_;
};

SolutionImpl::SolutionImpl(base::WeakPtr<ModelBrokerAndroid> parent,
                           proto::SolutionConfig config,
                           AICoreFeature aicore_feature,
                           const AICoreModelSpec& spec,
                           base::Token manifest_id)
    : parent_(std::move(parent)),
      config_(std::move(config)),
      aicore_feature_(aicore_feature),
      spec_(spec),
      manifest_id_(manifest_id) {}
SolutionImpl::~SolutionImpl() = default;

bool SolutionImpl::IsValid() const {
  // Solutions become stale when the active manifest or the reported model spec
  // changes.
  return parent_ && parent_->IsManifestActive(manifest_id_) &&
         parent_->IsModelSpecActive(aicore_feature_, spec_);
}

mojom::ModelSolutionConfigPtr SolutionImpl::MakeConfig() const {
  auto config = mojom::ModelSolutionConfig::New();
  config->feature_config = mojo_base::ProtoWrapper(config_.feature());
  config->model_versions = mojo_base::ProtoWrapper(GetModelVersions(spec_));
  config->model_capabilities = GetCapabilities();
  return config;
}

on_device_model::Capabilities SolutionImpl::GetCapabilities() const {
  return AICoreModelCapabilities();
}

void SolutionImpl::CreateSession(
    mojo::PendingReceiver<on_device_model::mojom::Session> pending,
    on_device_model::mojom::SessionParamsPtr params) {
  if (parent_) {
    parent_->GetOrCreateModelRemote(config_.feature().feature())
        ->StartSession(std::move(pending), std::move(params));
  }
}

void SolutionImpl::CreateDecisionSession(
    on_device_model::mojom::DecisionQueryPtr query,
    mojo::PendingReceiver<on_device_model::mojom::DecisionSession> pending) {
  // Decision models are not supported on Android.
}

void SolutionImpl::ReportHealthyCompletion() {
  // TODO: crbug.com/441578339 - Implement (this could potentially do nothing).
}

}  // namespace

namespace features {
// kAICorePrompt is not yet implemented in Chrome-branded builds, so disable it
// there to avoid assertion failures.
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
BASE_FEATURE(kAICorePrompt, base::FEATURE_DISABLED_BY_DEFAULT);
#else
BASE_FEATURE(kAICorePrompt, base::FEATURE_ENABLED_BY_DEFAULT);
#endif
BASE_FEATURE(kAICoreTest, base::FEATURE_DISABLED_BY_DEFAULT);
// TODO(crbug.com/584946010): Enable only after component configs are served
// and validated.
BASE_FEATURE(kAndroidModelConfigComponentLoading,
             base::FEATURE_DISABLED_BY_DEFAULT);
}  // namespace features

ModelBrokerAndroid::ModelService::ModelService() = default;
ModelBrokerAndroid::ModelService::~ModelService() = default;
ModelBrokerAndroid::ModelService::ModelService(ModelService&&) = default;
ModelBrokerAndroid::ModelService& ModelBrokerAndroid::ModelService::operator=(
    ModelService&&) = default;

// Lazily initialized object that utilizes AiCore.
class ModelBrokerAndroid::SolutionFactory final
    : public UsageTracker::Observer {
 public:
  explicit SolutionFactory(ModelBrokerAndroid& parent);
  ~SolutionFactory() override;

  // Starts model downloads for recently used features. Call only after this
  // factory is assigned to solution_factory_; download callbacks can access it.
  void StartDownloadsForRecentlyUsedFeatures();

  // Checks the AICore model status for all enabled features. Calls
  // |done_callback| when all status checks complete.
  void CheckModelStatus(base::OnceClosure done_callback);

  // Updates model availability for all features.
  void UpdateSolutionProviders();
  // Updates model availability for one feature.
  void UpdateSolutionProvider(mojom::OnDeviceFeature feature);

  // Returns the recorded model spec for the AICore feature, or null if the
  // spec is unavailable.
  const AICoreModelSpec* GetModelSpec(AICoreFeature aicore_feature) const;

 private:
  // UsageTracker::Observer
  void OnPriorityIncrease(const std::string& use_case_name,
                          UsageTracker::Priority previous_priority) override;

  // Asks AICore to download the base model.
  void MaybeStartDownload(mojom::OnDeviceFeature feature);

  // Called when an AICore model was found (or not supported).
  void OnAICoreModelUpdated(
      AICoreFeature aicore_feature,
      base::expected<AICoreModelSpec, DownloadFailureReason> result);

  // Called when CheckStatus completes. Calls |barrier_done_callback| when
  // finished.
  void OnAICoreModelStatusChecked(AICoreFeature aicore_feature,
                                  base::OnceClosure barrier_done_callback,
                                  ModelStatus status);

  // Constructs a solution for the feature.
  ModelBrokerImpl::MaybeSolution MakeSolution(mojom::OnDeviceFeature feature);

  // The broker that owns |this|.
  raw_ref<ModelBrokerAndroid> parent_;

  // Holds the model spec for each available AICore feature, or an eligibility
  // reason if the spec is not available.
  absl::flat_hash_map<
      AICoreFeature,
      base::expected<AICoreModelSpec, OnDeviceModelEligibilityReason>>
      base_model_specs_;

  struct RecordedSelection {
    base::Token manifest_id;
    AICoreModelSpec model_spec;
  };
  // Each use case records at most once for the same manifest and model spec.
  absl::flat_hash_map<mojom::OnDeviceFeature, RecordedSelection>
      recorded_selections_;

  // Map from AICore feature to the downloader for the base model. The
  // downloader is not null if and only if a download is ongoing.
  absl::flat_hash_map<AICoreFeature,
                      std::unique_ptr<on_device_model::ModelDownloaderAndroid>>
      model_downloaders_;

  // Downloaders for ongoing check status calls.
  absl::flat_hash_map<AICoreFeature,
                      std::unique_ptr<on_device_model::ModelDownloaderAndroid>>
      status_checkers_;

  base::WeakPtrFactory<ModelBrokerAndroid::SolutionFactory> weak_ptr_factory_{
      this};
};

ModelBrokerAndroid::SolutionFactory::SolutionFactory(ModelBrokerAndroid& parent)
    : parent_(parent) {
  parent_->usage_tracker_.AddObserver(this);
}
ModelBrokerAndroid::SolutionFactory::~SolutionFactory() {
  parent_->usage_tracker_.RemoveObserver(this);
}

void ModelBrokerAndroid::SolutionFactory::OnPriorityIncrease(
    const std::string& use_case_name,
    UsageTracker::Priority previous_priority) {
  if (previous_priority >= UsageTracker::Priority::kBestEffort) {
    return;
  }
  auto feature = GetFeatureForUseCase(use_case_name);
  if (!feature) {
    return;
  }

  MaybeStartDownload(*feature);
}

void ModelBrokerAndroid::SolutionFactory::MaybeStartDownload(
    mojom::OnDeviceFeature feature) {
  if (!IsModelAllowed(&(*parent_->local_state_))) {
    // Refresh availability since MakeSolution evaluates policy directly.
    UpdateSolutionProvider(feature);
    return;
  }

  const auto aicore_feature = GetAICoreFeatureFor(feature);
  if (!aicore_feature) {
    return;
  }

  // If there is an ongoing download for this AICore feature, do nothing.
  if (model_downloaders_.contains(*aicore_feature)) {
    return;
  }
  auto params = on_device_model::mojom::DownloaderParams::New();
  params->require_persistent_mode = true;
  auto [it, inserted] = model_downloaders_.emplace(
      *aicore_feature,
      std::make_unique<on_device_model::ModelDownloaderAndroid>(
          *aicore_feature, std::move(params)));
  CHECK(inserted);
  auto& downloader = it->second;
  downloader->StartDownload(
      base::BindOnce(&SolutionFactory::OnAICoreModelUpdated,
                     weak_ptr_factory_.GetWeakPtr(), *aicore_feature),
      base::BindRepeating(&ModelBrokerAndroid::OnDownloadProgressUpdated,
                          parent_->weak_ptr_factory_.GetWeakPtr()));
  UpdateSolutionProvider(feature);
}

void ModelBrokerAndroid::SolutionFactory::OnAICoreModelUpdated(
    AICoreFeature aicore_feature,
    base::expected<AICoreModelSpec, DownloadFailureReason> result) {
  // The download has completed, so the downloader can be removed.
  model_downloaders_.erase(aicore_feature);
  if (result.has_value()) {
    parent_->model_already_downloaded_ = true;
    parent_->has_active_download_progress_ = false;
    base_model_specs_.insert_or_assign(aicore_feature, *result);
  } else {
    // ModelDownloaderAndroid already records the backend-specific failure
    // reason. The broker exposes a stable user-facing availability state, so
    // collapse download failures to a terminal result that completes pending
    // session requests.
    base_model_specs_.insert_or_assign(
        aicore_feature,
        base::unexpected(OnDeviceModelEligibilityReason::kModelNotEligible));
  }
  // Update all features that share the same AICore feature, since multiple
  // mojom::OnDeviceFeature values may map to the same underlying model (e.g.
  // kSummarize and kPromptApi may both map to
  // MODEL_EXECUTION_FEATURE_PROMPT_API).
  for (auto f : OnDeviceFeatureSet::All()) {
    if (GetAICoreFeatureFor(f) == aicore_feature) {
      UpdateSolutionProvider(f);
    }
  }
}

void ModelBrokerAndroid::SolutionFactory::UpdateSolutionProviders() {
  for (auto feature : OnDeviceFeatureSet::All()) {
    UpdateSolutionProvider(feature);
  }
}

void ModelBrokerAndroid::SolutionFactory::UpdateSolutionProvider(
    mojom::OnDeviceFeature feature) {
  parent_->impl_.GetSolutionProvider(feature).Update(MakeSolution(feature));
}

const AICoreModelSpec* ModelBrokerAndroid::SolutionFactory::GetModelSpec(
    AICoreFeature aicore_feature) const {
  const auto it = base_model_specs_.find(aicore_feature);
  if (it == base_model_specs_.end() || !it->second.has_value()) {
    return nullptr;
  }
  return &it->second.value();
}

ModelBrokerImpl::MaybeSolution
ModelBrokerAndroid::SolutionFactory::MakeSolution(
    mojom::OnDeviceFeature feature) {
  const auto aicore_feature = GetAICoreFeatureFor(feature);
  if (!aicore_feature) {
    return base::unexpected(
        OnDeviceModelEligibilityReason::kFeatureExecutionNotEnabled);
  }

  if (!IsModelAllowed(&(*parent_->local_state_))) {
    return base::unexpected(OnDeviceModelEligibilityReason::kFeatureNotEnabled);
  }

  auto spec_it = base_model_specs_.find(*aicore_feature);

  // No spec or status record yet.
  if (spec_it == base_model_specs_.end()) {
    return base::unexpected(OnDeviceModelEligibilityReason::kValidationPending);
  }

  // Check base model availability.
  if (!spec_it->second.has_value()) {
    return base::unexpected(spec_it->second.error());
  }

  // EnsureSolutionFactory initializes the manifest before constructing the
  // factory. Add a CHECK to ensure the manifest exists.
  CHECK(parent_->manifest_);
  const AICoreModelSpec& spec = spec_it->second.value();
  const auto selected =
      parent_->manifest_->SelectConfig(ToUseCaseName(feature), spec);
  if (selected.compatibility) {
    const auto previous = recorded_selections_.find(feature);
    if (previous == recorded_selections_.end() ||
        !parent_->IsManifestActive(previous->second.manifest_id) ||
        !parent_->IsModelSpecActive(*aicore_feature,
                                    previous->second.model_spec)) {
      recorded_selections_.insert_or_assign(
          feature, RecordedSelection{parent_->manifest_->id(), spec});
      base::UmaHistogramEnumeration(
          base::StrCat(
              {"OptimizationGuide.ModelExecution.AndroidConfigCompatibility.",
               GetVariantName(feature)}),
          *selected.compatibility);
    }
  }
  if (!selected.config) {
    return base::unexpected(
        OnDeviceModelEligibilityReason::kConfigNotAvailableForFeature);
  }

  return std::make_unique<SolutionImpl>(parent_->weak_ptr_factory_.GetWeakPtr(),
                                        *selected.config, *aicore_feature, spec,
                                        parent_->manifest_->id());
}

void ModelBrokerAndroid::SolutionFactory::
    StartDownloadsForRecentlyUsedFeatures() {
  for (auto feature : OnDeviceFeatureSet::All()) {
    if (parent_->usage_tracker_.GetPriority(ToUseCaseName(feature)) >=
        UsageTracker::Priority::kBestEffort) {
      MaybeStartDownload(feature);
    }
  }
}

void ModelBrokerAndroid::SolutionFactory::CheckModelStatus(
    base::OnceClosure done_callback) {
  CHECK(status_checkers_.empty());

  // Build the set of unique AICore features to check by iterating all
  // OnDeviceFeatures and collecting those enabled on Android.
  base::flat_set<AICoreFeature> aicore_features;
  for (auto feature : OnDeviceFeatureSet::All()) {
    if (auto aicore_feature = GetAICoreFeatureFor(feature)) {
      aicore_features.insert(*aicore_feature);
    }
  }

  // Use a BarrierClosure to wait for all status checks to complete before
  // firing the done callback. The done closure signals completion and updates
  // solutions.
  auto all_done = base::BarrierClosure(
      aicore_features.size(),
      base::BindOnce(
          [](base::WeakPtr<SolutionFactory> self, base::OnceClosure callback) {
            if (!self) {
              return;
            }
            self->UpdateSolutionProviders();
            std::move(callback).Run();
          },
          weak_ptr_factory_.GetWeakPtr(), std::move(done_callback)));

  for (auto aicore_feature : aicore_features) {
    auto [it, inserted] = status_checkers_.emplace(
        aicore_feature,
        std::make_unique<on_device_model::ModelDownloaderAndroid>(
            aicore_feature, on_device_model::mojom::DownloaderParams::New()));
    CHECK(inserted);
    auto& status_checker = it->second;
    status_checker->CheckStatus(
        base::BindOnce(&SolutionFactory::OnAICoreModelStatusChecked,
                       weak_ptr_factory_.GetWeakPtr(), aicore_feature,
                       base::OnceClosure(all_done)));
  }
}

void ModelBrokerAndroid::SolutionFactory::OnAICoreModelStatusChecked(
    AICoreFeature aicore_feature,
    base::OnceClosure barrier_done_callback,
    ModelStatus status) {
  status_checkers_.erase(aicore_feature);

  switch (status) {
    case ModelStatus::kUnavailable:
    case ModelStatus::kDownloadable:
    case ModelStatus::kDownloading:
      // The model is not available. Insert or overwrite any previously stored
      // status.
      base_model_specs_.insert_or_assign(
          aicore_feature,
          base::unexpected(GetEligibilityReasonForModelStatus(status)));
      break;
    case ModelStatus::kAvailable:
      // CheckStatus does not return a model specification. Request the
      // already-installed model so StartDownload resolves with its spec. The
      // model is already installed, so this only retrieves its base model name
      // and does not initiate a download or emit progress events. Skip this if
      // MaybeStartDownload for a recently used feature already supplied one
      // before the status check completed.
      if (auto it = base_model_specs_.find(aicore_feature);
          it == base_model_specs_.end() || !it->second.has_value()) {
        base_model_specs_.insert_or_assign(
            aicore_feature,
            base::unexpected(GetEligibilityReasonForModelStatus(status)));
        for (auto feature : OnDeviceFeatureSet::All()) {
          if (GetAICoreFeatureFor(feature) == aicore_feature) {
            MaybeStartDownload(feature);
          }
        }
      }
      break;
    case ModelStatus::kApiNotAvailable:
      break;
  }

  std::move(barrier_done_callback).Run();
}

ModelBrokerAndroid::ModelBrokerAndroid(
    PrefService& local_state,
    std::unique_ptr<ManifestProvider> manifest_provider)
    : local_state_(local_state),
      usage_tracker_(&local_state),
      impl_(usage_tracker_,
            base::BindRepeating(&ModelBrokerAndroid::EnsureSolutionFactory,
                                base::Unretained(this)),
            base::BindRepeating(
                &ModelBrokerAndroid::AddModelDownloadProgressObserver,
                base::Unretained(this))),
      manifest_provider_(std::move(manifest_provider)) {
  CHECK(manifest_provider_);
  impl_.SetFeatureConfigs(AndroidManifest::GetFeatureRoutingConfigs());
  if (features::IsOnDeviceExecutionEnabled() &&
      base::FeatureList::IsEnabled(
          features::kAndroidModelConfigComponentLoading)) {
    // TODO(crbug.com/585244210): Use BrokerInit's task runner to support
    // priority increases for manifest loading.
    manifest_task_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
        {base::MayBlock(), base::TaskPriority::BEST_EFFORT});
    manifest_ready_subscription_ = manifest_provider_->ListenForManifestReady(
        base::BindRepeating(&ModelBrokerAndroid::OnManifestReady,
                            weak_ptr_factory_.GetWeakPtr()));
  }
}
ModelBrokerAndroid::~ModelBrokerAndroid() = default;

// TODO(crbug.com/585296921): Move manifest loading, fallback selection, and
// policy handling into an AndroidManifestMonitor.
void ModelBrokerAndroid::OnManifestReady(base::FilePath directory) {
  manifest_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&AndroidManifest::Load, std::move(directory)),
      base::BindOnce(&ModelBrokerAndroid::OnComponentManifestLoaded,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ModelBrokerAndroid::OnComponentManifestLoaded(
    base::expected<proto::AndroidSolutionConfig, AndroidManifest::LoadResult>
        config) {
  if (!config) {
    // kSuccess is a histogram result, not a valid error, so error() should
    // never return kSuccess.
    CHECK_NE(config.error(), AndroidManifest::LoadResult::kSuccess);
  }

  // Propagate load errors without constructing a manifest.
  base::expected<AndroidManifest, AndroidManifest::LoadResult> manifest =
      std::move(config).transform(
          [](proto::AndroidSolutionConfig loaded_config) {
            AndroidManifest::ConfigMap configs;
            configs.emplace(ToUseCaseName(mojom::OnDeviceFeature::kSummarize),
                            std::move(loaded_config));
            return AndroidManifest::CreateFromComponent(std::move(configs));
          });

  base::UmaHistogramEnumeration(
      "OptimizationGuide.ModelExecution.AndroidManifestLoadResult",
      manifest ? AndroidManifest::LoadResult::kSuccess : manifest.error());

  OnManifestLoaded(std::move(manifest));
}

void ModelBrokerAndroid::OnManifestLoaded(
    base::expected<AndroidManifest, AndroidManifest::LoadResult> manifest) {
  if (!manifest) {
    return;
  }

  // Activating a different snapshot invalidates solutions whose snapshot IDs
  // no longer match. Store it even before first use, without initializing
  // AICore.
  // TODO(crbug.com/585296918): Avoid invalidating solutions when manifest
  // content is unchanged.
  manifest_ = std::move(*manifest);
  if (solution_factory_) {
    solution_factory_->UpdateSolutionProviders();
  }
}

bool ModelBrokerAndroid::IsManifestActive(
    const base::Token& manifest_id) const {
  return manifest_ && manifest_->id() == manifest_id;
}

bool ModelBrokerAndroid::IsModelSpecActive(
    proto::ModelExecutionFeature aicore_feature,
    const AICoreModelSpec& spec) const {
  if (!solution_factory_) {
    return false;
  }

  const auto* current_spec = solution_factory_->GetModelSpec(aicore_feature);
  return current_spec && current_spec->name == spec.name &&
         current_spec->version == spec.version;
}

void ModelBrokerAndroid::FlushManifestLoadsForTesting(
    base::OnceClosure callback) {
  if (!manifest_task_runner_) {
    // Component loading is disabled, so there are no loads to wait for; run
    // the callback immediately.
    std::move(callback).Run();
    return;
  }
  // The barrier runs after earlier loads, and its reply follows their replies
  // on the broker sequence.
  manifest_task_runner_->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                          std::move(callback));
}

void ModelBrokerAndroid::BindModelBroker(
    mojo::PendingReceiver<mojom::ModelBroker> receiver) {
  if (features::IsOnDeviceExecutionEnabled()) {
    impl_.BindBroker(std::move(receiver));
  }
}

void ModelBrokerAndroid::BindModelBrokerDebug(
    base::PassKey<on_device_internals::PageHandler> key,
    mojo::PendingReceiver<mojom::ModelBrokerDebug> receiver) {
  receivers_.Add(this, std::move(receiver));
}

void ModelBrokerAndroid::GetStateInfo(
    mojom::ModelBrokerDebug::GetStateInfoCallback callback) {
  auto result = mojom::BrokerStateInfo::New();
  // TODO: crbug.com/489511500 - Expose relevant info.
  // result->properties = performance_classifier_.GetBrokerProperties();
  // base::Extend(result->properties,
  //              component_state_manager_.GetBrokerProperties());
  // result->assets = component_state_manager_.GetBrokerAssets();
  result->use_cases = impl_.GetBrokerUseCaseInfo();
  // result->models = base_model_controller_.GetBrokerModels();

  // Model crash count parameters are omitted because Android's impl
  // doesn't track or use the crash counts (the crash count card won't
  // be displayed in the UI).

  std::move(callback).Run(std::move(result));
}

void ModelBrokerAndroid::SetUseCaseRequested(const std::string& use_case,
                                             bool requested) {
  usage_tracker_.SetPriority(use_case,
                             requested ? UsageTracker::Priority::kUserBlocking
                                       : UsageTracker::Priority::kEvictable);
}

void ModelBrokerAndroid::UninstallModels() {
  // Not supported for android, since we don't own the models.
}

void ModelBrokerAndroid::ResetModelCrashCount() {
  // Omitted because Android's impl doesn't track or use crash counts.
}

mojo::Remote<on_device_model::mojom::OnDeviceModel>&
ModelBrokerAndroid::GetOrCreateModelRemote(AICoreFeature feature) {
  if (!model_services_.contains(feature)) {
    ModelService service;
    auto backend_model =
        std::make_unique<on_device_model::BackendModelImplAndroid>(feature);
    service.impl = std::make_unique<on_device_model::OnDeviceModelMojomImpl>(
        std::move(backend_model), service.remote.BindNewPipeAndPassReceiver(),
        base::BindOnce(&ModelBrokerAndroid::OnModelDisconnected,
                       weak_ptr_factory_.GetWeakPtr(), feature));
    service.remote.set_idle_handler(
        base::Minutes(1),
        base::BindRepeating(&ModelBrokerAndroid::OnModelDisconnected,
                            weak_ptr_factory_.GetWeakPtr(), feature, nullptr));
    model_services_.emplace(feature, std::move(service));
  }
  return model_services_.at(feature).remote;
}

void ModelBrokerAndroid::EnsureSolutionFactory(
    BrokerInit::TaskCallback done_callback) {
  // Preserve a component snapshot received before first use. Initialize the
  // fallback before the factory can request solutions.
  if (!manifest_) {
    manifest_ = AndroidManifest::CreateFromBuiltin();
  }

  if (!solution_factory_) {
    solution_factory_ = std::make_unique<SolutionFactory>(*this);
    // Download callbacks can call `SolutionImpl::IsValid()`, which uses
    // `solution_factory_`, so start downloads only after assigning it.
    solution_factory_->StartDownloadsForRecentlyUsedFeatures();
    solution_factory_->CheckModelStatus(
        base::BindOnce(&ModelBrokerAndroid::OnStatusCheckComplete,
                       weak_ptr_factory_.GetWeakPtr()));
  }
  broker_init_.QueueConsumerTask(std::move(done_callback));
}

void ModelBrokerAndroid::OnStatusCheckComplete() {
  broker_init_.Complete(AICoreModelCapabilities());
}

void ModelBrokerAndroid::OnModelDisconnected(
    proto::ModelExecutionFeature feature,
    base::WeakPtr<on_device_model::mojom::OnDeviceModel> model) {
  model_services_.erase(feature);
}

void ModelBrokerAndroid::AddModelDownloadProgressObserver(
    const std::string& use_case,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer) {
  auto id = download_observers_.Add(std::move(observer));
  // Blink's CreateMonitor CHECKs that the first progress update has
  // downloaded_bytes == 0 (see create_monitor.cc). When an observer joins
  // mid-download, we send an initial (0, max) event to satisfy this.
  if (has_active_download_progress_) {
    download_observers_.Get(id)->OnDownloadProgressUpdate(
        0, kNormalizedDownloadProgressMax);
    return;
  }

  // The model was already downloaded when this observer joined. Send 0% and
  // 100% to match desktop behavior.
  if (model_already_downloaded_) {
    download_observers_.Get(id)->OnDownloadProgressUpdate(
        0, kNormalizedDownloadProgressMax);
    download_observers_.Get(id)->OnDownloadProgressUpdate(
        kNormalizedDownloadProgressMax, kNormalizedDownloadProgressMax);
  }
}

void ModelBrokerAndroid::OnDownloadProgressUpdated(int64_t downloaded_bytes,
                                                   int64_t total_bytes) {
  has_active_download_progress_ = true;
  int64_t normalized_progress =
      NormalizeModelDownloadProgress(downloaded_bytes, total_bytes);
  for (auto& observer : download_observers_) {
    observer->OnDownloadProgressUpdate(normalized_progress,
                                       kNormalizedDownloadProgressMax);
  }
}

void ModelBrokerAndroid::AddObserver(
    mojo::PendingRemote<mojom::ModelBrokerDebugObserver>) {
  // Not yet implemented on Android.
}

void ModelBrokerAndroid::AddAssetDownloadObserver(
    const std::string& asset_name,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver> observer) {
  // Not yet implemented on Android.
}

}  // namespace optimization_guide
