// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/component_updater/translate_kit_language_pack_component_installer.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/containers/map_util.h"
#include "base/feature_list.h"
#include "base/files/file_enumerator.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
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

enum class PackPhase { kIdle, kRegistering, kUninstalling };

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

// Tracks per-pack registration state and any coalesced follow-up request.
struct TranslateKitLanguagePackComponentManager::PackState {
  // Coalesced registration arguments queued while another transition is active.
  struct PendingRegistration {
    raw_ptr<ComponentUpdateService> cus = nullptr;
    raw_ptr<PrefService> pref_service = nullptr;
    std::vector<RegisteredCallback> registered_callbacks;
    base::RepeatingClosure on_ready_callback;
  };

  PackPhase phase = PackPhase::kIdle;
  // Identifies the active registration or expected uninstall callback; 0 means
  // none.
  uint64_t token = 0;
  bool registered_with_cus = false;
  bool uninstall_after_registration = false;
  // Non-null only while `phase` is `PackPhase::kRegistering`.
  raw_ptr<ComponentUpdateService> in_flight_cus = nullptr;
  std::vector<RegisteredCallback> in_flight_registered_callbacks;
  std::optional<PendingRegistration> pending_registration;
};

TranslateKitLanguagePackComponentInstallerPolicy::
    TranslateKitLanguagePackComponentInstallerPolicy(
        PrefService* pref_service,
        LanguagePackKey language_pack_key,
        base::RepeatingClosure on_ready_callback)
    : language_pack_key_(language_pack_key),
      pref_service_(pref_service),
      on_ready_callback_(std::move(on_ready_callback)) {}

TranslateKitLanguagePackComponentInstallerPolicy::
    ~TranslateKitLanguagePackComponentInstallerPolicy() {
  NotifyUninstalled();
}

void TranslateKitLanguagePackComponentInstallerPolicy::NotifyUninstalled() {
  if (uninstall_notified_ || registration_token_ == 0 ||
      !manager_task_runner_) {
    return;
  }
  uninstall_notified_ = true;
  manager_task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&Manager::OnUninstallComplete, manager_,
                                language_pack_key_, registration_token_));
}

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

void TranslateKitLanguagePackComponentInstallerPolicy::OnCustomUninstall() {
  NotifyUninstalled();
}

bool TranslateKitLanguagePackComponentInstallerPolicy::IsActiveAndRegistered()
    const {
  if (registration_token_ != 0 &&
      (!manager_ || !manager_->IsRegistrationActive(language_pack_key_,
                                                    registration_token_))) {
    return false;
  }
  CHECK(pref_service_);
  return pref_service_->GetBoolean(
      on_device_translation::GetRegisteredFlagPrefName(GetConfig()));
}

void TranslateKitLanguagePackComponentInstallerPolicy::ComponentReady(
    const base::Version& version,
    const base::FilePath& install_dir,
    base::DictValue manifest) {
  if (!IsActiveAndRegistered()) {
    return;
  }
  const std::string path_pref =
      on_device_translation::GetComponentPathPrefName(GetConfig());
  const bool changed = pref_service_->GetFilePath(path_pref) != install_dir;
  pref_service_->SetFilePath(path_pref, install_dir);
  if (changed) {
    pref_service_->CommitPendingWrite();
  }
  if (on_ready_callback_ && IsActiveAndRegistered()) {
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
  pack_states_.clear();
  is_shut_down_ = true;
}

bool TranslateKitLanguagePackComponentManager::IsUninstalling(
    LanguagePackKey key) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const PackState* state = base::FindPtrOrNull(pack_states_, key);
  return state && (state->phase == PackPhase::kUninstalling ||
                   state->uninstall_after_registration);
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
  // Skip `IsComponentRegistered()` while registering or uninstalling because
  // `ComponentUpdateService` still lists packs awaiting deferred unregistration
  // during an update, or already registered ahead of a queued uninstall.
  if (const PackState* existing = base::FindPtrOrNull(pack_states_, key);
      (!existing || (existing->phase == PackPhase::kIdle &&
                     existing->registered_with_cus)) &&
      IsComponentRegistered(cus, key)) {
    if (registered_callback) {
      const bool had_state = existing != nullptr;
      const uint64_t token = existing ? existing->token : 0;
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<Manager> manager, LanguagePackKey key,
                 bool had_state, uint64_t token, RegisteredCallback callback) {
                if (!manager || IsBrowserShuttingDown()) {
                  return;
                }
                const PackState* state =
                    base::FindPtrOrNull(manager->pack_states_, key);
                const bool still_registered =
                    (!state && !had_state) ||
                    (state && state->phase == PackPhase::kIdle &&
                     state->registered_with_cus && state->token == token);
                std::move(callback).Run(
                    still_registered ? RegistrationResult::kAlreadyRegistered
                                     : RegistrationResult::kCancelled);
              },
              weak_ptr_factory_.GetWeakPtr(), key, had_state, token,
              std::move(registered_callback)));
    }
    return;
  }
  const std::string registered_pref =
      on_device_translation::GetRegisteredFlagPrefName(
          on_device_translation::GetLanguagePackComponentConfig(key));
  if (!pref_service->GetBoolean(registered_pref)) {
    base::WeakPtr<Manager> weak = weak_ptr_factory_.GetWeakPtr();
    pref_service->SetBoolean(registered_pref, true);
    pref_service->CommitPendingWrite();
    if (!weak || is_shut_down_ || IsBrowserShuttingDown()) {
      return;
    }
  }
  PackState& state = GetOrCreatePackState(key);
  PackState::PendingRegistration& pending =
      state.pending_registration ? *state.pending_registration
                                 : state.pending_registration.emplace();
  pending.cus = cus;
  pending.pref_service = pref_service;
  if (registered_callback) {
    pending.registered_callbacks.push_back(std::move(registered_callback));
  }
  if (on_ready_callback) {
    pending.on_ready_callback =
        pending.on_ready_callback
            ? pending.on_ready_callback.Then(std::move(on_ready_callback))
            : std::move(on_ready_callback);
  }
  if (state.phase == PackPhase::kIdle) {
    StartRegistration(key, state);
  }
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

  base::WeakPtr<Manager> weak = weak_ptr_factory_.GetWeakPtr();
  pref_service->ClearPref(registered_pref);
  if (!weak || is_shut_down_ || IsBrowserShuttingDown()) {
    return;
  }
  std::vector<RegisteredCallback> cancelled_callbacks =
      BeginUninstall(cus, key);
  if (!weak || is_shut_down_ || IsBrowserShuttingDown()) {
    return;
  }

  // Clear `path_pref` after marking the pack uninstalling so synchronous
  // `PrefChangeRegistrar` observers that immediately re-register queue behind
  // disk deletion.
  pref_service->ClearPref(path_pref);
  if (changed) {
    pref_service->CommitPendingWrite();
  }
  if (!weak || is_shut_down_ || IsBrowserShuttingDown()) {
    return;
  }
  RunCallbacks(std::move(cancelled_callbacks), RegistrationResult::kCancelled,
               []() { return true; });
}

TranslateKitLanguagePackComponentManager::PackState&
TranslateKitLanguagePackComponentManager::GetOrCreatePackState(
    LanguagePackKey key) {
  std::unique_ptr<PackState>& entry = pack_states_[key];
  if (!entry) {
    entry = std::make_unique<PackState>();
  }
  return *entry;
}

scoped_refptr<ComponentInstaller>
TranslateKitLanguagePackComponentManager::MakeInstaller(
    PrefService* pref_service,
    LanguagePackKey key,
    uint64_t token,
    base::RepeatingClosure on_ready_callback,
    base::TaskPriority task_priority) {
  auto policy =
      std::make_unique<TranslateKitLanguagePackComponentInstallerPolicy>(
          pref_service, key, std::move(on_ready_callback));
  CHECK_NE(token, 0u);
  policy->registration_token_ = token;
  policy->manager_ = weak_ptr_factory_.GetWeakPtr();
  policy->manager_task_runner_ = base::SequencedTaskRunner::GetCurrentDefault();
  return base::MakeRefCounted<ComponentInstaller>(
      std::move(policy), /*action_handler=*/nullptr, task_priority);
}

bool TranslateKitLanguagePackComponentManager::IsRegistrationActive(
    LanguagePackKey key,
    uint64_t token) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const PackState* state = base::FindPtrOrNull(pack_states_, key);
  return state && state->phase != PackPhase::kUninstalling &&
         !state->uninstall_after_registration && state->token == token;
}

void TranslateKitLanguagePackComponentManager::StartRegistration(
    LanguagePackKey key,
    PackState& state) {
  CHECK_EQ(state.phase, PackPhase::kIdle);
  PackState::PendingRegistration request =
      std::move(*state.pending_registration);
  state.pending_registration.reset();
  const uint64_t token = ++next_token_;
  state = PackState{
      .phase = PackPhase::kRegistering,
      .token = token,
      .in_flight_cus = request.cus,
      .in_flight_registered_callbacks = std::move(request.registered_callbacks),
  };
  base::WeakPtr<Manager> weak = weak_ptr_factory_.GetWeakPtr();
  const std::string crx_id = GetPackComponentId(key);
  MakeInstaller(request.pref_service, key, token,
                std::move(request.on_ready_callback))
      ->Register(
          base::BindOnce(
              [](base::WeakPtr<Manager> manager, LanguagePackKey key,
                 uint64_t token, const ComponentRegistration& registration) {
                if (!manager || IsBrowserShuttingDown()) {
                  return false;
                }
                DCHECK_CALLED_ON_VALID_SEQUENCE(manager->sequence_checker_);
                PackState* state =
                    base::FindPtrOrNull(manager->pack_states_, key);
                if (!state || state->phase != PackPhase::kRegistering ||
                    state->token != token ||
                    state->uninstall_after_registration) {
                  return false;
                }
                state->registered_with_cus =
                    state->in_flight_cus->RegisterComponent(registration);
                return state->registered_with_cus;
              },
              weak, key, token),
          base::BindOnce(&Manager::OnRegistrationComplete, weak, key, token),
          request.cus->GetRegisteredVersion(crx_id),
          request.cus->GetMaxPreviousProductVersion(crx_id));
}

void TranslateKitLanguagePackComponentManager::OnRegistrationComplete(
    LanguagePackKey key,
    uint64_t token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PackState* state = base::FindPtrOrNull(pack_states_, key);
  if (!state || state->phase != PackPhase::kRegistering ||
      state->token != token) {
    return;
  }
  state->in_flight_cus = nullptr;
  std::vector<RegisteredCallback> callbacks =
      std::exchange(state->in_flight_registered_callbacks, {});
  if (IsBrowserShuttingDown()) {
    *state = PackState{};
    return;
  }
  if (std::exchange(state->uninstall_after_registration, false)) {
    StartDirectUninstall(key);
    return;
  }
  state->phase = PackPhase::kIdle;
  const bool registered = state->registered_with_cus;
  if (!registered) {
    state->token = 0;
  }
  const RegistrationResult result = registered ? RegistrationResult::kRegistered
                                               : RegistrationResult::kCancelled;
  if (RunCallbacks(std::move(callbacks), result, [this, key, token]() {
        return IsRegistrationActive(key, token);
      })) {
    FlushPendingRegistration(key);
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

std::vector<TranslateKitLanguagePackComponentManager::RegisteredCallback>
TranslateKitLanguagePackComponentManager::BeginUninstall(
    ComponentUpdateService* cus,
    LanguagePackKey key) {
  std::vector<RegisteredCallback> cancelled_callbacks;
  PackState& state = GetOrCreatePackState(key);
  for (RegisteredCallback& cb : state.in_flight_registered_callbacks) {
    cancelled_callbacks.push_back(std::move(cb));
  }
  state.in_flight_registered_callbacks.clear();
  if (state.pending_registration) {
    for (RegisteredCallback& cb :
         state.pending_registration->registered_callbacks) {
      cancelled_callbacks.push_back(std::move(cb));
    }
    state.pending_registration.reset();
  }
  if (state.phase == PackPhase::kRegistering && !state.registered_with_cus) {
    state.uninstall_after_registration = true;
  } else if (state.phase != PackPhase::kUninstalling) {
    // Either `kIdle`, or re-entrantly called from `ComponentReady()` after
    // `RegisterComponent()` succeeded during `FinishRegistration()`.
    const uint64_t policy_token =
        std::exchange(state.registered_with_cus, false) ? state.token : 0;
    state = PackState{
        .phase = PackPhase::kUninstalling,
        .token = policy_token,
    };
    base::WeakPtr<Manager> weak = weak_ptr_factory_.GetWeakPtr();
    const std::string crx_id = GetPackComponentId(key);
    if (cus) {
      cus->Cancel(crx_id, update_client::CancelMode::kDeletePartialDownload);
      if (!weak || is_shut_down_) {
        return {};
      }
    }
    const bool unregistered = cus && cus->UnregisterComponent(crx_id);
    if (!weak || is_shut_down_) {
      return {};
    }
    if (!unregistered) {
      StartDirectUninstall(key);
    } else if (policy_token == 0) {
      PackState& current_state = GetOrCreatePackState(key);
      current_state.phase = PackPhase::kIdle;
      current_state.token = 0;
      FlushPendingRegistration(key);
    }
  }
  return cancelled_callbacks;
}

void TranslateKitLanguagePackComponentManager::StartDirectUninstall(
    LanguagePackKey key) {
  PackState& state = GetOrCreatePackState(key);
  state.phase = PackPhase::kUninstalling;
  state.token = ++next_token_;
  state.registered_with_cus = false;
  MakeInstaller(/*pref_service=*/nullptr, key, state.token,
                base::RepeatingClosure(), base::TaskPriority::BEST_EFFORT)
      ->Uninstall();
}

void TranslateKitLanguagePackComponentManager::OnUninstallComplete(
    LanguagePackKey key,
    uint64_t token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  PackState* state = base::FindPtrOrNull(pack_states_, key);
  if (!state || state->token != token) {
    return;
  }
  if (state->phase == PackPhase::kIdle) {
    state->registered_with_cus = false;
    state->token = 0;
    return;
  }
  if (state->phase != PackPhase::kUninstalling) {
    return;
  }
  state->phase = PackPhase::kIdle;
  state->token = 0;
  FlushPendingRegistration(key);
}

bool TranslateKitLanguagePackComponentManager::RunCallbacks(
    std::vector<RegisteredCallback> callbacks,
    RegistrationResult result,
    base::FunctionRef<bool()> is_result_valid) {
  if (is_shut_down_ || IsBrowserShuttingDown()) {
    return false;
  }
  base::WeakPtr<Manager> weak = weak_ptr_factory_.GetWeakPtr();
  for (RegisteredCallback& cb : callbacks) {
    const RegistrationResult effective_result =
        result == RegistrationResult::kCancelled || is_result_valid()
            ? result
            : RegistrationResult::kCancelled;
    std::move(cb).Run(effective_result);
    if (!weak || is_shut_down_ || IsBrowserShuttingDown()) {
      return false;
    }
  }
  return true;
}

void TranslateKitLanguagePackComponentManager::FlushPendingRegistration(
    LanguagePackKey key) {
  PackState* state = base::FindPtrOrNull(pack_states_, key);
  if (!state || state->phase != PackPhase::kIdle ||
      !state->pending_registration) {
    return;
  }
  const PackState::PendingRegistration& pending = *state->pending_registration;
  if (IsBrowserShuttingDown()) {
    state->pending_registration.reset();
    return;
  }
  const std::string registered_pref =
      on_device_translation::GetRegisteredFlagPrefName(
          on_device_translation::GetLanguagePackComponentConfig(key));
  if (!pending.pref_service->GetBoolean(registered_pref)) {
    std::vector<RegisteredCallback> callbacks =
        std::move(state->pending_registration->registered_callbacks);
    state->pending_registration.reset();
    RunCallbacks(std::move(callbacks), RegistrationResult::kCancelled,
                 []() { return true; });
    return;
  }
  if (state->registered_with_cus && IsComponentRegistered(pending.cus, key)) {
    ComponentUpdateService* cus = pending.cus;
    PrefService* pref_service = pending.pref_service;
    const uint64_t token = state->token;
    std::vector<RegisteredCallback> callbacks =
        std::move(state->pending_registration->registered_callbacks);
    state->pending_registration.reset();
    RunCallbacks(std::move(callbacks), RegistrationResult::kAlreadyRegistered,
                 [this, cus, pref_service, &registered_pref, key, token]() {
                   const PackState* current =
                       base::FindPtrOrNull(pack_states_, key);
                   return current && current->phase == PackPhase::kIdle &&
                          current->registered_with_cus &&
                          current->token == token && !IsUninstalling(key) &&
                          pref_service->GetBoolean(registered_pref) &&
                          IsComponentRegistered(cus, key);
                 });
    return;
  }
  StartRegistration(key, *state);
}

}  // namespace component_updater
