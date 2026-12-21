// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_COMPONENT_UPDATER_TRANSLATE_KIT_LANGUAGE_PACK_COMPONENT_INSTALLER_H_
#define CHROME_BROWSER_COMPONENT_UPDATER_TRANSLATE_KIT_LANGUAGE_PACK_COMPONENT_INSTALLER_H_

// Installer policy and component manager for TranslateKit language packs.

#include <stdint.h>

#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/values.h"
#include "components/component_updater/component_installer.h"
#include "components/prefs/pref_service.h"
#include "components/update_client/update_client.h"

namespace base {
class FilePath;
}  // namespace base

namespace on_device_translation {
enum class LanguagePackKey;
struct LanguagePackComponentConfig;
}  // namespace on_device_translation

namespace component_updater {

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
  const on_device_translation::LanguagePackComponentConfig& GetConfig() const;

  const on_device_translation::LanguagePackKey language_pack_key_;
  raw_ptr<PrefService> pref_service_;
  base::RepeatingClosure on_ready_callback_;
};

// Coordinates TranslateKit language pack component registration and
// uninstallation.
//
// Owned by `OnDeviceTranslationInstallerImpl`, which is shut down in
// `GlobalFeatures::PostDestroyThreads()` before Local State and
// `ComponentUpdateService` are destroyed.
class TranslateKitLanguagePackComponentManager {
 public:
  enum class RegistrationResult {
    kRegistered,
    kAlreadyRegistered,
  };
  using RegisteredCallback = base::OnceCallback<void(RegistrationResult)>;

  TranslateKitLanguagePackComponentManager();
  ~TranslateKitLanguagePackComponentManager();
  TranslateKitLanguagePackComponentManager(
      const TranslateKitLanguagePackComponentManager&) = delete;
  TranslateKitLanguagePackComponentManager& operator=(
      const TranslateKitLanguagePackComponentManager&) = delete;

  // Stops accepting new registration or uninstall calls and cancels pending
  // stale-pack cleanup callbacks from `RegisterComponentsForUpdate()`. Any
  // `ComponentInstaller::Register()` call already in flight may still finish
  // and touch `cus` or the caller's callbacks.
  void Shutdown();

  // Registers the component for `key` with `cus`. Both `cus` and `pref_service`
  // must be non-null; `cus` must outlive the in-flight registration, and
  // `pref_service` is retained by the registered installer policy and must
  // outlive the registered component. Posts `registered_callback` with
  // `kAlreadyRegistered` if `key` is already registered with `cus`, dropping it
  // if `Shutdown()` or browser shutdown occurs first.
  void Register(ComponentUpdateService* cus,
                PrefService* pref_service,
                on_device_translation::LanguagePackKey key,
                RegisteredCallback registered_callback,
                base::RepeatingClosure on_ready_callback);

  // Registers previously requested language packs with `cus` so installed packs
  // receive updates. When `resume_unfinished_downloads` is false, any pack
  // whose registration flag is set without an installed path has its flag
  // cleared instead of resuming a download at startup. Both `cus` and
  // `pref_service` must be non-null; `cus` must outlive any in-flight
  // registrations and `pref_service` must outlive registered components.
  void RegisterComponentsForUpdate(ComponentUpdateService* cus,
                                   PrefService* pref_service,
                                   bool resume_unfinished_downloads);

  // Registers language packs configured by
  // `kAutoDownloadTranslateLanguagePacks`. Both `cus` and `pref_service` must
  // be non-null; `cus` must outlive any in-flight registrations and
  // `pref_service` must outlive registered components.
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

  SEQUENCE_CHECKER(sequence_checker_);
  bool is_shut_down_ = false;
  base::WeakPtrFactory<TranslateKitLanguagePackComponentManager>
      weak_ptr_factory_{this};
};

}  // namespace component_updater

#endif  // CHROME_BROWSER_COMPONENT_UPDATER_TRANSLATE_KIT_LANGUAGE_PACK_COMPONENT_INSTALLER_H_
