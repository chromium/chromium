// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ON_DEVICE_TRANSLATION_INSTALLER_IMPL_H_
#define CHROME_BROWSER_ON_DEVICE_TRANSLATION_INSTALLER_IMPL_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "base/byte_size.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/component_updater/translate_kit_language_pack_component_installer.h"
#include "chrome/browser/on_device_translation/library_source.h"
#include "components/on_device_translation/installer.h"
#include "components/on_device_translation/public/language_pack.h"
#include "components/update_client/update_client_errors.h"

namespace component_updater {
class ComponentUpdateService;
}  // namespace component_updater

namespace on_device_translation {

// The chrome-browser implementation for the `OnDeviceTranslationInstaller`.
//
// The TranslateKit library comes from a `TranslateKitLibrarySource`, which
// differs per platform. Language packs are components on all platforms.
class OnDeviceTranslationInstallerImpl
    : public OnDeviceTranslationInstaller,
      public TranslateKitLibrarySource::Client {
 public:
  // Uses `TranslateKitLibrarySource::Create()` to get the library.
  OnDeviceTranslationInstallerImpl();
  explicit OnDeviceTranslationInstallerImpl(
      std::unique_ptr<TranslateKitLibrarySource> library_source);
  ~OnDeviceTranslationInstallerImpl() override;

  // Releases `ComponentUpdateService` and Local State references during browser
  // shutdown. Must be called from `GlobalFeatures::PostDestroyThreads()` before
  // those globals are destroyed.
  void Shutdown();

  component_updater::TranslateKitLanguagePackComponentManager&
  language_pack_manager() {
    return language_pack_manager_;
  }

  // OnDeviceTranslationInstaller:
  bool IsSupported() const override;
  bool IsInit() const override;
  void LoadLibraryState(base::OnceClosure callback) override;
  LanguagePackKeySet InstalledLanguagePacks() const override;
  LanguagePackKeySet RegisteredLanguagePacks() const override;
  base::FilePath GetLibraryPath() const override;
  base::FilePath GetLanguagePackPath(
      LanguagePackKey language_pack) const override;

  void Init(base::RepeatingClosure on_ready_callback) override;
  void InstallLanguagePack(LanguagePackKey language_pack) override;
  void UnInstallLanguagePack(LanguagePackKey language_pack) override;
  void CheckDownloadEligibility(
      bool needs_library,
      bool needs_language_packs,
      base::OnceCallback<void(std::optional<InstallError>)> callback) override;
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;

  // TranslateKitLibrarySource::Client:
  void OnLibraryChanged() override;
  void OnLibraryInstallFailed(InstallError error) override;

 protected:
  // Allows test subclasses running against a real `BrowserProcessImpl` to
  // supply a fake `ComponentUpdateService`. When null, resolves
  // `g_browser_process->component_updater()` lazily.
  OnDeviceTranslationInstallerImpl(
      std::unique_ptr<TranslateKitLibrarySource> library_source,
      component_updater::ComponentUpdateService* component_updater);

 private:
  component_updater::ComponentUpdateService* GetComponentUpdater();

  // Requests an on-demand update of a registered language pack, unless one is
  // already in progress.
  void UpdateLanguagePackOnDemand(LanguagePackKey language_pack);

  // Checks connectivity and free disk space before `DownloadLanguagePack()`
  // starts a download.
  void OnLanguagePackOnlineChecked(LanguagePackKey language_pack,
                                   uint64_t install_generation,
                                   bool online);
  void OnLanguagePackDiskSpaceChecked(LanguagePackKey language_pack,
                                      uint64_t install_generation,
                                      size_t min_free_disk_space_mb,
                                      std::optional<base::ByteSize> available);
  void DownloadLanguagePack(LanguagePackKey language_pack);
  void OnLibraryStateLoadedForInit();
  void OnLibraryOnlineChecked(bool online);

  // Ends the library install that `Init()` started with `error`.
  void FailLibraryInstall(InstallError error);
  void OnLanguagePackUpdateFinished(LanguagePackKey language_pack,
                                    uint64_t install_generation,
                                    update_client::Error error);

  LanguagePackKeySet GetLanguagePackKeysFromCommandLine() const;

  const std::unique_ptr<TranslateKitLibrarySource> library_source_;
  raw_ptr<component_updater::ComponentUpdateService> component_updater_ =
      nullptr;
  // Callbacks passed to `Init()` that wait for the library.
  std::vector<base::RepeatingClosure> on_ready_callbacks_;
  // Whether `Init()` is waiting for `library_source_->Load()`.
  bool library_load_for_init_in_progress_ = false;

  // Whether a library install that `Init()` started still runs. While it runs,
  // `Init()` doesn't check the connection again.
  bool library_install_in_progress_ = false;
  // Whether a library connectivity check started by `Init()` is in flight.
  bool library_check_in_progress_ = false;
  // Language packs that are being registered or updated on demand.
  LanguagePackKeySet language_pack_updates_in_progress_;

  // Language packs that wait for the checks before the download.
  LanguagePackKeySet language_pack_checks_in_progress_;
  // Per-pack generation bumped on uninstall to ignore stale pre-download check,
  // registration, and on-demand update callbacks.
  std::map<LanguagePackKey, uint64_t> language_pack_install_generations_;
  component_updater::TranslateKitLanguagePackComponentManager
      language_pack_manager_;
  // We hide away the logic to notify observers.
  class Notifier;
  std::unique_ptr<Notifier> notifier_;
  // The LanguagePackInfo from the command line. This is nullopt if the
  // command line flag `--translate-kit-packages` is not set.
  const std::optional<std::map<LanguagePackKey, base::FilePath>>
      language_packs_from_command_line_;
  base::WeakPtrFactory<OnDeviceTranslationInstallerImpl> weak_ptr_factory_{
      this};
};

}  // namespace on_device_translation

#endif  // CHROME_BROWSER_ON_DEVICE_TRANSLATION_INSTALLER_IMPL_H_
