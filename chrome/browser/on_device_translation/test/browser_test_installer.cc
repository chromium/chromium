// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/on_device_translation/test/browser_test_installer.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/observer_list.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/threading/thread_restrictions.h"
#include "base/version.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/on_device_translation/library_source.h"
#include "components/crx_file/id_util.h"
#include "components/prefs/pref_service.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_update_item.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"

namespace on_device_translation {

namespace {

// The mock TranslateKit library returns the content of "dict.dat" followed by
// the input.
constexpr char kDictionaryFileName[] = "dict.dat";

PrefService* local_state() {
  return g_browser_process->local_state();
}

std::string GetComponentId(LanguagePackKey language_pack) {
  return crx_file::id_util::GenerateIdFromHash(
      GetLanguagePackComponentConfig(language_pack).public_key_sha);
}

}  // namespace

class internal::FakeComponentUpdaterHolder::FakeComponentUpdateService
    : public component_updater::ComponentUpdateService {
 public:
  using StartDownloadCallback =
      base::RepeatingCallback<void(LanguagePackKey,
                                   component_updater::Callback)>;

  FakeComponentUpdateService() : on_demand_updater_(*this) {
    // Pre-list every language pack ID so `DownloadLanguagePack()` uses the
    // already-registered on-demand path instead of
    // `ComponentInstaller::Register()`, which posts a background disk scan
    // holding `base::Unretained(cus)`.
    for (const auto& [key, config] : kLanguagePackComponentConfigMap) {
      std::string id =
          crx_file::id_util::GenerateIdFromHash(config->public_key_sha);
      component_ids_.push_back(id);
      id_to_language_pack_.emplace(std::move(id), key);
    }
  }
  ~FakeComponentUpdateService() override = default;

  void set_start_download_callback(StartDownloadCallback callback) {
    start_download_callback_ = std::move(callback);
  }

  void SetStateAndNotify(const std::string& id,
                         update_client::ComponentState state) {
    component_updater::CrxUpdateItem& item = items_[id];
    item.id = id;
    item.state = state;
    for (Observer& observer : observers_) {
      observer.OnEvent(item);
    }
  }

  // component_updater::ComponentUpdateService:
  void AddObserver(Observer* observer) override {
    observers_.AddObserver(observer);
  }
  void RemoveObserver(Observer* observer) override {
    observers_.RemoveObserver(observer);
  }
  base::Version GetRegisteredVersion(const std::string& app_id) override {
    return base::Version("0.0.0.0");
  }
  base::Version GetMaxPreviousProductVersion(
      const std::string& app_id) override {
    return base::Version("0.0.0.0");
  }
  bool RegisterComponent(
      const component_updater::ComponentRegistration& component) override {
    return true;
  }
  bool UnregisterComponent(const std::string& id) override { return true; }
  std::vector<std::string> GetComponentIDs() const override {
    return component_ids_;
  }
  std::vector<component_updater::ComponentInfo> GetComponents() const override {
    return {};
  }
  component_updater::OnDemandUpdater& GetOnDemandUpdater() override {
    return on_demand_updater_;
  }
  void MaybeThrottle(const std::string& id,
                     base::OnceClosure callback) override {
    std::move(callback).Run();
  }
  bool GetComponentDetails(
      const std::string& id,
      component_updater::CrxUpdateItem* item) const override {
    auto it = items_.find(id);
    if (it == items_.end()) {
      return false;
    }
    *item = it->second;
    return true;
  }
  bool Cancel(const std::string& id, update_client::CancelMode mode) override {
    return false;
  }
#if BUILDFLAG(CHROME_FOR_TESTING)
  void EnsureRequiredComponentsReady(base::TimeDelta timeout) override {}
#endif
  void Stop() override {}

 private:
  class FakeOnDemandUpdater : public component_updater::OnDemandUpdater {
   public:
    explicit FakeOnDemandUpdater(FakeComponentUpdateService& owner)
        : owner_(owner) {}
    ~FakeOnDemandUpdater() override = default;

   private:
    void OnDemandUpdate(const std::string& id,
                        Priority priority,
                        component_updater::Callback callback) override {
      const auto it = owner_->id_to_language_pack_.find(id);
      CHECK(it != owner_->id_to_language_pack_.end());
      owner_->start_download_callback_.Run(it->second, std::move(callback));
    }

    const raw_ref<FakeComponentUpdateService> owner_;
  };

  FakeOnDemandUpdater on_demand_updater_;
  std::vector<std::string> component_ids_;
  std::map<std::string, LanguagePackKey> id_to_language_pack_;
  std::map<std::string, component_updater::CrxUpdateItem> items_;
  StartDownloadCallback start_download_callback_;
  base::ObserverList<Observer>::Unchecked observers_;
};

internal::FakeComponentUpdaterHolder::FakeComponentUpdaterHolder()
    : component_updater(std::make_unique<FakeComponentUpdateService>()) {}

internal::FakeComponentUpdaterHolder::~FakeComponentUpdaterHolder() = default;

BrowserTestInstaller::BrowserTestInstaller(
    std::unique_ptr<TranslateKitLibrarySource> library_source,
    base::FilePath language_pack_dir)
    : OnDeviceTranslationInstallerImpl(std::move(library_source),
                                       component_updater.get()),
      language_pack_dir_(std::move(language_pack_dir)) {
  // Start without language packs, also when the test runs in a profile that an
  // earlier test used.
  for (const auto& [key, config] : kLanguagePackComponentConfigMap) {
    local_state()->ClearPref(GetComponentPathPrefName(*config));
    local_state()->ClearPref(GetRegisteredFlagPrefName(*config));
  }
  component_updater->set_start_download_callback(
      base::BindRepeating(&BrowserTestInstaller::StartLanguagePackDownload,
                          weak_ptr_factory_.GetWeakPtr()));
}

BrowserTestInstaller::~BrowserTestInstaller() = default;

void BrowserTestInstaller::InstallLanguagePack(LanguagePackKey language_pack) {
  ++install_request_count_;
  OnDeviceTranslationInstallerImpl::InstallLanguagePack(language_pack);
}

void BrowserTestInstaller::InstallLanguagePackNow(
    LanguagePackKey language_pack) {
  const base::FilePath pack_dir =
      language_pack_dir_.AppendASCII(GetPackageInstallDirName(language_pack));
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    CHECK(base::CreateDirectory(pack_dir));
    CHECK(base::WriteFile(
        pack_dir.AppendASCII(kDictionaryFileName),
        base::StrCat({GetSourceLanguageCode(language_pack), " to ",
                      GetTargetLanguageCode(language_pack), ": "})));
  }
  const LanguagePackComponentConfig& config =
      GetLanguagePackComponentConfig(language_pack);
  local_state()->SetBoolean(GetRegisteredFlagPrefName(config), true);
  // The installer observes this pref, and tells its observers that the
  // language pack installation changed.
  local_state()->SetFilePath(GetComponentPathPrefName(config), pack_dir);
  component_updater->SetStateAndNotify(GetComponentId(language_pack),
                                       update_client::ComponentState::kUpdated);
  if (auto it = pending_update_callbacks_.find(language_pack);
      it != pending_update_callbacks_.end()) {
    component_updater::Callback callback = std::move(it->second);
    pending_update_callbacks_.erase(it);
    std::move(callback).Run(update_client::Error::NONE);
  }
}

void BrowserTestInstaller::StartLanguagePackDownload(
    LanguagePackKey language_pack,
    component_updater::Callback callback) {
  requested_language_packs_.push_back(language_pack);
  local_state()->SetBoolean(
      GetRegisteredFlagPrefName(GetLanguagePackComponentConfig(language_pack)),
      true);
  pending_update_callbacks_[language_pack] = std::move(callback);
  switch (language_pack_behavior_) {
    case LanguagePackBehavior::kInstall:
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&BrowserTestInstaller::InstallLanguagePackNow,
                         weak_ptr_factory_.GetWeakPtr(), language_pack));
      return;
    case LanguagePackBehavior::kWait:
      return;
    case LanguagePackBehavior::kFail:
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&BrowserTestInstaller::FailLanguagePackDownload,
                         weak_ptr_factory_.GetWeakPtr(), language_pack));
      return;
  }
}

void BrowserTestInstaller::FailLanguagePackDownload(
    LanguagePackKey language_pack) {
  auto it = pending_update_callbacks_.find(language_pack);
  if (it == pending_update_callbacks_.end()) {
    return;
  }
  component_updater::Callback callback = std::move(it->second);
  pending_update_callbacks_.erase(it);
  std::move(callback).Run(update_client::Error::UPDATE_DISABLED);
}

}  // namespace on_device_translation
