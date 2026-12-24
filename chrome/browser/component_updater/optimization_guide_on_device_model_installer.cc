// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/component_updater/optimization_guide_on_device_model_installer.h"

#include <stdint.h>

#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notimplemented.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/system/sys_info.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/task/updateable_sequenced_task_runner.h"
#include "base/values.h"
#include "base/version.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/browser_process.h"
#include "components/component_updater/component_installer.h"
#include "components/component_updater/component_updater_paths.h"
#include "components/component_updater/component_updater_service.h"
#include "components/crx_file/id_util.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager_delegate.h"
#include "components/optimization_guide/core/model_execution/manifest_provider.h"
#include "components/update_client/crx_update_item.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/utils.h"
#include "content/public/browser/browser_thread.h"
#include "crypto/hash.h"
#include "net/base/network_change_notifier.h"

namespace component_updater {

// Helper class allowlisted as a friend of OnDemandUpdater to make the
// OnDemandUpdate() call.
class OnDeviceModelUpdater {
 public:
  static void OnDemandInstall(const std::string& id,
                              OnDemandUpdater::Priority priority,
                              Callback callback = base::DoNothing()) {
    g_browser_process->component_updater()->GetOnDemandUpdater().OnDemandUpdate(
        id, priority, std::move(callback));
  }
};

namespace {

// This model asset predates Manifest and has a special install path.
// Extension id is fklghjjljmnfjoepjmlobpekiapffcja.
constexpr base::FilePath::CharType kLegacyBaseModelPath[] =
    FILE_PATH_LITERAL("OptGuideOnDeviceModel");
constexpr uint8_t kLegacyBaseModelPublicKeySHA256[32] = {
    0x5a, 0xb6, 0x79, 0x9b, 0x9c, 0xd5, 0x9e, 0x4f, 0x9c, 0xbe, 0x1f,
    0x4a, 0x80, 0xf5, 0x52, 0x90, 0x74, 0xea, 0x87, 0x3a, 0xf9, 0x91,
    0x00, 0x26, 0x43, 0x86, 0x03, 0x36, 0xa6, 0x38, 0x86, 0x63};
static_assert(std::size(kLegacyBaseModelPublicKeySHA256) ==
              crypto::hash::kSha256Size);

constexpr base::FilePath::CharType kManifestModelDirName[] =
    FILE_PATH_LITERAL("OptGuideManifestModel");

// Extension id is ceofaddefefcbblgcgnibnonglccbfja.
constexpr char kOptimizationGuideModelsManifestName[] =
    "Optimization Guide On DeviceModels Manifest";
constexpr base::FilePath::CharType kManifestRelativeInstallDir[] =
    FILE_PATH_LITERAL("OptimizationGuideModelsManifest");
constexpr uint8_t kManifestPublicKeySHA256[32] = {
    0x24, 0xe5, 0x03, 0x34, 0x54, 0x52, 0x11, 0xb6, 0x26, 0xd8, 0x1d,
    0xed, 0x6b, 0x22, 0x15, 0x90, 0x9a, 0x44, 0xf0, 0x88, 0xdc, 0x19,
    0xfa, 0x5d, 0xd4, 0x55, 0xf7, 0x95, 0x88, 0xff, 0xfd, 0x8a};
static_assert(std::size(kManifestPublicKeySHA256) == crypto::hash::kSha256Size);

BASE_FEATURE(kModelManifestChannelFeature,
             "ModelManifestChannel",
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(std::string,
                   kModelManifestChannel,
                   &kModelManifestChannelFeature,
                   "");

bool GetPublicKeyHashFromHex(const std::string& public_key_hex,
                             std::vector<uint8_t>* public_key_hash) {
  if (!base::HexStringToBytes(public_key_hex, public_key_hash)) {
    return false;
  }
  return public_key_hash->size() == 32;
}

std::string GenerateIdFromPublicKeyHex(const std::string& public_key_hex) {
  return optimization_guide::GetCrxIdFromPublicKeyHex(public_key_hex)
      .value_or(std::string());
}

base::FilePath GetComponentInstallDirectory() {
  base::FilePath local_install_path;
  base::PathService::Get(component_updater::DIR_COMPONENT_USER,
                         &local_install_path);
  return local_install_path;
}

// Heuristic to infer the installed version of a component from its directory
// structure on disk. If this matches the version that `ManifestAssetManager`
// wants to keep installed, it will register it with component updater (this may
// cause component updater to finish an install / reinstall if it's not actually
// installed, but this should be unlikely). If this does not match the target
// version, `ManifestAssetManager` will take an action to clean it up (either
// uninstalling it, or registering the component if we want to download a
// different version).
std::optional<base::Version> InferInstalledComponentVersion(
    const base::FilePath& component_base_dir) {
  base::FileEnumerator enumerator(component_base_dir, /*recursive=*/false,
                                  base::FileEnumerator::DIRECTORIES);
  std::optional<base::Version> inferred_version;
  for (base::FilePath path = enumerator.Next(); !path.empty();
       path = enumerator.Next()) {
    base::Version version(path.BaseName().MaybeAsASCII());
    if (!version.IsValid()) {
      continue;
    }
    if (inferred_version) {
      // Multiple version directories are present; return nullopt so it is
      // guaranteed not to match any target version and `ManifestAssetManager`
      // cleans it up.
      return std::nullopt;
    }
    inferred_version = std::move(version);
  }
  return inferred_version;
}

bool HasRemainingVersionDir(const base::FilePath& base_dir) {
  base::FileEnumerator enumerator(base_dir, /*recursive=*/false,
                                  base::FileEnumerator::DIRECTORIES);
  for (base::FilePath path = enumerator.Next(); !path.empty();
       path = enumerator.Next()) {
    if (base::Version(path.BaseName().MaybeAsASCII()).IsValid()) {
      return true;
    }
  }
  return false;
}

std::vector<optimization_guide::ManifestAssetManagerDelegate::InstalledAsset>
FindInstalledAssetsOnDisk(const base::FilePath& component_install_dir) {
  std::vector<optimization_guide::ManifestAssetManagerDelegate::InstalledAsset>
      installed_assets;
  if (component_install_dir.empty()) {
    return installed_assets;
  }

  base::FilePath legacy_dir =
      component_install_dir.Append(kLegacyBaseModelPath);
  if (base::DirectoryExists(legacy_dir)) {
    installed_assets.push_back({
        .public_key_hex = base::HexEncodeLower(kLegacyBaseModelPublicKeySHA256),
        .version = InferInstalledComponentVersion(legacy_dir),
    });
  }

  base::FileEnumerator enumerator(
      component_install_dir.Append(kManifestModelDirName),
      /*recursive=*/false, base::FileEnumerator::DIRECTORIES);
  for (base::FilePath path = enumerator.Next(); !path.empty();
       path = enumerator.Next()) {
    std::string filename = path.BaseName().MaybeAsASCII();
    std::vector<uint8_t> hash;
    if (!GetPublicKeyHashFromHex(filename, &hash)) {
      continue;
    }
    installed_assets.push_back({
        .public_key_hex = std::move(filename),
        .version = InferInstalledComponentVersion(path),
    });
  }
  return installed_assets;
}

std::optional<base::ByteSize> GetFreeDiskSpaceFromSystem(
    const base::FilePath& path) {
  std::optional<base::SysInfo::DiskSpaceInfo> disk_space =
      base::SysInfo::AmountOfDiskSpace(path);
  return disk_space ? std::make_optional(disk_space->available) : std::nullopt;
}

std::optional<base::ByteSize> GetStagingFreeDiskSpaceFromSystem() {
  std::optional<base::FilePath> staging_dir = update_client::GetTempDirectory();
  return staging_dir ? GetFreeDiskSpaceFromSystem(*staging_dir) : std::nullopt;
}

// A generic installer policy for components listed as Assets in the On-Device
// Model Manifest.
class ManifestAssetInstallerPolicy final : public ComponentInstallerPolicy {
 public:
  // `asset_manager` has the lifetime till all profiles are closed. It could
  // slightly vary from lifetime of `this` which runs in separate task runner,
  // and could get destroyed slightly later than `state_manager`.
  ManifestAssetInstallerPolicy(
      std::string public_key_hex,
      std::string target_version,
      std::string component_name,
      base::WeakPtr<
          optimization_guide::ManifestAssetManagerDelegate::AssetManager>
          asset_manager)
      : public_key_hex_(std::move(public_key_hex)),
        target_version_(std::move(target_version)),
        component_name_(std::move(component_name)),
        asset_manager_(std::move(asset_manager)) {
    if (!GetPublicKeyHashFromHex(public_key_hex_, &public_key_hash_)) {
      LOG(ERROR) << "Invalid public key hex: [" << public_key_hex_ << "]";
    }
  }

  ~ManifestAssetInstallerPolicy() override = default;

  ManifestAssetInstallerPolicy(const ManifestAssetInstallerPolicy&) = delete;
  ManifestAssetInstallerPolicy& operator=(const ManifestAssetInstallerPolicy&) =
      delete;

 private:
  bool SupportsGroupPolicyEnabledComponentUpdates() const override {
    // This component is not security critical.
    return true;
  }

  bool RequiresNetworkEncryption() const override {
    // Model assets are shared across eligible devices and do not require
    // confidentiality, allowing HTTP caching for enterprises and testing.
    return false;
  }

  update_client::CrxInstaller::Result OnCustomInstall(
      const base::DictValue& manifest,
      const base::FilePath& install_dir) override {
    return update_client::CrxInstaller::Result(
        update_client::InstallError::NONE);
  }

  bool AllowCachedCopies() const override {
    // Models use a lot of disk space, and typically don't delta compress well,
    // so the disk space cost of keeping cached copies is too expensive.
    return false;
  }

  bool AllowUpdatesOnMeteredConnections() const override {
    // Model assets are large so we don't want to download them on metered
    // connections.
    return false;
  }

  bool VerifyInstallation(const base::DictValue& manifest,
                          const base::FilePath& install_dir) const override {
    return optimization_guide::ManifestAssetManagerDelegate::VerifyInstallation(
        install_dir, manifest);
  }

  void OnCustomUninstall() override {
    // Report leftover version directories, e.g. when the on-device model
    // service still had files open on Windows, so the uninstall can be retried.
    base::FilePath components_dir;
    const bool files_remaining =
        base::PathService::Get(component_updater::DIR_COMPONENT_USER,
                               &components_dir) &&
        HasRemainingVersionDir(components_dir.Append(GetRelativeInstallDir()));
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(&optimization_guide::ManifestAssetManagerDelegate::
                           AssetManager::OnAssetUninstalled,
                       asset_manager_, public_key_hex_, files_remaining));
  }

  void OnVersionDirectoryDeleteResult(VersionDirectoryDeleteReason reason,
                                      base::File::Error error) const override {
    std::string_view operation;
    switch (reason) {
      case VersionDirectoryDeleteReason::kUnselectedVersion:
        operation = "DeleteUnselected";
        break;
      case VersionDirectoryDeleteReason::kUninstall:
        operation = "Uninstall";
        break;
    }
    base::UmaHistogramExactLinear(
        base::StrCat({"OptimizationGuide.OnDeviceModel."
                      "ComponentDirectoryDeleteResult.",
                      operation}),
        -error, -base::File::FILE_ERROR_MAX);
  }

  base::FilePath GetRelativeInstallDir() const override {
    // Temporary redirection to avoid re-downloading the legacy model again.
    return std::ranges::equal(public_key_hash_,
                              base::span(kLegacyBaseModelPublicKeySHA256))
               ? base::FilePath(kLegacyBaseModelPath)
               : base::FilePath(kManifestModelDirName)
                     .AppendASCII(public_key_hex_);
  }

  void GetHash(std::vector<uint8_t>* hash) const override {
    *hash = public_key_hash_;
  }

  std::string GetName() const override {
    return base::StrCat(
        {"Optimization Guide Manifest Component: ", component_name_});
  }

  update_client::InstallerAttributes GetInstallerAttributes() const override {
    return {{"target_version", target_version_}};
  }

  void ComponentReady(const base::Version& version,
                      const base::FilePath& install_dir,
                      base::DictValue manifest) override {
    if (asset_manager_) {
      asset_manager_->OnAssetReady(public_key_hex_, version, install_dir);
    }
  }

  const std::string public_key_hex_;
  std::vector<uint8_t> public_key_hash_;
  const std::string target_version_;
  const std::string component_name_;
  // The manifest asset manager should be accessed in the UI thread.
  base::WeakPtr<optimization_guide::ManifestAssetManagerDelegate::AssetManager>
      asset_manager_;
};

// Installer policy for the component that contains the model manifest config.
class ManifestConfigInstallerPolicy final : public ComponentInstallerPolicy {
  using ReadyCallback = base::RepeatingCallback<void(base::FilePath)>;

 public:
  ManifestConfigInstallerPolicy(ReadyCallback on_ready_callback,
                                base::FilePath required_file_name,
                                bool allow_updates_on_metered_connections)
      : on_ready_callback_(std::move(on_ready_callback)),
        required_file_name_(std::move(required_file_name)),
        allow_updates_on_metered_connections_(
            allow_updates_on_metered_connections) {}

  ManifestConfigInstallerPolicy(const ManifestConfigInstallerPolicy&) = delete;
  ManifestConfigInstallerPolicy& operator=(
      const ManifestConfigInstallerPolicy&) = delete;

 private:
  bool SupportsGroupPolicyEnabledComponentUpdates() const override {
    // This component is not security critical.
    return true;
  }

  bool RequiresNetworkEncryption() const override {
    // The same manifest is delivered to all users.
    return false;
  }

  update_client::CrxInstaller::Result OnCustomInstall(
      const base::DictValue& manifest,
      const base::FilePath& install_dir) override {
    return update_client::CrxInstaller::Result(
        update_client::InstallError::NONE);
  }

  bool AllowCachedCopies() const override {
    // Manifest component is small, and should delta compress well.
    return true;
  }

  bool AllowUpdatesOnMeteredConnections() const override {
    return allow_updates_on_metered_connections_;
  }

  bool VerifyInstallation(const base::DictValue& manifest,
                          const base::FilePath& install_dir) const override {
    return base::PathExists(install_dir.Append(required_file_name_));
  }

  base::FilePath GetRelativeInstallDir() const override {
    return base::FilePath(kManifestRelativeInstallDir);
  }

  void GetHash(std::vector<uint8_t>* hash) const override {
    hash->assign_range(kManifestPublicKeySHA256);
  }

  std::string GetName() const override {
    return kOptimizationGuideModelsManifestName;
  }

  update_client::InstallerAttributes GetInstallerAttributes() const override {
    return {{"manifest_channel", kModelManifestChannel.Get()}};
  }

  // Manifest should never be uninstalled.
  void OnCustomUninstall() override {}

  void ComponentReady(const base::Version& version,
                      const base::FilePath& install_dir,
                      base::DictValue manifest) override {
    on_ready_callback_.Run(install_dir);
  }

  ReadyCallback on_ready_callback_;
  // The file expected in the component installation directory. Verification
  // policy rejects the installation if this path does not exist.
  const base::FilePath required_file_name_;
  const bool allow_updates_on_metered_connections_;
};

class ManifestProviderImpl final : public optimization_guide::ManifestProvider {
 public:
  ManifestProviderImpl(
      base::FilePath required_file_name,
      bool allow_updates_on_metered_connections,
      base::TaskPriority task_priority,
      std::optional<OnDemandUpdater::Priority> on_demand_priority)
      : required_file_name_(std::move(required_file_name)),
        allow_updates_on_metered_connections_(
            allow_updates_on_metered_connections),
        task_priority_(task_priority),
        on_demand_priority_(on_demand_priority) {}

  base::CallbackListSubscription ListenForManifestReady(
      ReadyCallback on_ready) override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
    if (!manifest_dir_.empty()) {
      on_ready.Run(manifest_dir_);
    } else if (initial_check_completed_) {
      on_ready.Run(std::nullopt);
    }
    auto subscription = manifest_ready_callbacks_.Add(std::move(on_ready));
    MaybeRegisterManifestComponent();
    return subscription;
  }

 private:
  void MaybeRegisterManifestComponent() {
    if (manifest_registered_ || !g_browser_process) {
      return;
    }

    ComponentUpdateService* cus = g_browser_process->component_updater();
    if (!cus) {
      return;
    }

    manifest_registered_ = true;
    auto installer = base::MakeRefCounted<ComponentInstaller>(
        std::make_unique<ManifestConfigInstallerPolicy>(
            base::BindRepeating(&ManifestProviderImpl::OnManifestReady,
                                weak_ptr_factory_.GetWeakPtr()),
            required_file_name_, allow_updates_on_metered_connections_),
        /*action_handler=*/nullptr, task_priority_);
    installer->Register(
        cus,
        base::BindOnce(&ManifestProviderImpl::OnManifestRegistrationComplete,
                       weak_ptr_factory_.GetWeakPtr()));
  }

  void OnManifestRegistrationComplete() {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    if (!on_demand_priority_) {
      OnInitialCheckComplete();
      return;
    }
    if (!g_browser_process || !g_browser_process->component_updater()) {
      return;
    }
    OnDeviceModelUpdater::OnDemandInstall(
        crx_file::id_util::GenerateIdFromHash(kManifestPublicKeySHA256),
        *on_demand_priority_,
        base::IgnoreArgs<update_client::Error>(
            base::BindOnce(&ManifestProviderImpl::OnInitialCheckComplete,
                           weak_ptr_factory_.GetWeakPtr())));
  }

  void OnInitialCheckComplete() {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    initial_check_completed_ = true;
    // ComponentInstaller invokes ComponentReady() before completion callbacks.
    if (manifest_dir_.empty()) {
      manifest_ready_callbacks_.Notify(std::nullopt);
    }
  }

  void OnManifestReady(base::FilePath install_dir) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    manifest_dir_ = std::move(install_dir);
    manifest_ready_callbacks_.Notify(manifest_dir_);
  }

  const base::FilePath required_file_name_;
  const bool allow_updates_on_metered_connections_;
  const base::TaskPriority task_priority_;
  const std::optional<OnDemandUpdater::Priority> on_demand_priority_;
  bool manifest_registered_ = false;
  bool initial_check_completed_ = false;
  base::FilePath manifest_dir_;
  base::RepeatingCallbackList<void(std::optional<base::FilePath>)>
      manifest_ready_callbacks_;
  base::WeakPtrFactory<ManifestProviderImpl> weak_ptr_factory_{this};
};

// Tracks whether the active network connection is metered and notifies
// `AssetManager::OnMeteredConnectionChanged()` when the metered state flips or
// when reconnecting to an unmetered network after being offline.
//
// Observes both `ConnectionCostObserver` (native OS cost signals) and
// `NetworkChangeObserver` (platforms deriving cost from connection type),
// deduplicating redundant notifications across the two. While offline,
// `NetworkChangeNotifier::GetConnectionCost()` reports
// `CONNECTION_COST_UNMETERED` for `CONNECTION_NONE`; `last_is_metered_`
// preserves the last online metered state until connectivity returns.
class MeteredConnectionMonitor final
    : public net::NetworkChangeNotifier::ConnectionCostObserver,
      public net::NetworkChangeNotifier::NetworkChangeObserver {
 public:
  using AssetManager =
      optimization_guide::ManifestAssetManagerDelegate::AssetManager;

  MeteredConnectionMonitor() {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    net::NetworkChangeNotifier::AddConnectionCostObserver(this);
    net::NetworkChangeNotifier::AddNetworkChangeObserver(this);
  }

  ~MeteredConnectionMonitor() override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    net::NetworkChangeNotifier::RemoveNetworkChangeObserver(this);
    net::NetworkChangeNotifier::RemoveConnectionCostObserver(this);
  }

  MeteredConnectionMonitor(const MeteredConnectionMonitor&) = delete;
  MeteredConnectionMonitor& operator=(const MeteredConnectionMonitor&) = delete;

  void SetAssetManager(base::WeakPtr<AssetManager> asset_manager) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    asset_manager_ = std::move(asset_manager);
  }

  bool IsConnectionMetered() const {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    return net::NetworkChangeNotifier::IsOffline()
               ? last_is_metered_
               : IsCurrentConnectionMetered();
  }

  // net::NetworkChangeNotifier::ConnectionCostObserver:
  void OnConnectionCostChanged(
      net::NetworkChangeNotifier::ConnectionCost /*cost*/) override {
    MaybeNotifyChanged();
  }

  // net::NetworkChangeNotifier::NetworkChangeObserver:
  void OnNetworkChanged(
      net::NetworkChangeNotifier::ConnectionType /*type*/) override {
    MaybeNotifyChanged();
  }

 private:
  static bool IsCurrentConnectionMetered() {
    return net::NetworkChangeNotifier::GetConnectionCost() ==
           net::NetworkChangeNotifier::CONNECTION_COST_METERED;
  }

  void MaybeNotifyChanged() {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    if (net::NetworkChangeNotifier::IsOffline()) {
      was_offline_ = true;
      return;
    }
    const bool reconnected = std::exchange(was_offline_, false);
    const bool is_metered = IsCurrentConnectionMetered();
    if (is_metered == last_is_metered_ && (!reconnected || is_metered)) {
      return;
    }
    last_is_metered_ = is_metered;
    if (asset_manager_) {
      asset_manager_->OnMeteredConnectionChanged();
    }
  }

  base::WeakPtr<AssetManager> asset_manager_;
  bool last_is_metered_ = IsCurrentConnectionMetered();
  bool was_offline_ = net::NetworkChangeNotifier::IsOffline();
};

// Dispatches on-demand component updates via `OnDemandUpdater` and notifies
// `AssetManager::OnUpdateRequestComplete()` when the latest in-flight request
// for a component finishes.
//
// `OnDemandUpdater::OnDemandUpdate()` does not support cancelling an
// already-bound completion callback. To ignore stale callbacks when a
// component's update is superseded by a new `RequestUpdate()`,
// `RegisterOnDemandComponent()`, or `Uninstall()`, each request is tagged with
// a monotonically increasing `request_id` in `in_flight_requests_`; only a
// callback matching the current `request_id` for that key is forwarded.
class OnDemandUpdateTracker {
 public:
  using AssetManager =
      optimization_guide::ManifestAssetManagerDelegate::AssetManager;

  OnDemandUpdateTracker() = default;
  ~OnDemandUpdateTracker() = default;

  OnDemandUpdateTracker(const OnDemandUpdateTracker&) = delete;
  OnDemandUpdateTracker& operator=(const OnDemandUpdateTracker&) = delete;

  void SetAssetManager(base::WeakPtr<AssetManager> asset_manager) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    asset_manager_ = std::move(asset_manager);
  }

  void RequestUpdate(const std::string& public_key_hex, bool is_background) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    const uint64_t request_id = ++next_request_id_;
    in_flight_requests_[public_key_hex] = request_id;
    auto callback = base::BindOnce(&OnDemandUpdateTracker::OnUpdateComplete,
                                   weak_ptr_factory_.GetWeakPtr(),
                                   public_key_hex, request_id);

    std::string crx_id = GenerateIdFromPublicKeyHex(public_key_hex);
    if (crx_id.empty()) {
      LOG(ERROR) << "Invalid public key hex in RequestUpdate: ["
                 << public_key_hex << "]";
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback),
                                    update_client::Error::INVALID_ARGUMENT));
      return;
    }
    if (!g_browser_process || !g_browser_process->component_updater()) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback),
                                    update_client::Error::SERVICE_ERROR));
      return;
    }

    OnDeviceModelUpdater::OnDemandInstall(
        crx_id,
        is_background ? OnDemandUpdater::Priority::BACKGROUND
                      : OnDemandUpdater::Priority::FOREGROUND,
        std::move(callback));
  }

  // Drops tracking for any in-flight `RequestUpdate()` on `public_key_hex` so
  // its eventual completion callback is ignored.
  void InvalidatePendingUpdate(const std::string& public_key_hex) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    in_flight_requests_.erase(public_key_hex);
  }

 private:
  void OnUpdateComplete(const std::string& public_key_hex,
                        uint64_t request_id,
                        update_client::Error error) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    if (error != update_client::Error::NONE &&
        error != update_client::Error::UPDATE_IN_PROGRESS) {
      VLOG(1) << "On-device model component update failed: "
              << std::to_underlying(error);
    }
    auto it = in_flight_requests_.find(public_key_hex);
    if (it == in_flight_requests_.end() || it->second != request_id) {
      return;
    }
    in_flight_requests_.erase(it);
    if (!asset_manager_) {
      return;
    }
    // `ComponentInstaller::Install()` posts `ComponentReady()` (`OnAssetReady`)
    // to the UI thread before running its install completion callback.
    asset_manager_->OnUpdateRequestComplete(public_key_hex, error);
  }

  base::WeakPtr<AssetManager> asset_manager_;
  uint64_t next_request_id_ = 0;
  base::flat_map<std::string, uint64_t> in_flight_requests_;
  base::WeakPtrFactory<OnDemandUpdateTracker> weak_ptr_factory_{this};
};

class ManifestAssetManagerDelegateImpl final
    : public optimization_guide::ManifestAssetManagerDelegate,
      public ServiceObserver {
 public:
  ManifestAssetManagerDelegateImpl()
      : manifest_provider_(
            base::FilePath(optimization_guide::kManifestFileName),
            // Desktop cannot download the manifest's models over metered
            // connections.
            /*allow_updates_on_metered_connections=*/false,
            base::TaskPriority::USER_VISIBLE,
            OnDemandUpdater::Priority::FOREGROUND) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  }

  ~ManifestAssetManagerDelegateImpl() override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    if (!registered_components_.empty() && g_browser_process &&
        g_browser_process->component_updater()) {
      g_browser_process->component_updater()->RemoveObserver(this);
    }
  }

  void SetAssetManager(base::WeakPtr<AssetManager> manager) override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    asset_manager_ = manager;
    metered_connection_monitor_.SetAssetManager(manager);
    update_tracker_.SetAssetManager(std::move(manager));
  }

  bool IsConnectionMetered() const override {
    return metered_connection_monitor_.IsConnectionMetered();
  }

  base::CallbackListSubscription ListenForManifestReady(
      ReadyCallback on_ready) override {
    return manifest_provider_.ListenForManifestReady(std::move(on_ready));
  }

  void GetFreeDiskSpace(base::OnceCallback<void(std::optional<base::ByteSize>)>
                            callback) const override {
#if BUILDFLAG(CHROME_FOR_TESTING)
    // In Chrome for Testing, the components we will use are explicitly
    // specified in configuration and are already on disk. Reporting max free
    // space here will suppress attempts to save space by uninstalling or
    // preventing installation of model components.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), base::ByteSize::Max()));
#else
    disk_task_runner_->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(&GetFreeDiskSpaceFromSystem,
                       GetComponentInstallDirectory()),
        std::move(callback));
#endif
  }

  void UpdateDiskSpaceCheckPriority(bool user_visible) override {
    disk_task_runner_->UpdatePriority(user_visible
                                          ? base::TaskPriority::USER_VISIBLE
                                          : base::TaskPriority::BEST_EFFORT);
  }

  void GetStagingFreeDiskSpace(
      base::OnceCallback<void(std::optional<base::ByteSize>)> callback)
      const override {
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
        base::BindOnce(&GetStagingFreeDiskSpaceFromSystem),
        std::move(callback));
  }

  void GetInstalledAssets(base::OnceCallback<void(std::vector<InstalledAsset>)>
                              callback) const override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
        base::BindOnce(&FindInstalledAssetsOnDisk,
                       GetComponentInstallDirectory()),
        std::move(callback));
  }

  void RegisterOnDemandComponent(const std::string& public_key_hex,
                                 const std::string& target_version,
                                 const std::string& component_name) override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
    update_tracker_.InvalidatePendingUpdate(public_key_hex);
    if (!g_browser_process) {
      return;
    }

    ComponentUpdateService* cus = g_browser_process->component_updater();
    if (!cus) {
      return;
    }

    std::string crx_id = GenerateIdFromPublicKeyHex(public_key_hex);
    if (!crx_id.empty()) {
      if (registered_components_.empty()) {
        cus->AddObserver(this);
      }
      registered_components_[crx_id] = public_key_hex;
    }

    auto installer = base::MakeRefCounted<ComponentInstaller>(
        std::make_unique<ManifestAssetInstallerPolicy>(
            public_key_hex, target_version, component_name, asset_manager_));

    auto register_callback = base::BindOnce(
        [](base::WeakPtr<AssetManager> manager,
           const std::string& public_key_hex,
           const std::string& target_version) {
          if (manager) {
            manager->InstallerRegistered(public_key_hex, target_version);
          }
        },
        asset_manager_, public_key_hex, target_version);

    installer->Register(cus, std::move(register_callback));
  }

  void Uninstall(const std::string& public_key_hex) override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
    update_tracker_.InvalidatePendingUpdate(public_key_hex);
    std::string crx_id = GenerateIdFromPublicKeyHex(public_key_hex);
    if (!crx_id.empty()) {
      ComponentUpdateService* cus =
          g_browser_process ? g_browser_process->component_updater() : nullptr;
      if (registered_components_.erase(crx_id) > 0 &&
          registered_components_.empty() && cus) {
        cus->RemoveObserver(this);
      }
      if (cus && cus->UnregisterComponent(crx_id)) {
        return;
      }
    }

    base::MakeRefCounted<ComponentInstaller>(
        std::make_unique<ManifestAssetInstallerPolicy>(
            public_key_hex, /*target_version=*/std::string(),
            /*component_name=*/std::string(), asset_manager_))
        ->Uninstall();
  }

  void RequestUpdate(const std::string& public_key_hex,
                     bool is_background) override {
    update_tracker_.RequestUpdate(public_key_hex, is_background);
  }

  // ServiceObserver:
  void OnEvent(const CrxUpdateItem& item) override {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    switch (item.state) {
      case update_client::ComponentState::kUpdated:
      case update_client::ComponentState::kUpToDate:
      case update_client::ComponentState::kUpdateError:
        break;
      case update_client::ComponentState::kNew:
      case update_client::ComponentState::kChecking:
      case update_client::ComponentState::kCanUpdate:
      case update_client::ComponentState::kDownloading:
      case update_client::ComponentState::kDecompressing:
      case update_client::ComponentState::kPatching:
      case update_client::ComponentState::kUpdating:
      case update_client::ComponentState::kRun:
        return;
    }

    auto it = registered_components_.find(item.id);
    if (it == registered_components_.end() || !asset_manager_) {
      return;
    }

    asset_manager_->OnAssetUpdateEvent(it->second, item.state,
                                       item.error_category, item.error_code);
  }

 private:
  ManifestProviderImpl manifest_provider_;
  base::WeakPtr<AssetManager> asset_manager_;
  MeteredConnectionMonitor metered_connection_monitor_;
  OnDemandUpdateTracker update_tracker_;

  // Maps component IDs to public key hex strings. When non-empty, `this`
  // monitors updates for the mapped components for logging.
  base::flat_map<std::string, std::string> registered_components_;
  const scoped_refptr<base::UpdateableSequencedTaskRunner> disk_task_runner_ =
      base::ThreadPool::CreateUpdateableSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
           base::ThreadPolicy::PREFER_BACKGROUND});
};

}  // namespace

std::unique_ptr<optimization_guide::ManifestAssetManagerDelegate>
CreateManifestAssetManagerDelegate() {
  return std::make_unique<ManifestAssetManagerDelegateImpl>();
}

std::unique_ptr<optimization_guide::ManifestProvider> CreateManifestProvider(
    base::FilePath required_file_name,
    bool allow_updates_on_metered_connections) {
  // Android uses this provider when USE_ON_DEVICE_MODEL_SERVICE is disabled,
  // so the desktop asset manager does not register the same component ID.
  // Registering both would replace the first policy.
  return std::make_unique<ManifestProviderImpl>(
      std::move(required_file_name), allow_updates_on_metered_connections,
      base::TaskPriority::BEST_EFFORT,
      /*on_demand_priority=*/std::nullopt);
}

}  // namespace component_updater
