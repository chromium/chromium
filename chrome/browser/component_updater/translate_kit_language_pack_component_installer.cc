// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/component_updater/translate_kit_language_pack_component_installer.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/values.h"
#include "base/version.h"
#include "chrome/browser/browser_process.h"
#include "components/component_updater/component_installer.h"
#include "components/component_updater/component_updater_service.h"
#include "components/crx_file/id_util.h"
#include "components/on_device_translation/features.h"
#include "components/on_device_translation/public/language_pack.h"
#include "components/on_device_translation/public/paths.h"
#include "components/on_device_translation/public/supported_languages.h"
#include "components/prefs/pref_service.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/update_client_errors.h"

namespace component_updater {
namespace {

using ::on_device_translation::LanguagePackKey;
using ::on_device_translation::LanguagePackKeySet;
using Manager = TranslateKitLanguagePackComponentManager;

// The manifest name prefix of the TranslateKit language pack component.
constexpr char kTranslateKitLanguagePackManifestNamePrefix[] =
    "Chrome TranslateKit ";

bool IsBrowserShuttingDown() {
  return g_browser_process && g_browser_process->IsShuttingDown();
}

std::string GetPackComponentId(LanguagePackKey key) {
  return crx_file::id_util::GenerateIdFromHash(
      on_device_translation::GetLanguagePackComponentConfig(key)
          .public_key_sha);
}

bool IsComponentRegistered(const ComponentUpdateService* cus,
                           LanguagePackKey key) {
  return std::ranges::contains(cus->GetComponentIDs(), GetPackComponentId(key));
}

bool VerifyLanguagePackDirectory(LanguagePackKey language_pack_key,
                                 const base::FilePath& install_dir) {
  return std::ranges::all_of(
      on_device_translation::GetPackageInstallSubDirNamesForVerification(
          language_pack_key),
      [&install_dir](const std::string& sub_dir_name) {
        const base::FilePath sub_dir = install_dir.AppendASCII(sub_dir_name);
        if (!base::DirectoryExists(sub_dir)) {
          return false;
        }
        base::FileEnumerator enumerator(sub_dir, /*recursive=*/true,
                                        base::FileEnumerator::FILES);
        for (base::FilePath file = enumerator.Next(); !file.empty();
             file = enumerator.Next()) {
          if (enumerator.GetInfo().GetSize() > 0) {
            return true;
          }
        }
        return false;
      });
}

}  // namespace

TranslateKitLanguagePackComponentInstallerPolicy::
    TranslateKitLanguagePackComponentInstallerPolicy(
        PrefService* pref_service,
        LanguagePackKey language_pack_key,
        base::RepeatingClosure on_ready_callback)
    : language_pack_key_(language_pack_key),
      pref_service_(pref_service),
      on_ready_callback_(std::move(on_ready_callback)) {}

TranslateKitLanguagePackComponentInstallerPolicy::
    ~TranslateKitLanguagePackComponentInstallerPolicy() = default;

bool TranslateKitLanguagePackComponentInstallerPolicy::VerifyInstallation(
    const base::DictValue& manifest,
    const base::FilePath& install_dir) const {
  return VerifyLanguagePackDirectory(language_pack_key_, install_dir);
}

bool TranslateKitLanguagePackComponentInstallerPolicy::
    SupportsGroupPolicyEnabledComponentUpdates() const {
  return true;
}

bool TranslateKitLanguagePackComponentInstallerPolicy::
    RequiresNetworkEncryption() const {
  return false;
}

bool TranslateKitLanguagePackComponentInstallerPolicy::AllowCachedCopies()
    const {
  // Language packs update rarely and quantized model weights diff poorly, so
  // keeping ~58 MB cached CRX copies for differential updates costs disk space
  // per installed pair for little download savings.
  return false;
}

bool TranslateKitLanguagePackComponentInstallerPolicy::
    AllowUpdatesOnMeteredConnections() const {
  return !base::FeatureList::IsEnabled(
      on_device_translation::kTranslationAPIBlockDownloadsOnMeteredNetwork);
}

update_client::CrxInstaller::Result
TranslateKitLanguagePackComponentInstallerPolicy::OnCustomInstall(
    const base::DictValue& manifest,
    const base::FilePath& install_dir) {
  // Nothing custom here.
  return update_client::CrxInstaller::Result(0);
}

void TranslateKitLanguagePackComponentInstallerPolicy::OnCustomUninstall() {}

void TranslateKitLanguagePackComponentInstallerPolicy::ComponentReady(
    const base::Version& version,
    const base::FilePath& install_dir,
    base::DictValue manifest) {
  CHECK(pref_service_);
  const std::string path_pref =
      on_device_translation::GetComponentPathPrefName(GetConfig());
  const bool changed = pref_service_->GetFilePath(path_pref) != install_dir;
  pref_service_->SetFilePath(path_pref, install_dir);
  if (changed) {
    pref_service_->CommitPendingWrite();
  }
  if (on_ready_callback_) {
    on_ready_callback_.Run();
  }
}

base::FilePath
TranslateKitLanguagePackComponentInstallerPolicy::GetRelativeInstallDir()
    const {
  return on_device_translation::GetLanguagePackRelativeInstallDir().AppendASCII(
      on_device_translation::GetPackageInstallDirName(language_pack_key_));
}

void TranslateKitLanguagePackComponentInstallerPolicy::GetHash(
    std::vector<uint8_t>* hash) const {
  auto const& config = GetConfig();
  hash->assign_range(config.public_key_sha);
}

std::string TranslateKitLanguagePackComponentInstallerPolicy::GetName() const {
  return base::StrCat(
      {kTranslateKitLanguagePackManifestNamePrefix,
       on_device_translation::GetPackageNameSuffix(language_pack_key_)});
}

update_client::InstallerAttributes
TranslateKitLanguagePackComponentInstallerPolicy::GetInstallerAttributes()
    const {
  update_client::InstallerAttributes attributes;
  if (base::FeatureList::IsEnabled(
          on_device_translation::kTranslateKitV3Models)) {
    attributes["model_version"] = "v3";
  }
  return attributes;
}

const on_device_translation::LanguagePackComponentConfig&
TranslateKitLanguagePackComponentInstallerPolicy::GetConfig() const {
  return on_device_translation::GetLanguagePackComponentConfig(
      language_pack_key_);
}

// static
void TranslateKitLanguagePackComponentInstallerPolicy::UpdateComponentOnDemand(
    component_updater::ComponentUpdateService* cus,
    LanguagePackKey language_pack_key,
    base::OnceCallback<void(update_client::Error)> callback) {
  cus->GetOnDemandUpdater().OnDemandUpdate(
      GetPackComponentId(language_pack_key),
      component_updater::OnDemandUpdater::Priority::FOREGROUND,
      base::BindOnce(
          [](base::OnceCallback<void(update_client::Error)> callback,
             update_client::Error error) {
            if (error != update_client::Error::NONE &&
                error != update_client::Error::UPDATE_IN_PROGRESS) {
              base::UmaHistogramEnumeration(
                  "ComponentUpdater.TranslateKit.LanguagePack.UpdateError",
                  error);
            }
            std::move(callback).Run(error);
          },
          std::move(callback)));
}

TranslateKitLanguagePackComponentManager::
    TranslateKitLanguagePackComponentManager() {
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

TranslateKitLanguagePackComponentManager::
    ~TranslateKitLanguagePackComponentManager() {
  Shutdown();
}

void TranslateKitLanguagePackComponentManager::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_ptr_factory_.InvalidateWeakPtrs();
  is_shut_down_ = true;
}

void TranslateKitLanguagePackComponentManager::Register(
    ComponentUpdateService* cus,
    PrefService* pref_service,
    LanguagePackKey key,
    RegisteredCallback registered_callback,
    base::RepeatingClosure on_ready_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_ || IsBrowserShuttingDown()) {
    return;
  }
  if (IsComponentRegistered(cus, key)) {
    if (registered_callback) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<Manager> manager, RegisteredCallback callback) {
                if (!manager || IsBrowserShuttingDown()) {
                  return;
                }
                std::move(callback).Run(RegistrationResult::kAlreadyRegistered);
              },
              weak_ptr_factory_.GetWeakPtr(), std::move(registered_callback)));
    }
    return;
  }

  const std::string registered_pref =
      on_device_translation::GetRegisteredFlagPrefName(
          on_device_translation::GetLanguagePackComponentConfig(key));
  if (!pref_service->GetBoolean(registered_pref)) {
    pref_service->SetBoolean(registered_pref, true);
    pref_service->CommitPendingWrite();
  }
  base::OnceClosure on_registered;
  if (registered_callback) {
    on_registered = base::BindOnce(std::move(registered_callback),
                                   RegistrationResult::kRegistered);
  }
  base::MakeRefCounted<ComponentInstaller>(
      std::make_unique<TranslateKitLanguagePackComponentInstallerPolicy>(
          pref_service, key, std::move(on_ready_callback)))
      ->Register(cus, std::move(on_registered));
}

void TranslateKitLanguagePackComponentManager::RegisterComponentsForUpdate(
    ComponentUpdateService* cus,
    PrefService* pref_service,
    bool resume_unfinished_downloads) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_ || IsBrowserShuttingDown()) {
    return;
  }
  int installed_pack_count = 0;
  bool cleared_uninstalled_flag = false;
  for (const auto& [language_pack_key, config] :
       on_device_translation::kLanguagePackComponentConfigMap) {
    const std::string path_pref =
        on_device_translation::GetComponentPathPrefName(*config);
    const base::FilePath installed_path = pref_service->GetFilePath(path_pref);
    const bool installed = !installed_path.empty();
    if (installed) {
      ++installed_pack_count;
    }
    if (!pref_service->GetBoolean(
            on_device_translation::GetRegisteredFlagPrefName(*config))) {
      continue;
    }
    if (!installed && !resume_unfinished_downloads) {
      // No request waits for this pack and no download check runs here. The
      // next `create()` registers it again.
      pref_service->ClearPref(
          on_device_translation::GetRegisteredFlagPrefName(*config));
      cleared_uninstalled_flag = true;
      continue;
    }
    if (installed) {
      auto ready_called =
          base::MakeRefCounted<base::RefCountedData<bool>>(false);
      // `ComponentInstaller::StartRegistration` verifies `manifest.json` and
      // calls `VerifyInstallation()` before `FinishRegistration()` invokes
      // `ComponentReady()` (setting `ready_called->data`) and then
      // `registered_callback`.
      Register(
          cus, pref_service, language_pack_key,
          /*registered_callback=*/
          base::BindOnce(&Manager::OnUpdateRegistrationComplete,
                         weak_ptr_factory_.GetWeakPtr(), base::Unretained(cus),
                         base::Unretained(pref_service), language_pack_key,
                         installed_path, ready_called),
          /*on_ready_callback=*/
          base::BindRepeating(
              [](scoped_refptr<base::RefCountedData<bool>> ready_called) {
                ready_called->data = true;
              },
              ready_called));
    } else {
      Register(cus, pref_service, language_pack_key, RegisteredCallback(),
               base::RepeatingClosure());
    }
  }
  if (cleared_uninstalled_flag) {
    pref_service->CommitPendingWrite();
  }
  if (installed_pack_count > 0) {
    base::UmaHistogramExactLinear(
        "Translate.OnDeviceTranslation.InstalledLanguagePackCount",
        installed_pack_count, 50);
  }
}

void TranslateKitLanguagePackComponentManager::
    RegisterComponentsForAutoDownload(ComponentUpdateService* cus,
                                      PrefService* pref_service) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_ || IsBrowserShuttingDown()) {
    return;
  }
  if (!base::FeatureList::IsEnabled(
          on_device_translation::kAutoDownloadTranslateLanguagePacks)) {
    return;
  }

  // The list of language pairs for which language packs should be automatically
  // downloaded. The format is a comma-separated list of language pairs, e.g.
  // "en-es,en-fr".
  const std::string language_pairs_str =
      on_device_translation::kAutoDownloadTranslateLanguagePacksLanguagePairs
          .Get();
  if (language_pairs_str.empty()) {
    return;
  }

  LanguagePackKeySet keys_to_register;
  for (std::string_view pair :
       base::SplitStringPiece(language_pairs_str, ",", base::TRIM_WHITESPACE,
                              base::SPLIT_WANT_NONEMPTY)) {
    std::vector<std::string_view> languages = base::SplitStringPiece(
        pair, "-", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
    if (languages.size() != 2) {
      continue;
    }

    auto language1 = on_device_translation::ToSupportedLanguage(languages[0]);
    auto language2 = on_device_translation::ToSupportedLanguage(languages[1]);
    for (const auto& [key, config] :
         on_device_translation::kLanguagePackComponentConfigMap) {
      if ((language1 == config->language1 && language2 == config->language2) ||
          (language1 == config->language2 && language2 == config->language1)) {
        keys_to_register.Put(key);
        break;
      }
    }
  }

  for (LanguagePackKey key : keys_to_register) {
    Register(cus, pref_service, key, RegisteredCallback(),
             base::RepeatingClosure());
  }
}

void TranslateKitLanguagePackComponentManager::Uninstall(
    ComponentUpdateService* cus,
    PrefService* pref_service,
    LanguagePackKey key) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_shut_down_ || IsBrowserShuttingDown()) {
    return;
  }
  const auto* config =
      on_device_translation::kLanguagePackComponentConfigMap.at(key);
  const std::string registered_pref =
      on_device_translation::GetRegisteredFlagPrefName(*config);
  const std::string path_pref =
      on_device_translation::GetComponentPathPrefName(*config);
  const bool changed = pref_service->HasPrefPath(registered_pref) ||
                       pref_service->HasPrefPath(path_pref);
  pref_service->ClearPref(registered_pref);
  pref_service->ClearPref(path_pref);
  if (changed) {
    pref_service->CommitPendingWrite();
  }
  const std::string crx_id = GetPackComponentId(key);
  if (cus) {
    cus->Cancel(crx_id, update_client::CancelMode::kDeletePartialDownload);
  }
  if (!cus || !cus->UnregisterComponent(crx_id)) {
    base::MakeRefCounted<ComponentInstaller>(
        std::make_unique<TranslateKitLanguagePackComponentInstallerPolicy>(
            /*pref_service=*/nullptr, key, base::RepeatingClosure()),
        /*action_handler=*/nullptr, base::TaskPriority::BEST_EFFORT)
        ->Uninstall();
  }
}

void TranslateKitLanguagePackComponentManager::OnUpdateRegistrationComplete(
    ComponentUpdateService* cus,
    PrefService* pref_service,
    LanguagePackKey key,
    base::FilePath expected_path,
    scoped_refptr<base::RefCountedData<bool>> ready_called,
    RegistrationResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (result != RegistrationResult::kRegistered || ready_called->data) {
    return;
  }
  if (pref_service->GetFilePath(on_device_translation::GetComponentPathPrefName(
          on_device_translation::GetLanguagePackComponentConfig(key))) ==
      expected_path) {
    Uninstall(cus, pref_service, key);
  }
}

}  // namespace component_updater
