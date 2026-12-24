// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/test/test_manifest_asset_manager_component_state.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/byte_size.h"
#include "base/callback_list.h"
#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/version.h"
#include "components/crx_file/id_util.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager_delegate.h"
#include "components/optimization_guide/core/model_execution/test/fake_component_update_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace optimization_guide {

namespace {

std::string GetCrxIdForPublicKey(const std::string& public_key) {
  if (std::optional<std::string> crx_id =
          GetCrxIdFromPublicKeyHex(public_key)) {
    return *crx_id;
  }
  std::vector<uint8_t> public_key_hash(public_key.begin(), public_key.end());
  public_key_hash.resize(32, 0);
  return crx_file::id_util::GenerateIdFromHash(public_key_hash);
}

}  // namespace

TestManifestAssetManagerComponentState::InstallTarget::InstallTarget() =
    default;

TestManifestAssetManagerComponentState::InstallTarget::InstallTarget(
    const std::string& public_key_hex,
    std::optional<base::Version> version)
    : public_key_hex(public_key_hex), version(std::move(version)) {}

TestManifestAssetManagerComponentState::InstallTarget::~InstallTarget() =
    default;

TestManifestAssetManagerComponentState::InstallTarget::InstallTarget(
    const InstallTarget&) = default;

TestManifestAssetManagerComponentState::InstallTarget&
TestManifestAssetManagerComponentState::InstallTarget::operator=(
    const InstallTarget&) = default;

class TestManifestAssetManagerComponentState::DelegateImpl final
    : public ManifestAssetManagerDelegate {
 public:
  explicit DelegateImpl(
      base::WeakPtr<TestManifestAssetManagerComponentState> state)
      : state_(state) {}
  ~DelegateImpl() override = default;

  base::CallbackListSubscription ListenForManifestReady(
      ReadyCallback on_ready) override {
    if (state_) {
      if (state_->manifest_install_completed_) {
        on_ready.Run(state_->manifest_path_);
      }
      return state_->manifest_ready_callbacks_.Add(std::move(on_ready));
    }
    return base::CallbackListSubscription();
  }

  void RegisterOnDemandComponent(const std::string& public_key_hex,
                                 const std::string& target_version,
                                 const std::string& component_name) override {
    if (!state_) {
      return;
    }
    VLOG(2) << "Register " << public_key_hex << " V:" << target_version;
    Registration& registration = state_->registrations_[public_key_hex];
    CHECK(!registration.pending_registration);
    CHECK(!registration.pending_uninstall);
    registration.target = {public_key_hex, base::Version(target_version)};
    registration.pending_registration = true;
    registration.registration_count++;

    if (!state_->defer_registration_callbacks_) {
      state_->RunPendingRegistrations(registration);
    }
  }

  void Uninstall(const std::string& public_key_hex) override {
    if (!state_) {
      return;
    }
    VLOG(2) << "Uninstall " << public_key_hex;
    Registration& registration = state_->registrations_[public_key_hex];
    CHECK(!registration.pending_registration);
    CHECK(!registration.pending_uninstall);
    registration.target.public_key_hex = public_key_hex;
    registration.target.version = std::nullopt;
    registration.pending_uninstall = true;
    ++registration.uninstall_count;

    if (!state_->defer_registration_callbacks_) {
      state_->RunPendingRegistrations(registration);
    }
  }

  void RequestUpdate(const std::string& public_key_hex,
                     bool is_background) override {
    if (!state_) {
      return;
    }
    VLOG(2) << "RequestUpdate " << public_key_hex;
    Registration& registration = state_->registrations_[public_key_hex];
    if (state_->is_connection_metered_ || state_->on_demand_update_error_) {
      registration.has_foreground_update_requested = false;
      registration.has_background_update_requested = false;
      if (state_->manager_) {
        update_client::Error error = state_->is_connection_metered_
                                         ? update_client::Error::UPDATE_DISABLED
                                         : *state_->on_demand_update_error_;
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(&ManifestAssetManagerDelegate::
                                          AssetManager::OnUpdateRequestComplete,
                                      state_->manager_, public_key_hex, error));
      }
      return;
    }
    if (is_background) {
      registration.has_background_update_requested = true;
    } else {
      registration.has_foreground_update_requested = true;
    }
    state_->MaybeCompleteDownload(public_key_hex);
  }

  void GetFreeDiskSpace(base::OnceCallback<void(std::optional<base::ByteSize>)>
                            callback) const override {
    if (state_) {
      state_->free_disk_space_call_count_++;
    }
    if (state_ && state_->defer_disk_space_callbacks_) {
      state_->pending_disk_space_callbacks_.push_back(std::move(callback));
      return;
    }
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<TestManifestAssetManagerComponentState> state,
               base::OnceCallback<void(std::optional<base::ByteSize>)> callback,
               std::optional<base::ByteSize> free_space) {
              std::move(callback).Run(free_space);
              if (state && state->on_free_disk_space_delivered_) {
                std::move(state->on_free_disk_space_delivered_).Run();
              }
            },
            state_, std::move(callback),
            state_ ? state_->free_disk_space_ : std::nullopt));
  }

  void GetStagingFreeDiskSpace(
      base::OnceCallback<void(std::optional<base::ByteSize>)> callback)
      const override {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback),
                                  state_ ? std::make_optional(
                                               state_->staging_free_disk_space_)
                                         : std::nullopt));
  }

  void SetAssetManager(base::WeakPtr<AssetManager> manager) override {
    if (state_) {
      state_->manager_ = std::move(manager);
    }
  }

  bool IsConnectionMetered() const override {
    return state_ && state_->is_connection_metered_;
  }

  void UpdateDiskSpaceCheckPriority(bool user_visible) override {
    if (state_) {
      state_->disk_space_priority_changes_.push_back(user_visible);
    }
  }

  void GetInstalledAssets(base::OnceCallback<void(std::vector<InstalledAsset>)>
                              callback) const override {
    std::vector<InstalledAsset> assets;
    if (state_) {
      for (const auto& [public_key, component] :
           state_->installed_components_) {
        assets.push_back({
            .public_key_hex = public_key,
            .version = component.target.version,
        });
      }
    }
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::move(assets)));
  }

 private:
  base::WeakPtr<TestManifestAssetManagerComponentState> state_;
};

void TestManifestAssetManagerComponentState::RunPendingDiskSpaceCallbacks() {
  for (auto& callback : std::exchange(pending_disk_space_callbacks_, {})) {
    std::move(callback).Run(free_disk_space_);
    if (on_free_disk_space_delivered_) {
      std::move(on_free_disk_space_delivered_).Run();
    }
  }
}

TestManifestAssetManagerComponentState::InstallableComponent::
    InstallableComponent() = default;

TestManifestAssetManagerComponentState::InstallableComponent::
    InstallableComponent(const InstallTarget& target,
                         const base::FilePath& install_dir)
    : target(target), install_dir(install_dir) {}

TestManifestAssetManagerComponentState::InstallableComponent::
    ~InstallableComponent() = default;

TestManifestAssetManagerComponentState::InstallableComponent::
    InstallableComponent(const InstallableComponent&) = default;

TestManifestAssetManagerComponentState::InstallableComponent&
TestManifestAssetManagerComponentState::InstallableComponent::operator=(
    const InstallableComponent&) = default;

TestManifestAssetManagerComponentState::Registration::Registration() = default;

TestManifestAssetManagerComponentState::Registration::~Registration() = default;

TestManifestAssetManagerComponentState::Registration::Registration(
    const Registration&) = default;

TestManifestAssetManagerComponentState::Registration&
TestManifestAssetManagerComponentState::Registration::operator=(
    const Registration&) = default;

TestManifestAssetManagerComponentState::
    TestManifestAssetManagerComponentState() {
  ON_CALL(component_update_service_,
          GetComponentDetails(testing::_, testing::_))
      .WillByDefault(
          [this](const std::string& id, update_client::CrxUpdateItem* item) {
            auto it = fake_components_.find(id);
            if (it == fake_components_.end()) {
              return false;
            }
            *item = it->second.CreateUpdateItem(
                it->second.downloaded_bytes() == it->second.total_bytes()
                    ? update_client::ComponentState::kUpdated
                    : update_client::ComponentState::kDownloading,
                it->second.downloaded_bytes());
            return true;
          });
}

TestManifestAssetManagerComponentState::
    ~TestManifestAssetManagerComponentState() = default;

std::unique_ptr<ManifestAssetManagerDelegate>
TestManifestAssetManagerComponentState::CreateDelegate() {
  return std::make_unique<DelegateImpl>(weak_ptr_factory_.GetWeakPtr());
}

void TestManifestAssetManagerComponentState::RunPendingRegistrations(
    const std::string& public_key) {
  auto it = registrations_.find(public_key);
  if (it != registrations_.end()) {
    RunPendingRegistrations(it->second);
  }
}

void TestManifestAssetManagerComponentState::RunPendingRegistrations(
    Registration& registration) {
  if (registration.pending_registration) {
    registration.pending_registration = false;
    bool is_already_installed = false;
    std::optional<base::Version> ready_version;
    base::FilePath ready_dir;
    auto it = installed_components_.find(registration.target.public_key_hex);
    if (it != installed_components_.end()) {
      is_already_installed =
          (it->second.target.version == registration.target.version);
      if (it->second.target.version.has_value()) {
        ready_version = *it->second.target.version;
        ready_dir = it->second.install_dir;
      }
    }
    if (manager_) {
      // Match `ComponentInstaller::FinishRegistration()`: invoke
      // `OnAssetReady()` (when a valid version is already on disk) and
      // `InstallerRegistered()` back-to-back in a single task.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<ManifestAssetManagerDelegate::AssetManager>
                     manager,
                 std::string public_key_hex,
                 std::optional<base::Version> ready_version,
                 base::FilePath ready_dir, std::string target_version) {
                if (!manager) {
                  return;
                }
                if (ready_version) {
                  manager->OnAssetReady(public_key_hex, *ready_version,
                                        ready_dir);
                }
                if (manager) {
                  manager->InstallerRegistered(public_key_hex, target_version);
                }
              },
              manager_, registration.target.public_key_hex,
              std::move(ready_version), std::move(ready_dir),
              registration.target.version->GetString()));
    }
    if (!is_already_installed) {
      MaybeCompleteDownload(registration.target.public_key_hex);
    }
  }
  if (registration.pending_uninstall) {
    registration.pending_uninstall = false;
    if (!uninstall_leaves_files_) {
      installed_components_.erase(registration.target.public_key_hex);
    }
    if (manager_) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              &ManifestAssetManagerDelegate::AssetManager::OnAssetUninstalled,
              manager_, registration.target.public_key_hex,
              uninstall_leaves_files_));
    }
  }
}

void TestManifestAssetManagerComponentState::RunPendingRegistrations() {
  for (auto& [public_key, registration] : registrations_) {
    RunPendingRegistrations(registration);
  }
}

void TestManifestAssetManagerComponentState::SetDownloadScenario(
    DownloadScenario scenario) {
  download_scenario_ = scenario;
  if (download_scenario_ != DownloadScenario::kOffline) {
    for (const auto& [public_key, component] : installable_components_) {
      MaybeCompleteDownload(component.target.public_key_hex);
    }
  }
}

void TestManifestAssetManagerComponentState::MaybeCompleteDownload(
    const std::string& public_key) {
  VLOG(2) << "MaybeCompleteDownload: " << public_key;
  if (download_scenario_ == DownloadScenario::kOffline ||
      is_connection_metered_) {
    return;
  }

  auto reg_it = registrations_.find(public_key);
  if (reg_it == registrations_.end() || !manager_) {
    return;
  }
  Registration& registration = reg_it->second;
  if (registration.pending_registration || registration.pending_uninstall) {
    return;  // Wait for callback
  }

  if (download_scenario_ == DownloadScenario::kThrottled &&
      !registration.has_foreground_update_requested) {
    return;
  }

  auto inst_it = installable_components_.find(registration.target);
  if (inst_it == installable_components_.end()) {
    return;
  }

  installed_components_[public_key] = inst_it->second;
  const bool had_update_requested =
      registration.has_foreground_update_requested ||
      registration.has_background_update_requested;
  registration.has_foreground_update_requested = false;
  registration.has_background_update_requested = false;

  std::string crx_id = GetCrxIdForPublicKey(public_key);
  FakeComponent comp(crx_id, 1000);
  auto item =
      comp.CreateUpdateItem(update_client::ComponentState::kUpdated, 1000);
  component_update_service_.SendUpdate(item);

  VLOG(2) << "Posted OnAssetReady: " << public_key;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ManifestAssetManagerDelegate::AssetManager::OnAssetReady,
                     manager_, inst_it->second.target.public_key_hex,
                     *inst_it->second.target.version,
                     inst_it->second.install_dir));
  if (had_update_requested) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&ManifestAssetManagerDelegate::AssetManager::
                           OnUpdateRequestComplete,
                       manager_, inst_it->second.target.public_key_hex,
                       update_client::Error::NONE));
  }
}

void TestManifestAssetManagerComponentState::UpdateManifest(
    std::unique_ptr<ManifestComponentDirectory> manifest_dir) {
  // Technically, the installed manifest shouldn't update until after it's
  // registered. However, we usually call this Update when "shutdown" to
  // simulate starting up with a new manifest after getting the new manifest but
  // not applying it yet.
  manifest_install_completed_ = true;
  if (manifest_dir) {
    manifest_path_ = manifest_dir->path();
    manifest_assets_.push_back(std::move(manifest_dir));
  } else {
    manifest_path_.reset();
  }
  manifest_ready_callbacks_.Notify(manifest_path_);
}

void TestManifestAssetManagerComponentState::UpdateBaseModel(
    const std::string& public_key,
    std::unique_ptr<FakeBaseModelAsset> asset) {
  InstallTarget target{public_key, base::Version(asset->version())};
  installable_components_[target] = {target, asset->path()};
  base_model_assets_.push_back(std::move(asset));
  MaybeCompleteDownload(public_key);
}

void TestManifestAssetManagerComponentState::UpdateModelAdaptation(
    const std::string& public_key,
    std::unique_ptr<FakeAdaptationAsset> asset) {
  InstallTarget target{public_key,
                       base::Version(base::NumberToString(asset->version()))};
  installable_components_[target] = {target, asset->dir()};
  adaptation_assets_.push_back(std::move(asset));
  MaybeCompleteDownload(public_key);
}

void TestManifestAssetManagerComponentState::SimulateRestart() {
  VLOG(2) << "SimulateRestart";
  registrations_.clear();
  manager_.reset();
}

void TestManifestAssetManagerComponentState::ClearInstalledComponents() {
  installed_components_.clear();
}

void TestManifestAssetManagerComponentState::SetInstalled(
    const InstallTarget& target) {
  auto it = installable_components_.find(target);
  if (it != installable_components_.end()) {
    installed_components_[target.public_key_hex] = it->second;
  } else {
    installed_components_[target.public_key_hex] = {target, base::FilePath()};
  }
}

void TestManifestAssetManagerComponentState::Uninstall(
    const std::string& public_key) {
  installed_components_.erase(public_key);
}

void TestManifestAssetManagerComponentState::SimulateExternalUninstall(
    const std::string& public_key) {
  installed_components_.erase(public_key);
  if (!manager_) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &ManifestAssetManagerDelegate::AssetManager::OnAssetUninstalled,
          manager_, public_key, /*files_remaining=*/false));
}

void TestManifestAssetManagerComponentState::SimulateDownloadFailed(
    const std::string& public_key) {
  if (auto it = registrations_.find(public_key); it != registrations_.end()) {
    it->second.has_foreground_update_requested = false;
    it->second.has_background_update_requested = false;
  }
  if (!manager_) {
    return;
  }
  manager_->OnUpdateRequestComplete(public_key,
                                    update_client::Error::UPDATE_CANCELED);
}

void TestManifestAssetManagerComponentState::SetConnectionMetered(
    bool is_metered) {
  if (is_connection_metered_ == is_metered) {
    return;
  }
  is_connection_metered_ = is_metered;
  if (manager_) {
    manager_->OnMeteredConnectionChanged();
  }
  if (!is_connection_metered_) {
    for (const auto& [target, _] : installable_components_) {
      if (!installed_components_.contains(target.public_key_hex)) {
        MaybeCompleteDownload(target.public_key_hex);
      }
    }
  }
}

int TestManifestAssetManagerComponentState::GetRegistrationCount(
    const std::string& public_key) const {
  auto it = registrations_.find(public_key);
  return it == registrations_.end() ? 0 : it->second.registration_count;
}

int TestManifestAssetManagerComponentState::GetUninstallCount(
    const std::string& public_key) const {
  auto it = registrations_.find(public_key);
  return it == registrations_.end() ? 0 : it->second.uninstall_count;
}

bool TestManifestAssetManagerComponentState::IsRegistered(
    const std::string& public_key) const {
  auto it = registrations_.find(public_key);
  return it != registrations_.end();
}

bool TestManifestAssetManagerComponentState::IsRegistered(
    const InstallTarget& target) const {
  auto it = registrations_.find(target.public_key_hex);
  if (it == registrations_.end()) {
    return false;
  }
  return target.version == it->second.target.version;
}

bool TestManifestAssetManagerComponentState::WasUninstallRequested(
    const std::string& public_key) const {
  auto it = registrations_.find(public_key);
  if (it == registrations_.end()) {
    return false;
  }
  return !it->second.target.version;
}

bool TestManifestAssetManagerComponentState::WasOnDemandUpdateRequested(
    const std::string& public_key) const {
  auto it = registrations_.find(public_key);
  return it != registrations_.end() &&
         it->second.has_foreground_update_requested;
}

bool TestManifestAssetManagerComponentState::WasBackgroundUpdateRequested(
    const std::string& public_key) const {
  auto it = registrations_.find(public_key);
  return it != registrations_.end() &&
         it->second.has_background_update_requested;
}

bool TestManifestAssetManagerComponentState::IsInstalled(
    const InstallTarget& target) const {
  auto it = installed_components_.find(target.public_key_hex);
  return it != installed_components_.end() &&
         it->second.target.version == target.version;
}

bool TestManifestAssetManagerComponentState::IsUninstalled(
    const std::string& public_key) const {
  return !installed_components_.contains(public_key);
}

void TestManifestAssetManagerComponentState::SendAssetReady(
    const std::string& public_key,
    const base::Version& version,
    const base::FilePath& install_dir) {
  if (manager_) {
    manager_->OnAssetReady(public_key, version, install_dir);
  }
}

void TestManifestAssetManagerComponentState::SendUpdateEvent(
    const std::string& public_key,
    update_client::ComponentState state,
    update_client::ErrorCategory error_category,
    int error_code) {
  if (manager_) {
    manager_->OnAssetUpdateEvent(public_key, state, error_category, error_code);
  }
}

void TestManifestAssetManagerComponentState::SendUpdateRequestComplete(
    const std::string& public_key,
    update_client::Error error) {
  if (manager_) {
    manager_->OnUpdateRequestComplete(public_key, error);
  }
}

void TestManifestAssetManagerComponentState::UpdateDownloadProgress(
    const std::string& public_key,
    uint64_t downloaded_bytes,
    uint64_t total_bytes) {
  std::string crx_id = GetCrxIdForPublicKey(public_key);
  auto [it, _] = fake_components_.insert_or_assign(
      crx_id, FakeComponent(crx_id, total_bytes));
  auto item = it->second.CreateUpdateItem(
      update_client::ComponentState::kDownloading, downloaded_bytes);
  component_update_service_.SendUpdate(item);
}

}  // namespace optimization_guide
