// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_ASSET_LEDGER_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_ASSET_LEDGER_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_solution_factory.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_model_names.h"
#include "components/optimization_guide/proto/manifest.pb.h"
#include "components/optimization_guide/public/mojom/model_broker_debug.mojom-forward.h"

class PrefService;

namespace optimization_guide {

// Initial and maximum per-component retry backoff delays after a failed
// foreground download attempt.
inline constexpr base::TimeDelta kInitialDownloadRetryDelay = base::Minutes(5);
inline constexpr base::TimeDelta kMaxDownloadRetryDelay = base::Hours(6);

// Persists component contexts and base model installation history in prefs.
class AssetLedger {
 public:
  using ModelInstallState = OnDeviceModelControl::ModelInstallState;

  enum class ComponentState {
    // Asset is not registered with the component updater.
    kNotRegistered,
    // ManifestAssetManagerDelegate::RegisterOnDemandComponent called, waiting
    // for callback.
    kRegistering,
    // Component registered, sitting idle.
    kRegistered,
    // ManifestAssetManagerDelegate::RequestUpdate called, actively downloading.
    kOnDemandDownloading,
    // Component is fully downloaded and verified.
    kReady,
    // ManifestAssetManagerDelegate::Uninstall called, waiting for completion.
    kUninstalling,
  };

  // Tracks per-component exponential backoff (`kInitialDownloadRetryDelay` up
  // to `kMaxDownloadRetryDelay`) after failed foreground downloads, while
  // ensuring downloads interrupted by a metered connection change do not arm
  // failure backoff.
  class DownloadRetryBackoff {
   public:
    DownloadRetryBackoff() = default;

    // Whether the component is currently within a retry backoff window.
    bool IsActive() const;
    base::TimeTicks next_retry_time() const { return next_retry_time_; }

    void OnDownloadStarted();
    void OnMeteredConnectionChanged(bool is_downloading);

    // Updates backoff state after an incomplete foreground download finishes.
    // Returns true if the download was interrupted by a temporary metered
    // transition and should be retried immediately now that the connection is
    // unmetered again.
    bool OnDownloadIncomplete(bool is_connection_metered);

    // Clears any pending retry backoff and resets the retry delay to
    // `kInitialDownloadRetryDelay`.
    void Reset();

   private:
    base::TimeTicks next_retry_time_;
    base::TimeDelta current_retry_delay_ = kInitialDownloadRetryDelay;
    bool interrupted_by_metered_change_ = false;
  };

  // Current state of a component.
  struct ComponentContext {
    ComponentContext();
    ~ComponentContext();
    ComponentContext(const ComponentContext&);
    ComponentContext& operator=(const ComponentContext&);

    // Prefs deserialization
    static ComponentContext FromValue(const base::DictValue& value);
    base::DictValue ToValue() const;

    // Whether there is data on disk to uninstall.
    bool NeedsCleanup() const;
    // Whether `requested_version_` holds a real version string rather than
    // being empty or holding the "uninstalling" cleanup sentinel.
    bool HasValidRequestedVersion() const;
    // Whether the component is in a settled state where the factory should be
    // notified of its current `AssetState`.
    bool ShouldNotifyFactory() const;
    // Returns an AssetState for whether we have the target_version.
    ManifestSolutionFactory::AssetState AsAssetState(
        const std::string& target_version) const;
    bool IsReadyFor(const std::string& target_version) const {
      return AsAssetState(target_version).has_value();
    }
    bool has_installed_version() const {
      return install_dir_.has_value() && version_.has_value();
    }

    std::string asset_id() const { return asset_id_; }
    OnDeviceBaseModel base_model() const { return base_model_; }
    std::string requested_version() const { return requested_version_; }
    ModelInstallState install_state() const { return install_state_; }
    ComponentState state() const { return state_; }
    std::optional<base::FilePath> install_dir() const { return install_dir_; }
    const DownloadRetryBackoff& retry_backoff() const { return retry_backoff_; }
    DownloadRetryBackoff& retry_backoff() { return retry_backoff_; }
    // Marks `mode` (a `ManifestAssetManager::RegistrationMode` value) as
    // logged for the current registration. Returns true if it had not been
    // logged since the last `SetRegistering()`.
    bool MarkRegistrationModeLogged(int mode);

    mojom::BrokerAssetState ToBrokerAssetState() const;
    mojom::BrokerAssetInfoPtr ToBrokerAssetInfo(
        const proto::OnDemandComponent* target) const;

    // Sets the ID and base model enum used in the current manifest for this
    // asset.
    void SetAssetId(const std::string& asset_id);
    void SetBaseModel(OnDeviceBaseModel base_model);

    // ComponentState transitions methods:
    // Resets the context after the component was uninstalled (or unregistered
    // by the component updater). A registration in flight is left to complete.
    // Returns whether `install_state_` transitioned out of `kInstalled`.
    bool SetUninstallComplete();
    void SetRegistering(const std::string& target_version);
    void SetRegistered();
    void SetOnDemandDownloading();
    void SetReadySoon();
    ModelInstallState SetReady(const base::FilePath& install_dir,
                               const base::Version& version);
    void SetUninstalling(Manifest::UninstallReason reason);
    void SetOrphaned(const std::optional<base::Version>& version);

   private:
    // Persistent state (saved to prefs)
    std::string asset_id_;  // Associated asset ID from manifest.
    OnDeviceBaseModel base_model_ = OnDeviceBaseModel::kUnknown;
    std::string requested_version_;
    ModelInstallState install_state_ = ModelInstallState::kNeverInstalled;
    // Whether an in-progress or interrupted uninstall (when
    // `requested_version_ == "uninstalling"`) should transition
    // `install_state_` to `kUninstalledObsolete` upon completion.
    bool pending_uninstall_obsolete_ = false;

    // Transient state (in memory)
    ComponentState state_ = ComponentState::kNotRegistered;
    std::optional<base::FilePath> install_dir_;
    std::optional<base::Version> version_;
    // Bitmask of `ManifestAssetManager::RegistrationMode` values logged since
    // the last `SetRegistering()` to prevent duplicate histogram emissions
    // across retries or `UpdateRegistrations()` passes.
    uint8_t logged_registration_modes_ = 0;
    DownloadRetryBackoff retry_backoff_;
  };

  explicit AssetLedger(PrefService& local_state);
  ~AssetLedger();

  AssetLedger(const AssetLedger&) = delete;
  AssetLedger& operator=(const AssetLedger&) = delete;

  // Loads all persistent contexts from prefs, used in initialization.
  void Load();

  const base::flat_map<std::string, ComponentContext>& contexts() const {
    return component_contexts_;
  }

  base::flat_map<std::string, ComponentContext>& GetMutableContexts() {
    return component_contexts_;
  }

  const ComponentContext* GetContext(const std::string& public_key) const;
  ComponentContext* GetContext(const std::string& public_key);
  ComponentContext* GetOrCreateContext(const std::string& public_key);

  // Flush the contexts for the given public keys to prefs.
  void SaveContexts(const std::vector<std::string>& public_keys);

  // Ensures the ledger tracks all on-demand components in `manifest` and
  // persists updated asset IDs and base models for contexts with existing
  // install/cleanup state.
  void TrackAssets(const Manifest& manifest);

  static ModelInstallState GetModelInstallState(const PrefService& local_state,
                                                OnDeviceBaseModel model);

  // Returns whether any asset in `kManifestAssetLedger` is currently installed
  // and not in the process of uninstalling. Ignores legacy download timestamps,
  // which are never cleared after uninstall.
  static bool HasAnyInstalledModel(const PrefService& local_state);

  // Returns whether the client currently has or previously had an on-device
  // model installed (via either `kManifestAssetLedger` or the legacy
  // `kLastTimeEligibleForOnDeviceModelDownload` pref). Retaining previously
  // uninstalled entries keeps opted-out clients in install-exposed metric
  // slices after disabling the setting triggers uninstall.
  static bool HasEverInstalledModel(const PrefService& local_state);

 private:
  ComponentContext* GetContextImpl(const std::string& public_key,
                                   bool create_if_missing);

  raw_ref<PrefService> local_state_;
  base::flat_map<std::string, ComponentContext> component_contexts_;
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_ASSET_LEDGER_H_
