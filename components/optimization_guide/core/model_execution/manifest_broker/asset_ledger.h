// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_ASSET_LEDGER_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_ASSET_LEDGER_H_

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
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

  // Current state of a component. Mutations are performed exclusively through
  // `AssetLedger` so in-memory invariants and persisted prefs stay in sync.
  class ComponentContext {
   public:
    struct ConfirmedInstall {
      base::FilePath dir;
      base::Version version;
    };

    ComponentContext();
    ~ComponentContext();
    ComponentContext(const ComponentContext&);
    ComponentContext& operator=(const ComponentContext&);

    // Whether there is registered or on-disk state that may require uninstall.
    bool NeedsCleanup() const;
    // Whether `requested_version_` holds a real version string rather than
    // being empty or holding the "uninstalling" cleanup sentinel.
    bool HasValidRequestedVersion() const;

    // Whether `requested_version()` is confirmed ready in memory.
    bool IsReady() const;
    // Whether `target_version` is confirmed ready to serve in memory right now.
    bool IsReadyFor(const std::string& target_version) const;
    // Returns the install directory iff `IsReadyFor(target_version)`.
    std::optional<base::FilePath> GetReadyInstallDir(
        const std::string& target_version) const;

    // Whether `target_version` is currently installed on disk according to this
    // ledger (either confirmed in memory or persisted from a prior session).
    // Returns false during an in-progress upgrade to `target_version` until
    // `target_version` itself becomes ready, and false while uninstalling.
    bool IsInstalledFor(const std::string& target_version) const;

    // Whether an on-disk install directory and version have been confirmed in
    // this session (may be an older version while upgrading).
    bool HasConfirmedInstall() const { return confirmed_install_.has_value(); }

    const std::string& asset_id() const { return asset_id_; }
    OnDeviceBaseModel base_model() const { return base_model_; }
    const std::string& requested_version() const { return requested_version_; }
    const std::optional<std::string>& installed_version() const {
      return installed_version_;
    }
    ModelInstallState install_state() const { return install_state_; }
    bool is_registered() const {
      return registration_state_ == RegistrationState::kRegistered;
    }
    bool is_registering() const {
      return registration_state_ == RegistrationState::kRegistering;
    }
    bool is_uninstalling() const {
      return registration_state_ == RegistrationState::kUninstalling;
    }
    bool is_downloading_on_demand() const { return is_downloading_on_demand_; }
    const std::optional<ConfirmedInstall>& confirmed_install() const {
      return confirmed_install_;
    }
    const DownloadRetryBackoff& retry_backoff() const { return retry_backoff_; }

    mojom::BrokerAssetState ToBrokerAssetState() const;
    mojom::BrokerAssetInfoPtr ToBrokerAssetInfo(
        const proto::OnDemandComponent* target) const;

   private:
    friend class AssetLedger;

    // Prefs deserialization and serialization.
    static ComponentContext FromValue(const base::DictValue& value);
    base::DictValue ToValue() const;

    void CheckInvariants() const;

    void SetAssetId(const std::string& asset_id);
    void SetBaseModel(OnDeviceBaseModel base_model);
    bool MarkRegistrationModeLogged(int mode);

    // Lifecycle transitions invoked by `AssetLedger` (see `AssetLedger`
    // methods for contracts).
    void SetRegistering(const std::string& target_version);
    // Returns whether persisted `installed_version_` was cleared.
    bool SetRegistered();
    void SetOnDemandDownloading();
    bool OnDownloadIncomplete(bool is_connection_metered);
    // Returns `{previous_install_state, persisted_changed}`.
    std::pair<ModelInstallState, bool> OnAssetReady(
        const base::FilePath& install_dir,
        const base::Version& version);
    void SetUninstalling(Manifest::UninstallReason reason);
    bool SetUninstallComplete();
    void SetOrphaned(const std::optional<base::Version>& version);

    enum class RegistrationState {
      kNotRegistered,
      kRegistering,
      kRegistered,
      kUninstalling,
    };

    // Persistent state (saved to prefs)
    std::string asset_id_;  // Associated asset ID from manifest.
    OnDeviceBaseModel base_model_ = OnDeviceBaseModel::kUnknown;
    std::string requested_version_;
    std::optional<std::string> installed_version_;
    ModelInstallState install_state_ = ModelInstallState::kNeverInstalled;
    // Whether an in-flight/interrupted uninstall should transition
    // `kInstalled` to `kUninstalledObsolete` rather than `kUninstalled`.
    bool pending_uninstall_obsolete_ = false;

    // Transient state (in memory)
    RegistrationState registration_state_ = RegistrationState::kNotRegistered;
    bool is_downloading_on_demand_ = false;
    std::optional<ConfirmedInstall> confirmed_install_;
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

  const ComponentContext* GetContext(const std::string& public_key) const;

  // Ensures the ledger tracks all on-demand components in `manifest` and
  // persists updated asset IDs and base models for contexts with existing
  // install/cleanup state.
  void TrackAssets(const Manifest& manifest);

  // Component lifecycle transitions. Persisted fields are flushed to prefs
  // automatically when modified. Except for `SetOrphaned()` (which creates an
  // entry if absent), all per-key mutators `CHECK` that `public_key` is already
  // tracked in the ledger.

  // Marks registration in flight for `target_version`, clearing any confirmed
  // in-memory install and transient download/retry state.
  void SetRegistering(const std::string& public_key,
                      const std::string& target_version);

  // Completes an in-flight registration. Clears any stale persisted
  // `installed_version()` if `OnAssetReady()` did not confirm an on-disk
  // install during registration.
  void SetRegistered(const std::string& public_key);

  // Marks a foreground on-demand download as active for a registered,
  // non-ready component.
  void SetOnDemandDownloading(const std::string& public_key);

  // Records any valid confirmed on-disk install and marks `install_state()` as
  // `kInstalled`, even if `version` does not match `requested_version()` (which
  // can make `IsReady()` false). Clears foreground download state and retry
  // backoff when `version` matches `requested_version()`. Returns the previous
  // `ModelInstallState`.
  ModelInstallState OnAssetReady(const std::string& public_key,
                                 const base::FilePath& install_dir,
                                 const base::Version& version);

  // Marks an uninstall in flight and persists the uninstalling sentinel and
  // obsolete disposition for `reason` (preserving any persisted obsolete
  // disposition when resuming an interrupted uninstall).
  void SetUninstalling(const std::string& public_key,
                       Manifest::UninstallReason reason);

  // Resets the context after the component was uninstalled (or unregistered by
  // the component updater); an in-flight registration is left to complete.
  // Returns whether `install_state()` transitioned out of `kInstalled`.
  bool SetUninstallComplete(const std::string& public_key);

  // Records an untracked on-disk component discovered during orphan scanning,
  // creating a ledger entry if `public_key` is absent. Marks the entry as
  // installed when `version` is present, or for cleanup only when absent.
  void SetOrphaned(const std::string& public_key,
                   const std::optional<base::Version>& version);

  // Marks `mode` (a `ManifestAssetManager::RegistrationMode` value) as logged
  // for the current registration of `public_key`. Returns true if it had not
  // been logged since the last `SetRegistering()`.
  bool MarkRegistrationModeLogged(const std::string& public_key, int mode);

  // Clears any pending foreground download retry backoff for `public_key`.
  void ResetRetryBackoff(const std::string& public_key);

  // Clears foreground download state and updates retry backoff after an
  // incomplete on-demand download. Returns true if the download was interrupted
  // by a temporary metered transition and the caller should retry immediately.
  bool OnDownloadIncomplete(const std::string& public_key,
                            bool is_connection_metered);

  // Resets retry backoff across tracked contexts on meteredness changes and
  // marks any active foreground downloads as interrupted.
  void OnMeteredConnectionChanged();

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
  static bool AnyLedgerEntry(
      const PrefService& local_state,
      base::FunctionRef<bool(const ComponentContext&)> predicate);

  ComponentContext& GetMutableContextChecked(const std::string& public_key);
  ComponentContext& GetOrCreateContext(const std::string& public_key);
  void SaveContexts(const std::vector<std::string>& public_keys);

  raw_ref<PrefService> local_state_;
  base::flat_map<std::string, ComponentContext> component_contexts_;
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_ASSET_LEDGER_H_
