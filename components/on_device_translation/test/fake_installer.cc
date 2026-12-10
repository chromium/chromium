// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/on_device_translation/test/fake_installer.h"

#include <utility>

#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/test/gmock_callback_support.h"
#include "base/threading/thread_restrictions.h"
#include "components/on_device_translation/installer.h"
#include "components/on_device_translation/public/language_pack.h"

namespace on_device_translation {

FakeOnDeviceTranslationInstaller::~FakeOnDeviceTranslationInstaller() = default;

FakeOnDeviceTranslationInstaller::FakeOnDeviceTranslationInstaller(
    base::FilePath fake_install_dir)
    : fake_install_dir_(fake_install_dir) {}

bool FakeOnDeviceTranslationInstaller::IsSupported() const {
  return supported_;
}

bool FakeOnDeviceTranslationInstaller::IsInit() const {
  return is_init_;
}

std::set<LanguagePackKey>
FakeOnDeviceTranslationInstaller::RegisteredLanguagePacks() const {
  return registered_lang_packs_;
}

std::set<LanguagePackKey>
FakeOnDeviceTranslationInstaller::InstalledLanguagePacks() const {
  return installed_lang_packs_;
}

base::FilePath FakeOnDeviceTranslationInstaller::GetLibraryPath() const {
  return fake_install_dir_.AppendASCII("fake_installation.so");
}

base::FilePath FakeOnDeviceTranslationInstaller::GetLanguagePackPath(
    LanguagePackKey language_pack) const {
  auto it = language_pack_paths_.find(language_pack);
  if (it != language_pack_paths_.end()) {
    return it->second;
  }
  return fake_install_dir_.AppendASCII(GetPackageInstallDirName(language_pack));
}

void FakeOnDeviceTranslationInstaller::LoadLibraryState(
    base::OnceClosure callback) {
  if (defer_load_library_state_) {
    load_library_state_callbacks_.push_back(std::move(callback));
    return;
  }
  std::move(callback).Run();
}

void FakeOnDeviceTranslationInstaller::FinishLoadLibraryState() {
  for (auto& callback : std::exchange(load_library_state_callbacks_, {})) {
    std::move(callback).Run();
  }
}

void FakeOnDeviceTranslationInstaller::SetLanguagePackPath(
    LanguagePackKey language_pack,
    base::FilePath path) {
  language_pack_paths_[language_pack] = std::move(path);
}

void FakeOnDeviceTranslationInstaller::Init(
    base::RepeatingClosure on_ready_callback) {
  if (is_init_) {
    if (on_ready_callback) {
      on_ready_callback.Run();
    }
    return;
  }
  // Schedule it to run on the next loop cycle
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&FakeOnDeviceTranslationInstaller::InitNow,
                                weak_ptr_factory_.GetWeakPtr(),
                                std::move(on_ready_callback)));
}

void FakeOnDeviceTranslationInstaller::InitNow(
    base::RepeatingClosure on_ready_callback) {
  is_init_ = true;
  for (Observer& observer : observers_) {
    observer.OnInstallationChanged();
  }
  if (on_ready_callback) {
    on_ready_callback.Run();
  }
}

void FakeOnDeviceTranslationInstaller::InstallLanguagePack(
    LanguagePackKey language_pack) {
  registered_lang_packs_.insert(language_pack);
  if (!install_language_packs_automatically_) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&FakeOnDeviceTranslationInstaller::InstallLanguagePackNow,
                     weak_ptr_factory_.GetWeakPtr(), language_pack));
}

void FakeOnDeviceTranslationInstaller::InstallLanguagePackNow(
    LanguagePackKey language_pack) {
  registered_lang_packs_.insert(language_pack);
  installed_lang_packs_.insert(language_pack);
  for (Observer& observer : observers_) {
    observer.OnLanguagePackInstallationChanged(language_pack);
    observer.OnLanguagePackInstalled(language_pack);
  }
}

void FakeOnDeviceTranslationInstaller::RegisterLanguagePack(
    LanguagePackKey language_pack) {
  registered_lang_packs_.insert(language_pack);
}

void FakeOnDeviceTranslationInstaller::FailLibraryInstallNow(
    InstallError error) {
  // Cancel the `InitNow()` task that `Init()` posted, because the install
  // failed instead.
  weak_ptr_factory_.InvalidateWeakPtrs();
  for (Observer& observer : observers_) {
    observer.OnLibraryInstallFailed(error);
  }
}

void FakeOnDeviceTranslationInstaller::FailLanguagePackInstallNow(
    LanguagePackKey language_pack,
    InstallError error) {
  // Cancel the `InstallLanguagePackNow()` tasks that are pending.
  weak_ptr_factory_.InvalidateWeakPtrs();
  if (!installed_lang_packs_.contains(language_pack)) {
    registered_lang_packs_.erase(language_pack);
  }
  for (Observer& observer : observers_) {
    observer.OnLanguagePackInstallFailed(language_pack, error);
  }
}

void FakeOnDeviceTranslationInstaller::UnInstallLanguagePack(
    LanguagePackKey language_pack) {
  registered_lang_packs_.erase(language_pack);
  installed_lang_packs_.erase(language_pack);
  for (Observer& observer : observers_) {
    observer.OnLanguagePackInstallationChanged(language_pack);
  }
}

void FakeOnDeviceTranslationInstaller::CheckDownloadEligibility(
    bool needs_library,
    bool needs_language_packs,
    base::OnceCallback<void(std::optional<InstallError>)> callback) {
  const bool applies =
      needs_language_packs ||
      (needs_library &&
       download_eligibility_error_ == InstallError::kMeteredConnectionBlocked);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback),
                                applies ? download_eligibility_error_
                                        : std::optional<InstallError>()));
}

void FakeOnDeviceTranslationInstaller::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void FakeOnDeviceTranslationInstaller::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

}  // namespace on_device_translation
