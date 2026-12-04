// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_ASSET_LEDGER_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_ASSET_LEDGER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/memory/raw_ref.h"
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
    bool passive_registration_logged() const {
      return passive_registration_logged_;
    }
    void set_passive_registration_logged() {
      passive_registration_logged_ = true;
    }

    mojom::BrokerAssetState ToBrokerAssetState() const;
    mojom::BrokerAssetInfoPtr ToBrokerAssetInfo(
        const proto::OnDemandComponent* target) const;

    // Sets the ID and base model enum used in the current manifest for this
    // asset.
    void SetAssetId(const std::string& asset_id);
    void SetBaseModel(OnDeviceBaseModel base_model);

    // ComponentState transitions methods:
    // Resets the context after the component was uninstalled (or unregistered by
    // the component updater). A registration in flight is left to complete.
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

    // Transient state (in memory)
    ComponentState state_ = ComponentState::kNotRegistered;
    std::optional<base::FilePath> install_dir_;
    std::optional<base::Version> version_;
    Manifest::UninstallReason uninstall_reason_ =
        Manifest::UninstallReason::kUnknown;
    // Components registered passively stay `kRegistered` and this flag is
    // needed to prevent repeated logs of their registration mode.
    bool passive_registration_logged_ = false;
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

  static ModelInstallState GetModelInstallState(const PrefService& local_state,
                                                OnDeviceBaseModel model);

 private:
  ComponentContext* GetContextImpl(const std::string& public_key,
                                   bool create_if_missing);

  raw_ref<PrefService> local_state_;
  base::flat_map<std::string, ComponentContext> component_contexts_;
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_ASSET_LEDGER_H_
