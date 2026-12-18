// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/asset_ledger.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/function_ref.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/public/mojom/model_broker_debug.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"

namespace optimization_guide {

namespace {

// Keys for the ledger dictionary.
constexpr char kAssetIdKey[] = "asset_id";
// Stores `proto::ModelId` integer values (matching `OnDeviceBaseModel`).
constexpr char kModelIdKey[] = "model_id";
constexpr char kRequestedVersionKey[] = "requested_version";
constexpr char kInstallStateKey[] = "install_state";
constexpr char kPendingUninstallObsoleteKey[] = "pending_uninstall_obsolete";

// We use a dummy "requested version" for the ledger when we've started an
// uninstall of a version. This means it may still require cleanup, but we
// can't treat it as an installation of any real version.
constexpr char kUninstallingVersion[] = "uninstalling";

bool AnyLedgerEntry(
    const PrefService& local_state,
    base::FunctionRef<bool(const AssetLedger::ComponentContext&)> predicate) {
  for (const auto [_, value] : local_state.GetDict(
           model_execution::prefs::localstate::kManifestAssetLedger)) {
    const base::DictValue* dict = value.GetIfDict();
    if (dict && predicate(AssetLedger::ComponentContext::FromValue(*dict))) {
      return true;
    }
  }
  return false;
}

bool IsObsoleteUninstallReason(Manifest::UninstallReason reason) {
  switch (reason) {
    case Manifest::UninstallReason::kObsolete:
    case Manifest::UninstallReason::kTargetVersionChanged:
      return true;
    case Manifest::UninstallReason::kUnknown:
    case Manifest::UninstallReason::kInsufficientDisk:
    case Manifest::UninstallReason::kDisallowedByPolicy:
    case Manifest::UninstallReason::kDeviceNotCapable:
    case Manifest::UninstallReason::kDisallowedByUser:
    case Manifest::UninstallReason::kEvicted:
    case Manifest::UninstallReason::kUserRequested:
    case Manifest::UninstallReason::kInterruptedUninstallOrInvalidDir:
    case Manifest::UninstallReason::kIncompleteDownload:
      return false;
  }
}
}  // namespace

bool AssetLedger::DownloadRetryBackoff::IsActive() const {
  return !next_retry_time_.is_null() &&
         base::TimeTicks::Now() < next_retry_time_;
}

void AssetLedger::DownloadRetryBackoff::OnDownloadStarted() {
  interrupted_by_metered_change_ = false;
}

void AssetLedger::DownloadRetryBackoff::OnMeteredConnectionChanged(
    bool is_downloading) {
  Reset();
  if (is_downloading) {
    interrupted_by_metered_change_ = true;
  }
}

bool AssetLedger::DownloadRetryBackoff::OnDownloadIncomplete(
    bool is_connection_metered) {
  const bool was_interrupted =
      std::exchange(interrupted_by_metered_change_, false);
  if (was_interrupted || is_connection_metered) {
    Reset();
    return was_interrupted && !is_connection_metered;
  }
  next_retry_time_ = base::TimeTicks::Now() + current_retry_delay_;
  current_retry_delay_ =
      std::min(current_retry_delay_ * 2, kMaxDownloadRetryDelay);
  return false;
}

void AssetLedger::DownloadRetryBackoff::Reset() {
  next_retry_time_ = base::TimeTicks();
  current_retry_delay_ = kInitialDownloadRetryDelay;
  interrupted_by_metered_change_ = false;
}

AssetLedger::ComponentContext::ComponentContext() = default;
AssetLedger::ComponentContext::~ComponentContext() = default;
AssetLedger::ComponentContext::ComponentContext(const ComponentContext&) =
    default;
AssetLedger::ComponentContext& AssetLedger::ComponentContext::operator=(
    const ComponentContext&) = default;

bool AssetLedger::ComponentContext::NeedsCleanup() const {
  return !requested_version_.empty();
}

bool AssetLedger::ComponentContext::HasValidRequestedVersion() const {
  return !requested_version_.empty() &&
         requested_version_ != kUninstallingVersion;
}

bool AssetLedger::ComponentContext::ShouldNotifyFactory() const {
  return state_ != ComponentState::kRegistering &&
         (state_ != ComponentState::kReady || install_dir_.has_value());
}

ManifestSolutionFactory::AssetState AssetLedger::ComponentContext::AsAssetState(
    const std::string& version) const {
  if (state_ == ComponentState::kReady && install_dir_.has_value() &&
      version_.has_value() && version_->GetString() == version) {
    return ManifestSolutionFactory::AssetInfo{.path = *install_dir_};
  }
  return base::unexpected(
      ManifestSolutionFactory::AssetUnavailableReason::kNotDownloaded);
}

bool AssetLedger::ComponentContext::MarkRegistrationModeLogged(int mode) {
  CHECK_GE(mode, 0);
  CHECK_LT(mode, 8);
  const uint8_t mask = static_cast<uint8_t>(1u << mode);
  if (logged_registration_modes_ & mask) {
    return false;
  }
  logged_registration_modes_ |= mask;
  return true;
}

mojom::BrokerAssetState AssetLedger::ComponentContext::ToBrokerAssetState()
    const {
  switch (state_) {
    case ComponentState::kNotRegistered:
      return mojom::BrokerAssetState::kNotInstalled;
    case ComponentState::kRegistering:
      return mojom::BrokerAssetState::kRegistering;
    case ComponentState::kRegistered:
      return mojom::BrokerAssetState::kNotInstalled;
    case ComponentState::kOnDemandDownloading:
      return mojom::BrokerAssetState::kForegroundInstalling;
    case ComponentState::kReady:
      return mojom::BrokerAssetState::kReady;
    case ComponentState::kUninstalling:
      return mojom::BrokerAssetState::kUninstalling;
  }
}

mojom::BrokerAssetInfoPtr AssetLedger::ComponentContext::ToBrokerAssetInfo(
    const proto::OnDemandComponent* target) const {
  auto asset_info = mojom::BrokerAssetInfo::New();
  asset_info->name = asset_id_;
  if (target) {
    asset_info->version = target->target_version();
  } else {
    asset_info->version = requested_version_;
  }
  asset_info->state = ToBrokerAssetState();
  if (version_.has_value() && requested_version_ != version_->GetString()) {
    asset_info->error =
        base::StrCat({"Mismatched version: ", version_->GetString()});
  }
  return asset_info;
}

void AssetLedger::ComponentContext::SetAssetId(const std::string& asset_id) {
  asset_id_ = asset_id;
}

void AssetLedger::ComponentContext::SetBaseModel(OnDeviceBaseModel base_model) {
  base_model_ = base_model;
}

bool AssetLedger::ComponentContext::SetUninstallComplete() {
  // A registration could be mid-flight if this was uninstalled externally.
  // We still expect the new registration to finish in that case.
  if (state_ != ComponentState::kRegistering) {
    state_ = ComponentState::kNotRegistered;
    requested_version_ = "";
  }
  install_dir_ = std::nullopt;
  version_ = std::nullopt;
  logged_registration_modes_ = 0;
  retry_backoff_.Reset();
  const bool is_obsolete = std::exchange(pending_uninstall_obsolete_, false);
  // Keep `kNeverInstalled` when cleaning up incomplete registrations.
  if (install_state_ == ModelInstallState::kInstalled) {
    install_state_ = is_obsolete ? ModelInstallState::kUninstalledObsolete
                                 : ModelInstallState::kUninstalled;
    return true;
  }
  return false;
}

void AssetLedger::ComponentContext::SetRegistering(
    const std::string& target_version) {
  CHECK(state_ != ComponentState::kRegistering &&
        state_ != ComponentState::kUninstalling);
  state_ = ComponentState::kRegistering;
  requested_version_ = target_version;
  install_dir_ = std::nullopt;
  version_ = std::nullopt;
  pending_uninstall_obsolete_ = false;
  logged_registration_modes_ = 0;
  retry_backoff_.Reset();
}

void AssetLedger::ComponentContext::SetRegistered() {
  CHECK(state_ == ComponentState::kRegistering ||
        state_ == ComponentState::kOnDemandDownloading ||
        state_ == ComponentState::kReady);
  state_ = ComponentState::kRegistered;
}

void AssetLedger::ComponentContext::SetOnDemandDownloading() {
  CHECK_EQ(state_, ComponentState::kRegistered);
  state_ = ComponentState::kOnDemandDownloading;
  retry_backoff_.OnDownloadStarted();
}

void AssetLedger::ComponentContext::SetReadySoon() {
  CHECK(state_ == ComponentState::kReady ||
        state_ == ComponentState::kRegistering);
  state_ = ComponentState::kReady;
  retry_backoff_.Reset();
}

AssetLedger::ModelInstallState AssetLedger::ComponentContext::SetReady(
    const base::FilePath& install_dir,
    const base::Version& version) {
  CHECK(state_ == ComponentState::kReady ||
        state_ == ComponentState::kRegistering ||
        state_ == ComponentState::kRegistered ||
        state_ == ComponentState::kOnDemandDownloading);
  state_ = ComponentState::kReady;
  install_dir_ = install_dir;
  version_ = version;
  retry_backoff_.Reset();
  return std::exchange(install_state_, ModelInstallState::kInstalled);
}

void AssetLedger::ComponentContext::SetUninstalling(
    Manifest::UninstallReason reason) {
  CHECK(state_ != ComponentState::kRegistering &&
        state_ != ComponentState::kUninstalling);
  const bool resuming_uninstall = (requested_version_ == kUninstallingVersion);
  state_ = ComponentState::kUninstalling;
  requested_version_ = kUninstallingVersion;
  install_dir_ = std::nullopt;
  version_ = std::nullopt;
  // Preserve any persisted obsolete disposition when resuming an interrupted
  // uninstall after a restart (even if the component is absent under an
  // uninstall manifest such as `kInsufficientDisk`).
  if (!resuming_uninstall) {
    pending_uninstall_obsolete_ = IsObsoleteUninstallReason(reason);
  }
}

void AssetLedger::ComponentContext::SetOrphaned(
    const std::optional<base::Version>& version) {
  CHECK_EQ(state_, ComponentState::kNotRegistered);
  CHECK(requested_version_.empty());
  CHECK(!version || version->IsValid());
  pending_uninstall_obsolete_ = false;
  if (version) {
    requested_version_ = version->GetString();
    install_state_ = ModelInstallState::kInstalled;
  } else {
    // Directory exists on disk with no single usable version; mark for cleanup
    // without recording it as installed.
    requested_version_ = kUninstallingVersion;
  }
}

AssetLedger::ComponentContext AssetLedger::ComponentContext::FromValue(
    const base::DictValue& value) {
  ComponentContext context;
  if (const std::string* id = value.FindString(kAssetIdKey)) {
    context.asset_id_ = *id;
  }
  std::optional<int> model_id_int = value.FindInt(kModelIdKey);
  std::optional<OnDeviceBaseModel> base_model =
      model_id_int ? ConvertIntToBaseModel(*model_id_int) : std::nullopt;
  if (base_model.has_value() && *base_model != OnDeviceBaseModel::kUnknown) {
    context.base_model_ = *base_model;
  } else {
    // Fallback for persisted ledger entries written before `kModelIdKey` was
    // stored. Active entries are backfilled on next registration/uninstall, but
    // already-uninstalled/retired entries are never rewritten on disk; only
    // `GetModelInstallState()` (used by the on-device AI page action, shipping
    // alongside this change) reads those entries directly from prefs.
    // TODO(crbug.com/582309438): Remove once pre-existing ledger entries
    // without `kModelIdKey` no longer need to be recognized.
    context.base_model_ = ConvertComponentKeyToEnum(context.asset_id_);
  }
  if (const std::string* v = value.FindString(kRequestedVersionKey)) {
    context.requested_version_ = *v;
  }
  if (std::optional<int> state = value.FindInt(kInstallStateKey)) {
    // Already migrated; read the persisted `ModelInstallState`.
    if (*state >= 0 &&
        *state <= static_cast<int>(ModelInstallState::kMaxValue)) {
      context.install_state_ = static_cast<ModelInstallState>(*state);
    }
  } else if (context.HasValidRequestedVersion()) {
    // Populate missing `install_state` as `kInstalled` for active entries.
    context.install_state_ = ModelInstallState::kInstalled;
  }
  if (context.requested_version_ == kUninstallingVersion) {
    context.pending_uninstall_obsolete_ =
        value.FindBool(kPendingUninstallObsoleteKey).value_or(false);
  }
  return context;
}

base::DictValue AssetLedger::ComponentContext::ToValue() const {
  base::DictValue dict;
  dict.Set(kAssetIdKey, asset_id_);
  if (base_model_ != OnDeviceBaseModel::kUnknown) {
    dict.Set(kModelIdKey, static_cast<int>(base_model_));
  }
  dict.Set(kRequestedVersionKey, requested_version_);
  dict.Set(kInstallStateKey, static_cast<int>(install_state_));
  if (pending_uninstall_obsolete_) {
    dict.Set(kPendingUninstallObsoleteKey, true);
  }
  return dict;
}

AssetLedger::AssetLedger(PrefService& local_state)
    : local_state_(local_state) {}

AssetLedger::~AssetLedger() = default;

void AssetLedger::Load() {
  component_contexts_.clear();
  const base::DictValue& ledger_dict = local_state_->GetDict(
      model_execution::prefs::localstate::kManifestAssetLedger);
  for (auto it : ledger_dict) {
    const std::string& public_key = it.first;
    const base::DictValue* entry_dict = it.second.GetIfDict();
    if (!entry_dict) {
      continue;
    }
    component_contexts_.emplace(public_key,
                                ComponentContext::FromValue(*entry_dict));
  }
}

const AssetLedger::ComponentContext* AssetLedger::GetContext(
    const std::string& public_key) const {
  auto it = contexts().find(public_key);
  if (it == component_contexts_.end()) {
    return nullptr;
  }
  return &it->second;
}

AssetLedger::ComponentContext* AssetLedger::GetContext(
    const std::string& public_key) {
  return GetContextImpl(public_key, /*create_if_missing=*/false);
}

AssetLedger::ComponentContext* AssetLedger::GetOrCreateContext(
    const std::string& public_key) {
  return GetContextImpl(public_key, /*create_if_missing=*/true);
}

AssetLedger::ComponentContext* AssetLedger::GetContextImpl(
    const std::string& public_key,
    bool create_if_missing) {
  auto it = component_contexts_.find(public_key);
  if (it == component_contexts_.end()) {
    if (create_if_missing) {
      return &component_contexts_[public_key];
    }
    return nullptr;
  }
  return &it->second;
}

void AssetLedger::SaveContexts(const std::vector<std::string>& public_keys) {
  ScopedDictPrefUpdate update(
      local_state_.get(),
      model_execution::prefs::localstate::kManifestAssetLedger);
  for (const std::string& public_key : public_keys) {
    const ComponentContext* context = GetContext(public_key);
    if (!context) {
      continue;
    }
    update->Set(public_key, context->ToValue());
  }
}

void AssetLedger::TrackAssets(const Manifest& manifest) {
  std::vector<std::string> keys_to_save;
  for (const auto& [asset_id, component] :
       manifest.GetAssets().on_demand_components()) {
    ComponentContext& context = *GetOrCreateContext(component.public_key());
    OnDeviceBaseModel base_model =
        GetBaseModelForComponent(asset_id, component);
    if ((context.asset_id() != asset_id ||
         context.base_model() != base_model) &&
        (context.NeedsCleanup() ||
         context.install_state() != ModelInstallState::kNeverInstalled)) {
      keys_to_save.push_back(component.public_key());
    }
    context.SetAssetId(asset_id);
    context.SetBaseModel(base_model);
  }
  if (!keys_to_save.empty()) {
    SaveContexts(keys_to_save);
  }
}

AssetLedger::ModelInstallState AssetLedger::GetModelInstallState(
    const PrefService& local_state,
    OnDeviceBaseModel model) {
  if (model == OnDeviceBaseModel::kUnknown) {
    return ModelInstallState::kNeverInstalled;
  }
  ModelInstallState result = ModelInstallState::kNeverInstalled;
  for (const auto [_, value] : local_state.GetDict(
           model_execution::prefs::localstate::kManifestAssetLedger)) {
    const base::DictValue* dict = value.GetIfDict();
    if (!dict) {
      continue;
    }
    ComponentContext context = ComponentContext::FromValue(*dict);
    if (context.base_model() != model) {
      continue;
    }
    if (context.install_state() == ModelInstallState::kInstalled) {
      return ModelInstallState::kInstalled;
    }
    if (context.install_state() == ModelInstallState::kUninstalledObsolete) {
      result = ModelInstallState::kUninstalledObsolete;
    } else if (context.install_state() == ModelInstallState::kUninstalled &&
               result == ModelInstallState::kNeverInstalled) {
      result = ModelInstallState::kUninstalled;
    }
  }
  return result;
}

// static
bool AssetLedger::HasAnyInstalledModel(const PrefService& local_state) {
  return AnyLedgerEntry(local_state, [](const ComponentContext& context) {
    return context.install_state() == ModelInstallState::kInstalled &&
           context.HasValidRequestedVersion();
  });
}

// static
bool AssetLedger::HasEverInstalledModel(const PrefService& local_state) {
  if (AnyLedgerEntry(local_state, [](const ComponentContext& context) {
        return context.install_state() != ModelInstallState::kNeverInstalled;
      })) {
    return true;
  }
  return local_state.GetTime(model_execution::prefs::localstate::
                                 kLastTimeEligibleForOnDeviceModelDownload) !=
         base::Time::Min();
}

}  // namespace optimization_guide
