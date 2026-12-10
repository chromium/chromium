// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ON_DEVICE_TRANSLATION_TEST_FAKE_INSTALLER_H_
#define COMPONENTS_ON_DEVICE_TRANSLATION_TEST_FAKE_INSTALLER_H_

#include <map>
#include <optional>
#include <set>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/task/sequenced_task_runner.h"
#include "components/on_device_translation/installer.h"
#include "components/on_device_translation/public/language_pack.h"

namespace on_device_translation {

class FakeOnDeviceTranslationInstaller : public OnDeviceTranslationInstaller {
 public:
  ~FakeOnDeviceTranslationInstaller() override;
  explicit FakeOnDeviceTranslationInstaller(base::FilePath fake_install_dir);

  bool IsSupported() const override;
  bool IsInit() const override;
  void LoadLibraryState(base::OnceClosure callback) override;
  std::set<LanguagePackKey> RegisteredLanguagePacks() const override;
  std::set<LanguagePackKey> InstalledLanguagePacks() const override;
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

  void set_supported(bool supported) { supported_ = supported; }
  void set_download_eligibility_error(std::optional<InstallError> error) {
    download_eligibility_error_ = error;
  }
  // Forces initialization to happen right away.
  void InitNow(base::RepeatingClosure on_ready_callback);
  // Forces installation to happen right away.
  void InstallLanguagePackNow(LanguagePackKey language_pack);
  // Registers `language_pack` without installing it, modeling a pack left
  // registered at desktop startup or waiting on `UPDATE_IN_PROGRESS`.
  void RegisterLanguagePack(LanguagePackKey language_pack);

  // When false, `InstallLanguagePack()` only registers the language pack, and
  // the download waits until `InstallLanguagePackNow()` or
  // `FailLanguagePackInstallNow()`.
  void set_install_language_packs_automatically(bool automatically) {
    install_language_packs_automatically_ = automatically;
  }
  // Makes the pending library install fail with `error`.
  void FailLibraryInstallNow(InstallError error = InstallError::kFailed);
  // Makes the pending download of `language_pack` fail with `error`,
  // unregistering it if it is not already installed.
  void FailLanguagePackInstallNow(LanguagePackKey language_pack,
                                  InstallError error = InstallError::kFailed);
  // Makes `GetLanguagePackPath()` return `path` for `language_pack`, for
  // example to stand for a newer version.
  void SetLanguagePackPath(LanguagePackKey language_pack, base::FilePath path);
  // Makes `IsInit()` return false again, as on desktop while the library
  // component registers at startup.
  void ResetInit() { is_init_ = false; }
  // When true, `LoadLibraryState()` waits until `FinishLoadLibraryState()`.
  void set_defer_load_library_state(bool defer) {
    defer_load_library_state_ = defer;
  }
  void FinishLoadLibraryState();

 private:
  base::FilePath fake_install_dir_;
  bool supported_ = true;
  bool is_init_ = false;
  bool install_language_packs_automatically_ = true;
  std::optional<InstallError> download_eligibility_error_;
  std::set<LanguagePackKey> installed_lang_packs_;
  std::set<LanguagePackKey> registered_lang_packs_;
  std::map<LanguagePackKey, base::FilePath> language_pack_paths_;
  bool defer_load_library_state_ = false;
  std::vector<base::OnceClosure> load_library_state_callbacks_;
  base::ObserverList<OnDeviceTranslationInstaller::Observer> observers_;
  base::WeakPtrFactory<FakeOnDeviceTranslationInstaller> weak_ptr_factory_{
      this};
};

}  // namespace on_device_translation

#endif  // COMPONENTS_ON_DEVICE_TRANSLATION_TEST_FAKE_INSTALLER_H_
