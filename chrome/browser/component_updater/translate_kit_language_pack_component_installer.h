// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_COMPONENT_UPDATER_TRANSLATE_KIT_LANGUAGE_PACK_COMPONENT_INSTALLER_H_
#define CHROME_BROWSER_COMPONENT_UPDATER_TRANSLATE_KIT_LANGUAGE_PACK_COMPONENT_INSTALLER_H_

// Installer policy and component manager for TranslateKit language packs.

#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback_forward.h"
#include "base/functional/function_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/task_traits.h"
#include "base/values.h"
#include "components/component_updater/component_installer.h"
#include "components/prefs/pref_service.h"
#include "components/update_client/update_client.h"

namespace base {
class FilePath;
class SequencedTaskRunner;
}  // namespace base

namespace on_device_translation {
enum class LanguagePackKey;
struct LanguagePackComponentConfig;
}  // namespace on_device_translation

namespace component_updater {

class TranslateKitLanguagePackComponentManager;

// The installer policy for the TranslateKit language package component.
class TranslateKitLanguagePackComponentInstallerPolicy
    : public ComponentInstallerPolicy {
 public:
  TranslateKitLanguagePackComponentInstallerPolicy(
      PrefService* pref_service,
      on_device_translation::LanguagePackKey language_pack_key,
      base::RepeatingClosure on_ready_callback);
  ~TranslateKitLanguagePackComponentInstallerPolicy() override;

  // Not Copyable.
  TranslateKitLanguagePackComponentInstallerPolicy(
      const TranslateKitLanguagePackComponentInstallerPolicy&) = delete;
  TranslateKitLanguagePackComponentInstallerPolicy& operator=(
      const TranslateKitLanguagePackComponentInstallerPolicy&) = delete;

  // `ComponentInstallerPolicy` overrides:
  bool VerifyInstallation(const base::DictValue& manifest,
                          const base::FilePath& install_dir) const override;
  bool SupportsGroupPolicyEnabledComponentUpdates() const override;
  bool RequiresNetworkEncryption() const override;
  bool AllowCachedCopies() const override;
  bool AllowUpdatesOnMeteredConnections() const override;
  update_client::CrxInstaller::Result OnCustomInstall(
      const base::DictValue& manifest,
      const base::FilePath& install_dir) override;
  void OnCustomUninstall() override;
  void ComponentReady(const base::Version& version,
                      const base::FilePath& install_dir,
                      base::DictValue manifest) override;
  base::FilePath GetRelativeInstallDir() const override;
  void GetHash(std::vector<uint8_t>* hash) const override;
  std::string GetName() const override;
  update_client::InstallerAttributes GetInstallerAttributes() const override;

  // Requests to update a given language pack component. `callback` runs with
  // the result of the update request.
  static void UpdateComponentOnDemand(
      component_updater::ComponentUpdateService* cus,
      on_device_translation::LanguagePackKey language_pack_key,
      base::OnceCallback<void(update_client::Error)> callback);

 private:
  friend class TranslateKitLanguagePackComponentManager;

  // Returns true if this policy's language pack is still marked registered in
  // Local State and, when tracked by a manager, its registration token is still
  // active.
  bool IsActiveAndRegistered() const;
  // Posts `OnUninstallComplete()` once to `manager_task_runner_` when tracked
  // by a manager.
  void NotifyUninstalled();
  const on_device_translation::LanguagePackComponentConfig& GetConfig() const;

  const on_device_translation::LanguagePackKey language_pack_key_;
  raw_ptr<PrefService> pref_service_;
  base::RepeatingClosure on_ready_callback_;
  // Non-zero when tracked by `TranslateKitLanguagePackComponentManager`. When
  // 0, `manager_` and `manager_task_runner_` are null, `NotifyUninstalled()` is
  // a no-op, and `IsActiveAndRegistered()` skips the manager check.
  uint64_t registration_token_ = 0;
  base::WeakPtr<TranslateKitLanguagePackComponentManager> manager_;
  scoped_refptr<base::SequencedTaskRunner> manager_task_runner_;
  bool uninstall_notified_ = false;
};

// `ComponentInstaller` scans and deletes on a private task runner, and
// `ComponentUpdateService` drops the entry before deletion finishes or defers
// deletion until an update ends, so this manager serializes transitions for
// each pack. Each pack moves independently between idle, registering (in-flight
// disk scan), and uninstalling (waiting for `OnCustomUninstall()` or policy
// teardown); concurrent requests for that pack queue until the active
// transition finishes.
//
// Owned by `OnDeviceTranslationInstallerImpl`, which is shut down in
// `GlobalFeatures::PostDestroyThreads()` before Local State and
// `ComponentUpdateService` are destroyed.
class TranslateKitLanguagePackComponentManager {
 public:
  enum class RegistrationResult {
    // This call completed component registration with `ComponentUpdateService`.
    kRegistered,
    // The component was already registered with `ComponentUpdateService`.
    kAlreadyRegistered,
    // Registration was cancelled by `Uninstall()` or failed in
    // `ComponentUpdateService::RegisterComponent()`.
    kCancelled,
  };
  using RegisteredCallback = base::OnceCallback<void(RegistrationResult)>;

  TranslateKitLanguagePackComponentManager();
  ~TranslateKitLanguagePackComponentManager();
  TranslateKitLanguagePackComponentManager(
      const TranslateKitLanguagePackComponentManager&) = delete;
  TranslateKitLanguagePackComponentManager& operator=(
      const TranslateKitLanguagePackComponentManager&) = delete;

  // Stops accepting new registration or uninstall calls, drops pending
  // registration state and callbacks, and prevents further manager calls to
  // `ComponentUpdateService`.
  void Shutdown();

  // Returns true while `key` is uninstalling or has an uninstall queued behind
  // an in-flight registration.
  bool IsUninstalling(on_device_translation::LanguagePackKey key) const;

  // Registers the component for `key` with `cus`. Both `cus` and `pref_service`
  // must be non-null; `cus` must remain valid until `Shutdown()`, and
  // `pref_service` is retained by the registered installer policy and must
  // outlive the registered component. Runs `registered_callback` with the
  // result, or drops it if `Shutdown()` or browser shutdown occurs first.
  // `Register()` will not invoke `registered_callback` synchronously, and
  // `on_ready_callback` is not invoked if the result is not `kRegistered`.
  void Register(ComponentUpdateService* cus,
                PrefService* pref_service,
                on_device_translation::LanguagePackKey key,
                RegisteredCallback registered_callback,
                base::RepeatingClosure on_ready_callback);

  // Registers previously requested language packs with `cus` so installed packs
  // receive updates. When `resume_unfinished_downloads` is false, any pack
  // whose registration flag is set without an installed path has its flag
  // cleared instead of resuming a download at startup. Both `cus` and
  // `pref_service` must be non-null; `cus` must remain valid until `Shutdown()`
  // and `pref_service` must outlive registered components.
  void RegisterComponentsForUpdate(ComponentUpdateService* cus,
                                   PrefService* pref_service,
                                   bool resume_unfinished_downloads);

  // Registers language packs configured by
  // `kAutoDownloadTranslateLanguagePacks`. Both `cus` and `pref_service` must
  // be non-null; `cus` must remain valid until `Shutdown()` and `pref_service`
  // must outlive registered components.
  void RegisterComponentsForAutoDownload(ComponentUpdateService* cus,
                                         PrefService* pref_service);

  // Clears `key`'s Local State prefs, cancels any in-flight update, and
  // uninstalls its component. When `key` is not registered with `cus` (or `cus`
  // is null), deletes the pack directory directly via a temporary
  // `ComponentInstaller` at `BEST_EFFORT` priority. No-op after `Shutdown()` or
  // during browser shutdown. `pref_service` must be non-null; neither pointer
  // is retained past the call.
  void Uninstall(ComponentUpdateService* cus,
                 PrefService* pref_service,
                 on_device_translation::LanguagePackKey key);

 private:
  friend class TranslateKitLanguagePackComponentInstallerPolicy;
  struct PackState;

  PackState& GetOrCreatePackState(on_device_translation::LanguagePackKey key);
  // Creates a `ComponentInstaller` for `key` tracked under non-zero `token`.
  // `pref_service` may be null for direct uninstalls that never invoke
  // `ComponentReady()`; otherwise it must outlive the registered component.
  scoped_refptr<ComponentInstaller> MakeInstaller(
      PrefService* pref_service,
      on_device_translation::LanguagePackKey key,
      uint64_t token,
      base::RepeatingClosure on_ready_callback,
      base::TaskPriority task_priority = base::TaskPriority::USER_VISIBLE);
  // Returns true if `token` matches the current non-cancelled registration for
  // `key`.
  bool IsRegistrationActive(on_device_translation::LanguagePackKey key,
                            uint64_t token) const;
  // Consumes `state.pending_registration` and replaces `state` to start an
  // asynchronous `ComponentInstaller::Register()` for `key`.
  void StartRegistration(on_device_translation::LanguagePackKey key,
                         PackState& state);
  // Finalizes the in-flight registration for `key` matching `token`, running
  // deferred uninstalls or callbacks and draining any queued registration.
  void OnRegistrationComplete(on_device_translation::LanguagePackKey key,
                              uint64_t token);
  // Uninstalls `key` if startup registration finished without
  // `ComponentReady()` running and `expected_path` is still recorded in
  // `pref_service`.
  void OnUpdateRegistrationComplete(
      ComponentUpdateService* cus,
      PrefService* pref_service,
      on_device_translation::LanguagePackKey key,
      base::FilePath expected_path,
      scoped_refptr<base::RefCountedData<bool>> ready_called,
      RegistrationResult result);
  // Transitions `key` into the uninstalling state (or queues uninstall behind
  // an in-flight registration), cancels/unregisters the component, and returns
  // any cancelled registration callbacks in FIFO order. `cus` may be null and
  // is not retained past this call.
  std::vector<RegisteredCallback> BeginUninstall(
      ComponentUpdateService* cus,
      on_device_translation::LanguagePackKey key);
  // Transitions `key` into `kUninstalling` and deletes its pack directory
  // directly via a temporary `ComponentInstaller` at `BEST_EFFORT` priority.
  void StartDirectUninstall(on_device_translation::LanguagePackKey key);
  // Finalizes `kUninstalling` for `key` matching `token` and drains any queued
  // registration, or clears stale registration state when called while idle.
  void OnUninstallComplete(on_device_translation::LanguagePackKey key,
                           uint64_t token);
  // Runs `callbacks` with `result`, downgrading remaining callbacks to
  // `kCancelled` if `is_result_valid` returns false after an earlier callback.
  // Returns false if `this` or the browser is already shutting down, or if a
  // callback destroys `this` or starts shutdown.
  bool RunCallbacks(std::vector<RegisteredCallback> callbacks,
                    RegistrationResult result,
                    base::FunctionRef<bool()> is_result_valid);
  // Starts or resolves any queued `PendingRegistration` for `key` once idle.
  void FlushPendingRegistration(on_device_translation::LanguagePackKey key);

  SEQUENCE_CHECKER(sequence_checker_);
  bool is_shut_down_ = false;
  // Pre-incremented on each assignment so 0 is never issued as a valid token.
  uint64_t next_token_ = 0;
  base::flat_map<on_device_translation::LanguagePackKey,
                 std::unique_ptr<PackState>>
      pack_states_;
  base::WeakPtrFactory<TranslateKitLanguagePackComponentManager>
      weak_ptr_factory_{this};
};

}  // namespace component_updater

#endif  // CHROME_BROWSER_COMPONENT_UPDATER_TRANSLATE_KIT_LANGUAGE_PACK_COMPONENT_INSTALLER_H_
