// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_TEST_TEST_MANIFEST_ASSET_MANAGER_COMPONENT_STATE_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_TEST_TEST_MANIFEST_ASSET_MANAGER_COMPONENT_STATE_H_

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/byte_size.h"
#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/test/run_until.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_asset_manager_delegate.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/test/manifest_component_directory.h"
#include "components/optimization_guide/core/model_execution/test/fake_component_update_service.h"
#include "components/optimization_guide/core/model_execution/test/fake_model_assets.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace optimization_guide {

// Test stand-in for tracking what the ManifestAssetManager requests from the
// component updater via its Delegate.
class TestManifestAssetManagerComponentState final {
 public:
  // What the broker can request to be installed.
  struct InstallTarget {
    InstallTarget();
    InstallTarget(const std::string& public_key_hex,
                  std::optional<base::Version> version);
    ~InstallTarget();
    InstallTarget(const InstallTarget&);
    InstallTarget& operator=(const InstallTarget&);

    std::string public_key_hex;
    std::optional<base::Version> version;

    bool operator==(const InstallTarget& other) const {
      return public_key_hex == other.public_key_hex && version == other.version;
    }

    template <typename H>
    friend H AbslHashValue(H h, const InstallTarget& target) {
      return H::combine(std::move(h), target.public_key_hex,
                        target.version ? target.version->components()
                                       : std::vector<uint32_t>());
    }
  };

  // A component that we can simulate being installed.
  struct InstallableComponent {
    InstallableComponent();
    InstallableComponent(const InstallTarget& target,
                         const base::FilePath& install_dir);
    ~InstallableComponent();
    InstallableComponent(const InstallableComponent&);
    InstallableComponent& operator=(const InstallableComponent&);

    InstallTarget target;
    base::FilePath install_dir;
  };

  enum class DownloadScenario {
    kHealthy,    // All downloads will complete successfully.
    kThrottled,  // Only foreground downloads will complete.
    kOffline,    // No downloads will complete.
  };

  // Simulated Component Updater state for a single component.
  struct Registration {
    Registration();
    ~Registration();
    Registration(const Registration&);
    Registration& operator=(const Registration&);

    // The last target that was registered.
    InstallTarget target;
    // Whether the manager is expecting OnInstallerRegistered to be called.
    bool pending_registration = false;
    // Whether the manager is expecting OnAssetUninstalled to be called.
    bool pending_uninstall = false;
    // Whether a foreground OnDemandUpdate has been requested for this
    // registration.
    bool has_foreground_update_requested = false;
    // Whether a background OnDemandUpdate has been requested for this
    // registration.
    bool has_background_update_requested = false;
    // Number of times RegisterOnDemandComponent was called for this key.
    int registration_count = 0;
    // Number of times `Uninstall()` was called for this key.
    int uninstall_count = 0;
  };

  TestManifestAssetManagerComponentState();
  ~TestManifestAssetManagerComponentState();

  // Constructs the delegate for the ManifestBrokerState to use.
  std::unique_ptr<ManifestAssetManagerDelegate> CreateDelegate();

  /////////////////////////////
  // Behavior configuration  //
  /////////////////////////////

  void SetFreeDiskSpace(std::optional<base::ByteSize> free_space_bytes) {
    free_disk_space_ = free_space_bytes;
  }

  void SetStagingFreeDiskSpace(base::ByteSize staging_free_space_bytes) {
    staging_free_disk_space_ = staging_free_space_bytes;
  }

  const std::vector<bool>& disk_space_priority_changes() const {
    return disk_space_priority_changes_;
  }
  void ClearDiskSpacePriorityChanges() { disk_space_priority_changes_.clear(); }

  void SetDeferDiskSpaceCallbacks(bool defer) {
    defer_disk_space_callbacks_ = defer;
  }
  size_t pending_disk_space_checks() const {
    return pending_disk_space_callbacks_.size();
  }
  void RunPendingDiskSpaceCallbacks();

  int free_disk_space_call_count() const { return free_disk_space_call_count_; }

  // Invokes `callback` immediately after the next `GetFreeDiskSpace()` result
  // is delivered to its caller.
  void SetOnFreeDiskSpaceDelivered(base::OnceClosure callback) {
    on_free_disk_space_delivered_ = std::move(callback);
  }

  // If true, OnInstallerRegistered and OnAssetUninstalled will be deferred
  // instead of called immediately on registration/uninstallation.
  void SetDeferRegistrationCallbacks(bool defer) {
    defer_registration_callbacks_ = defer;
  }

  // Sets whether simulated uninstalls report leftover files.
  void set_uninstall_leaves_files(bool leaves_files) {
    uninstall_leaves_files_ = leaves_files;
  }
  // Runs deferred callbacks for the given public key.
  void RunPendingRegistrations(const std::string& public_key);
  void RunPendingRegistrations(Registration& registration);
  // Runs deferred callbacks for all registrations.
  void RunPendingRegistrations();

  // Indicates how downloads should behave.
  void SetDownloadScenario(DownloadScenario scenario);

  // If set, `RequestUpdate()` immediately posts `OnUpdateRequestComplete` with
  // `error` instead of completing the download.
  void SetOnDemandUpdateError(std::optional<update_client::Error> error) {
    on_demand_update_error_ = error;
  }

  // Methods for making components installable.
  // These will also cause installations to complete based on the download
  // scenario and active registrations.
  // Pass `nullptr` to clear any manifest and report it missing.
  void UpdateManifest(std::unique_ptr<ManifestComponentDirectory> manifest_dir);
  void UpdateBaseModel(const std::string& public_key,
                       std::unique_ptr<FakeBaseModelAsset> asset);
  void UpdateModelAdaptation(const std::string& public_key,
                             std::unique_ptr<FakeAdaptationAsset> asset);

  // Simulate restart behavior.
  // This will clear all registrations, but not installed components.
  void SimulateRestart();

  // Clears all installed components.
  void ClearInstalledComponents();
  void SetInstalled(const InstallTarget& target);
  void Uninstall(const std::string& public_key);
  // Simulates the component being uninstalled by something other than the
  // manager (e.g. the component updater unregistering it): removes the
  // installed component and notifies the manager.
  void SimulateExternalUninstall(const std::string& public_key);
  // Simulates an on-demand download failing or being cancelled (e.g. due to a
  // metered network policy block or mid-download network switch).
  void SimulateDownloadFailed(const std::string& public_key);
  // Simulates switching between a metered and unmetered network connection.
  void SetConnectionMetered(bool is_metered);
  // Returns how many times RegisterOnDemandComponent was called for
  // `public_key`.
  int GetRegistrationCount(const std::string& public_key) const;
  // Returns how many times `Uninstall()` was called for `public_key`.
  int GetUninstallCount(const std::string& public_key) const;

  //////////////////////
  // Test assertions  //
  //////////////////////

  // Whether the component is registered with any target version.
  bool IsRegistered(const std::string& public_key) const;
  // Whether the component is registered with the given target version.
  bool IsRegistered(const InstallTarget& target) const;
  bool WasUninstallRequested(const std::string& public_key) const;
  bool WasOnDemandUpdateRequested(const std::string& public_key) const;
  bool WasBackgroundUpdateRequested(const std::string& public_key) const;

  bool WaitForRegistration(const InstallTarget& target) const {
    VLOG(1) << "WaitForRegistration PK:" << target.public_key_hex
            << " V:" << target.version->GetString();
    return base::test::RunUntil([&] { return IsRegistered(target); });
  }

  bool WaitForUninstall(const std::string& public_key) const {
    VLOG(1) << "WaitForUninstall PK:" << public_key;
    return base::test::RunUntil(
        [&]() { return WasUninstallRequested(public_key); });
  }

  bool IsInstalled(const InstallTarget& target) const;
  bool IsUninstalled(const std::string& public_key) const;

  // Provides access to the fake component update service for future
  // update simulation and progress tracking.
  component_updater::ComponentUpdateService& component_update_service() {
    return component_update_service_;
  }

  void SendAssetReady(const std::string& public_key,
                      const base::Version& version,
                      const base::FilePath& install_dir);

  void SendUpdateEvent(const std::string& public_key,
                       update_client::ComponentState state,
                       update_client::ErrorCategory error_category =
                           update_client::ErrorCategory::kNone,
                       int error_code = 0);

  void SendUpdateRequestComplete(const std::string& public_key,
                                 update_client::Error error);

  bool WaitForDownloadObserver() const {
    return base::test::RunUntil(
        [&]() { return component_update_service_.HasObserver(); });
  }

  void UpdateDownloadProgress(const std::string& public_key,
                              uint64_t downloaded_bytes,
                              uint64_t total_bytes);

 private:
  class DelegateImpl;

  void MaybeCompleteDownload(const std::string& public_key);
  void SetComponentInstalled(const std::string& public_key, bool installed);

  // The simulated network behavior.
  DownloadScenario download_scenario_ = DownloadScenario::kHealthy;
  std::optional<update_client::Error> on_demand_update_error_;
  // The contents we are pretending that server has available for download.
  absl::flat_hash_map<InstallTarget, InstallableComponent>
      installable_components_;

  // The amount of free disk space we are pretending is available (`std::nullopt`
  // simulates a disk-space query failure).
  std::optional<base::ByteSize> free_disk_space_ = base::GiB(30);
  // The amount of staging free disk space we are pretending is available.
  base::ByteSize staging_free_disk_space_ = base::GiB(30);
  // Effective disk-check priority changes, in order.
  std::vector<bool> disk_space_priority_changes_;
  bool defer_disk_space_callbacks_ = false;
  std::vector<base::OnceCallback<void(std::optional<base::ByteSize>)>>
      pending_disk_space_callbacks_;
  int free_disk_space_call_count_ = 0;
  base::OnceClosure on_free_disk_space_delivered_;
  // The directories that we are pretending that the component updater has
  // installed, keyed by public key.
  absl::flat_hash_map<std::string, InstallableComponent> installed_components_;
  // The path for the installed manifest.
  std::optional<base::FilePath> manifest_path_;
  // True once `UpdateManifest()` runs, so new subscribers get the latest state.
  bool manifest_install_completed_ = false;

  // Whether to defer calling OnInstallerRegistered/OnAssetUninstalled.
  bool defer_registration_callbacks_ = false;
  // Whether simulated uninstalls report that leftover files remain on disk.
  bool uninstall_leaves_files_ = false;
  // Whether the simulated network connection is metered.
  bool is_connection_metered_ = false;
  // The simulated state of CUS registrations for on-demand components.
  absl::flat_hash_map<std::string, Registration> registrations_;
  // The manager registered with the delegate via `SetAssetManager()`.
  base::WeakPtr<ManifestAssetManagerDelegate::AssetManager> manager_;

  // All registrations for the Manifest component.
  base::RepeatingCallbackList<void(std::optional<base::FilePath>)>
      manifest_ready_callbacks_;

  // Owned assets for simulations.
  std::vector<std::unique_ptr<ManifestComponentDirectory>> manifest_assets_;
  std::vector<std::unique_ptr<FakeBaseModelAsset>> base_model_assets_;
  std::vector<std::unique_ptr<FakeAdaptationAsset>> adaptation_assets_;

  absl::flat_hash_map<std::string, FakeComponent> fake_components_;
  testing::NiceMock<FakeComponentUpdateService> component_update_service_;
  base::WeakPtrFactory<TestManifestAssetManagerComponentState>
      weak_ptr_factory_{this};
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_TEST_TEST_MANIFEST_ASSET_MANAGER_COMPONENT_STATE_H_
