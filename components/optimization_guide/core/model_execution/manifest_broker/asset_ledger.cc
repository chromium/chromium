// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/asset_ledger.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/function_ref.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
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
constexpr char kInstalledVersionKey[] = "installed_version";
constexpr char kInstallStateKey[] = "install_state";
constexpr char kPendingUninstallObsoleteKey[] = "pending_uninstall_obsolete";

// We use a dummy "requested version" for the ledger when we've started an
// uninstall of a version. This means it may still require cleanup, but we
// can't treat it as an installation of any real version.
constexpr char kUninstallingVersion[] = "uninstalling";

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

void AssetLedger::ComponentContext::CheckInvariants() const {
  // An on-demand download only runs while registered and not yet ready.
  DCHECK(!is_downloading_on_demand_ || (is_registered() && !IsReady()));
  // A confirmed in-memory install only exists while registered or registering,
  // and always matches `installed_version_` and `kInstalled`.
  DCHECK(!confirmed_install_.has_value() ||
         ((is_registered() || is_registering()) &&
          confirmed_install_->version.IsValid() &&
          installed_version_ == confirmed_install_->version.GetString() &&
          install_state_ == ModelInstallState::kInstalled));
  // Once registration completes, persisted `installed_version_` reflects the
  // confirmed in-memory install exactly.
  DCHECK(!is_registered() ||
         installed_version_ ==
             (confirmed_install_ ? std::optional<std::string>(
                                       confirmed_install_->version.GetString())
                                 : std::nullopt));
  DCHECK(!installed_version_.has_value() ||
         (!installed_version_->empty() && HasValidRequestedVersion()));
  DCHECK(!(is_registered() || is_registering()) || HasValidRequestedVersion());
  DCHECK(!is_uninstalling() || (requested_version_ == kUninstallingVersion &&
                                !installed_version_.has_value()));
  // Checked against `kUninstallingVersion` rather than `is_uninstalling()`
  // because an interrupted uninstall reloads as `kNotRegistered` until resumed.
  DCHECK(!pending_uninstall_obsolete_ ||
         requested_version_ == kUninstallingVersion);
}

bool AssetLedger::ComponentContext::NeedsCleanup() const {
  return !requested_version_.empty();
}

bool AssetLedger::ComponentContext::HasValidRequestedVersion() const {
  return !requested_version_.empty() &&
         requested_version_ != kUninstallingVersion;
}

bool AssetLedger::ComponentContext::IsReady() const {
  return confirmed_install_.has_value() &&
         confirmed_install_->version.GetString() == requested_version_;
}

bool AssetLedger::ComponentContext::IsReadyFor(
    const std::string& target_version) const {
  return IsReady() && requested_version_ == target_version;
}

std::optional<base::FilePath> AssetLedger::ComponentContext::GetReadyInstallDir(
    const std::string& target_version) const {
  if (!IsReadyFor(target_version)) {
    return std::nullopt;
  }
  return confirmed_install_->dir;
}

bool AssetLedger::ComponentContext::IsInstalledFor(
    const std::string& target_version) const {
  return installed_version_ == target_version;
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
  switch (registration_state_) {
    case RegistrationState::kUninstalling:
      return mojom::BrokerAssetState::kUninstalling;
    case RegistrationState::kRegistering:
      return IsReady() ? mojom::BrokerAssetState::kReady
                       : mojom::BrokerAssetState::kRegistering;
    case RegistrationState::kRegistered:
      if (IsReady()) {
        return mojom::BrokerAssetState::kReady;
      }
      return is_downloading_on_demand_
                 ? mojom::BrokerAssetState::kForegroundInstalling
                 : mojom::BrokerAssetState::kNotInstalled;
    case RegistrationState::kNotRegistered:
      return mojom::BrokerAssetState::kNotInstalled;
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
  if (confirmed_install_.has_value() &&
      requested_version_ != confirmed_install_->version.GetString()) {
    asset_info->error = base::StrCat(
        {"Mismatched version: ", confirmed_install_->version.GetString()});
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
  if (!is_registering()) {
    registration_state_ = RegistrationState::kNotRegistered;
    requested_version_.clear();
  }
  is_downloading_on_demand_ = false;
  confirmed_install_ = std::nullopt;
  installed_version_ = std::nullopt;
  logged_registration_modes_ = 0;
  retry_backoff_.Reset();
  const bool is_obsolete = std::exchange(pending_uninstall_obsolete_, false);
  // Keep `kNeverInstalled` when cleaning up incomplete registrations.
  bool was_installed = false;
  if (install_state_ == ModelInstallState::kInstalled) {
    install_state_ = is_obsolete ? ModelInstallState::kUninstalledObsolete
                                 : ModelInstallState::kUninstalled;
    was_installed = true;
  }
  CheckInvariants();
  return was_installed;
}

void AssetLedger::ComponentContext::SetRegistering(
    const std::string& target_version) {
  CHECK(!target_version.empty());
  CHECK_NE(target_version, kUninstallingVersion);
  CHECK(!is_registering() && !is_uninstalling());
  registration_state_ = RegistrationState::kRegistering;
  is_downloading_on_demand_ = false;
  requested_version_ = target_version;
  confirmed_install_ = std::nullopt;
  pending_uninstall_obsolete_ = false;
  logged_registration_modes_ = 0;
  retry_backoff_.Reset();
  CheckInvariants();
}

bool AssetLedger::ComponentContext::SetRegistered() {
  CHECK(is_registering());
  registration_state_ = RegistrationState::kRegistered;
  bool persisted_changed = false;
  // `OnAssetReady()` runs before `InstallerRegistered()` when a valid version
  // is on disk. If it did not run, nothing is installed on disk.
  if (!confirmed_install_.has_value() && installed_version_.has_value()) {
    installed_version_ = std::nullopt;
    persisted_changed = true;
  }
  CheckInvariants();
  return persisted_changed;
}

void AssetLedger::ComponentContext::SetOnDemandDownloading() {
  CHECK(is_registered() && !is_downloading_on_demand_ && !IsReady());
  is_downloading_on_demand_ = true;
  retry_backoff_.OnDownloadStarted();
  CheckInvariants();
}

bool AssetLedger::ComponentContext::OnDownloadIncomplete(
    bool is_connection_metered) {
  CHECK(is_downloading_on_demand_);
  is_downloading_on_demand_ = false;
  const bool retry_immediately =
      retry_backoff_.OnDownloadIncomplete(is_connection_metered);
  CheckInvariants();
  return retry_immediately;
}

std::pair<AssetLedger::ModelInstallState, bool>
AssetLedger::ComponentContext::OnAssetReady(const base::FilePath& install_dir,
                                            const base::Version& version) {
  CHECK(version.IsValid());
  CHECK(is_registered() || is_registering());
  confirmed_install_.emplace(install_dir, version);
  if (IsReady()) {
    is_downloading_on_demand_ = false;
    retry_backoff_.Reset();
  }
  const std::string version_str = version.GetString();
  bool persisted_changed = (installed_version_ != version_str);
  installed_version_ = version_str;
  DCHECK(!pending_uninstall_obsolete_);
  const ModelInstallState previous_install_state =
      std::exchange(install_state_, ModelInstallState::kInstalled);
  if (previous_install_state != ModelInstallState::kInstalled) {
    persisted_changed = true;
  }
  CheckInvariants();
  return {previous_install_state, persisted_changed};
}

void AssetLedger::ComponentContext::SetUninstalling(
    Manifest::UninstallReason reason) {
  CHECK(!is_registering() && !is_uninstalling());
  const bool resuming_uninstall = (requested_version_ == kUninstallingVersion);
  registration_state_ = RegistrationState::kUninstalling;
  is_downloading_on_demand_ = false;
  requested_version_ = kUninstallingVersion;
  confirmed_install_ = std::nullopt;
  installed_version_ = std::nullopt;
  retry_backoff_.Reset();
  // Preserve any persisted obsolete disposition when resuming an interrupted
  // uninstall after a restart (even if the component is absent under an
  // uninstall manifest such as `kInsufficientDisk`).
  if (!resuming_uninstall) {
    pending_uninstall_obsolete_ = IsObsoleteUninstallReason(reason);
  }
  CheckInvariants();
}

void AssetLedger::ComponentContext::SetOrphaned(
    const std::optional<base::Version>& version) {
  CHECK(registration_state_ == RegistrationState::kNotRegistered);
  CHECK(requested_version_.empty());
  CHECK(!version || version->IsValid());
  pending_uninstall_obsolete_ = false;
  if (version) {
    requested_version_ = version->GetString();
    installed_version_ = version->GetString();
    install_state_ = ModelInstallState::kInstalled;
  } else {
    // Directory exists on disk with no single usable version; mark for cleanup
    // without recording it as installed.
    requested_version_ = kUninstallingVersion;
    installed_version_ = std::nullopt;
  }
  CheckInvariants();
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

  if (context.HasValidRequestedVersion()) {
    if (std::optional<std::string_view> installed =
            value.FindStr(kInstalledVersionKey)) {
      if (!installed->empty()) {
        context.installed_version_ = std::string(*installed);
      }
    } else if (context.install_state_ == ModelInstallState::kInstalled) {
      // Backfill `installed_version_` for entries written before it was stored.
      context.installed_version_ = context.requested_version_;
    }
  }

  if (context.requested_version_ == kUninstallingVersion) {
    context.pending_uninstall_obsolete_ =
        value.FindBool(kPendingUninstallObsoleteKey).value_or(false);
  }

  context.CheckInvariants();
  return context;
}

base::DictValue AssetLedger::ComponentContext::ToValue() const {
  base::DictValue dict;
  dict.Set(kAssetIdKey, asset_id_);
  if (base_model_ != OnDeviceBaseModel::kUnknown) {
    dict.Set(kModelIdKey, static_cast<int>(base_model_));
  }
  dict.Set(kRequestedVersionKey, requested_version_);
  // Always write "" when unset so `FromValue()` skips legacy backfill.
  dict.Set(kInstalledVersionKey, installed_version_.value_or(""));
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

AssetLedger::ComponentContext& AssetLedger::GetMutableContextChecked(
    const std::string& public_key) {
  auto it = component_contexts_.find(public_key);
  CHECK(it != component_contexts_.end());
  return it->second;
}

AssetLedger::ComponentContext& AssetLedger::GetOrCreateContext(
    const std::string& public_key) {
  return component_contexts_[public_key];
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
    ComponentContext& context = GetOrCreateContext(component.public_key());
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

void AssetLedger::SetRegistering(const std::string& public_key,
                                 const std::string& target_version) {
  GetMutableContextChecked(public_key).SetRegistering(target_version);
  SaveContexts({public_key});
}

void AssetLedger::SetRegistered(const std::string& public_key) {
  if (GetMutableContextChecked(public_key).SetRegistered()) {
    SaveContexts({public_key});
  }
}

void AssetLedger::SetOnDemandDownloading(const std::string& public_key) {
  GetMutableContextChecked(public_key).SetOnDemandDownloading();
}

AssetLedger::ModelInstallState AssetLedger::OnAssetReady(
    const std::string& public_key,
    const base::FilePath& install_dir,
    const base::Version& version) {
  auto [previous_install_state, persisted_changed] =
      GetMutableContextChecked(public_key).OnAssetReady(install_dir, version);
  if (persisted_changed) {
    SaveContexts({public_key});
  }
  return previous_install_state;
}

void AssetLedger::SetUninstalling(const std::string& public_key,
                                  Manifest::UninstallReason reason) {
  GetMutableContextChecked(public_key).SetUninstalling(reason);
  SaveContexts({public_key});
}

bool AssetLedger::SetUninstallComplete(const std::string& public_key) {
  const bool was_installed =
      GetMutableContextChecked(public_key).SetUninstallComplete();
  SaveContexts({public_key});
  return was_installed;
}

void AssetLedger::SetOrphaned(const std::string& public_key,
                              const std::optional<base::Version>& version) {
  GetOrCreateContext(public_key).SetOrphaned(version);
  SaveContexts({public_key});
}

bool AssetLedger::MarkRegistrationModeLogged(const std::string& public_key,
                                             int mode) {
  return GetMutableContextChecked(public_key).MarkRegistrationModeLogged(mode);
}

void AssetLedger::ResetRetryBackoff(const std::string& public_key) {
  GetMutableContextChecked(public_key).retry_backoff_.Reset();
}

bool AssetLedger::OnDownloadIncomplete(const std::string& public_key,
                                       bool is_connection_metered) {
  return GetMutableContextChecked(public_key)
      .OnDownloadIncomplete(is_connection_metered);
}

void AssetLedger::OnMeteredConnectionChanged() {
  for (auto& [public_key, context] : component_contexts_) {
    context.retry_backoff_.OnMeteredConnectionChanged(
        context.is_downloading_on_demand());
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
bool AssetLedger::AnyLedgerEntry(
    const PrefService& local_state,
    base::FunctionRef<bool(const ComponentContext&)> predicate) {
  for (const auto [_, value] : local_state.GetDict(
           model_execution::prefs::localstate::kManifestAssetLedger)) {
    const base::DictValue* dict = value.GetIfDict();
    if (dict && predicate(ComponentContext::FromValue(*dict))) {
      return true;
    }
  }
  return false;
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
