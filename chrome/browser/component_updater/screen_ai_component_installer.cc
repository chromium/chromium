// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/component_updater/screen_ai_component_installer.h"

#include <stdint.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check_is_test.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/values.h"
#include "base/version.h"
#include "chrome/browser/screen_ai/screen_ai_install_state.h"
#include "components/component_updater/component_updater_service.h"
#include "components/crx_file/id_util.h"
#include "components/update_client/update_client_errors.h"
#include "content/public/browser/browser_thread.h"
#include "crypto/hash.h"
#include "services/screen_ai/public/cpp/utilities.h"
#include "ui/accessibility/accessibility_features.h"

namespace {

using content::BrowserThread;

// The SHA256 of the SubjectPublicKeyInfo used to sign the component.
// The component id is: mfhmdacoffpmifoibamicehhklffanao
constexpr uint8_t kScreenAIPublicKeySHA256[32] = {
    0xc5, 0x7c, 0x30, 0x2e, 0x55, 0xfc, 0x85, 0xe8, 0x10, 0xc8, 0x24,
    0x77, 0xab, 0x55, 0x0d, 0x0e, 0x5a, 0xed, 0x04, 0x7b, 0x1e, 0x16,
    0x86, 0x7c, 0xf0, 0x42, 0x71, 0x85, 0xe4, 0x31, 0x2d, 0xc5};

static_assert(std::size(kScreenAIPublicKeySHA256) == crypto::hash::kSha256Size);

constexpr char kScreenAIManifestName[] = "ScreenAI Library";

}  // namespace

namespace component_updater {

ScreenAIComponentInstallerPolicy::ScreenAIComponentInstallerPolicy() = default;

ScreenAIComponentInstallerPolicy::~ScreenAIComponentInstallerPolicy() = default;

bool ScreenAIComponentInstallerPolicy::
    SupportsGroupPolicyEnabledComponentUpdates() const {
  return true;
}

bool ScreenAIComponentInstallerPolicy::RequiresNetworkEncryption() const {
  // This component is deployed only to the users of assistive technologies.
  // Tracking it reveals personal information about the user.
  return true;
}

update_client::CrxInstaller::Result
ScreenAIComponentInstallerPolicy::OnCustomInstall(
    const base::DictValue& manifest,
    const base::FilePath& install_dir) {
  return update_client::CrxInstaller::Result(update_client::InstallError::NONE);
}

void ScreenAIComponentInstallerPolicy::OnCustomUninstall() {}

void ScreenAIComponentInstallerPolicy::ComponentReady(
    const base::Version& version,
    const base::FilePath& install_dir,
    base::DictValue manifest) {
  VLOG(1) << "Screen AI Component ready, version " << version.GetString()
          << " in " << install_dir.value();

  screen_ai::ScreenAIInstallState::GetInstance()->SetComponentFolder(
      install_dir);
}

bool ScreenAIComponentInstallerPolicy::VerifyInstallation(
    const base::DictValue& manifest,
    const base::FilePath& install_dir) const {
  VLOG(1) << "Verifying Screen AI component in " << install_dir.value();

  base::Version version;
  CHECK(!version.IsValid(), base::NotFatalUntil::M161);

  const base::Value* version_value = manifest.Find("version");
  if (version_value && version_value->is_string()) {
    version = base::Version(version_value->GetString());
  }

  return screen_ai::ScreenAIInstallState::VerifyLibraryVersion(version);
}

base::FilePath ScreenAIComponentInstallerPolicy::GetRelativeInstallDir() const {
  return screen_ai::GetRelativeInstallDir();
}

// static
std::string ScreenAIComponentInstallerPolicy::GetOmahaId() {
  return crx_file::id_util::GenerateIdFromHash(kScreenAIPublicKeySHA256);
}

void ScreenAIComponentInstallerPolicy::GetHash(
    std::vector<uint8_t>* hash) const {
  hash->assign_range(kScreenAIPublicKeySHA256);
}

std::string ScreenAIComponentInstallerPolicy::GetName() const {
  return kScreenAIManifestName;
}

update_client::InstallerAttributes
ScreenAIComponentInstallerPolicy::GetInstallerAttributes() const {
  return update_client::InstallerAttributes();
}

// static
void ScreenAIComponentInstallerPolicy::DeleteComponent() {
  base::DeletePathRecursively(screen_ai::GetComponentDir());
}

// static
void ScreenAIComponentInstallerPolicy::UpdateComponentOnDemand(
    ComponentUpdateService* cus) {
  cus->GetOnDemandUpdater().OnDemandUpdate(
      GetOmahaId(), OnDemandUpdater::Priority::FOREGROUND,
      base::BindOnce([](update_client::Error error) {
        if (error == update_client::Error::UPDATE_IN_PROGRESS) {
          return;
        }
        if (error != update_client::Error::NONE) {
          VLOG(1) << "On demand update of the Screen AI component "
                     "failed with error: "
                  << std::to_underlying(error);
        }

        // `OnDemandUpdate` returns `Error::NONE` whenever the HTTP update check
        // succeeds, even if Omaha returned "noupdate" or the subsequent CRX
        // download, unpacking, or verification failed. On a successful install,
        // `ComponentInstaller::Install` posts `ComponentReady` to the UI thread
        // before this callback runs, so `IsComponentAvailable()` is already
        // true. Checking `!IsComponentAvailable()` here handles all update and
        // install failure modes in a single place once the update attempt (and
        // any Omaha error ping) finishes.
        auto* install_state = screen_ai::ScreenAIInstallState::GetInstance();
        if (!install_state->IsComponentAvailable()) {
          install_state->SetState(
              screen_ai::ScreenAIInstallState::State::kDownloadFailed);
        }
      }));
}

namespace {

void RegisterScreenAIComponentInternal(ComponentUpdateService* cus,
                                       bool on_demand) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);

  auto* install_state = screen_ai::ScreenAIInstallState::GetInstance();
  if (!install_state->MayTryDownload()) {
    return;
  }

  if (on_demand) {
    // Setting state to downloading prevents duplicate on-demand registrations.
    install_state->SetState(
        screen_ai::ScreenAIInstallState::State::kDownloading);
  }

  // In test mode, tests inject a local library binary via `SetComponentFolder`
  // and run with `--disable-component-update`. Skip `ComponentUpdateService`
  // registration so `OnDemandUpdate` does not immediately fail with
  // `UPDATE_DISABLED` and overwrite the state with `kDownloadFailed`.
  if (features::IsScreenAITestModeEnabled()) {
    CHECK_IS_TEST();
    return;
  }

  // If the component is already registered (e.g., passively at startup or by a
  // prior failed download attempt), avoid redundant re-registration and disk
  // scans, and prevent an in-flight scan from overwriting a concurrent
  // background install's version with 0.0.0.0.
  if (std::ranges::contains(cus->GetComponentIDs(),
                            ScreenAIComponentInstallerPolicy::GetOmahaId())) {
    if (on_demand) {
      ScreenAIComponentInstallerPolicy::UpdateComponentOnDemand(cus);
    }
    return;
  }

  base::OnceClosure callback;
  if (on_demand) {
    callback = base::BindOnce(
        [](ComponentUpdateService* cus) {
          if (!screen_ai::ScreenAIInstallState::GetInstance()
                   ->IsComponentAvailable()) {
            ScreenAIComponentInstallerPolicy::UpdateComponentOnDemand(cus);
          }
        },
        base::Unretained(cus));
  }

  auto installer = base::MakeRefCounted<ComponentInstaller>(
      std::make_unique<ScreenAIComponentInstallerPolicy>());
  installer->Register(cus, std::move(callback));
}

}  // namespace

void ManageScreenAIComponentRegistration(ComponentUpdateService* cus,
                                         PrefService* local_state) {
  if (screen_ai::ScreenAIInstallState::ShouldInstall(local_state)) {
    RegisterScreenAIComponentInternal(cus, /*on_demand=*/false);
    return;
  }

  // Clean up.
  if (base::PathExists(screen_ai::GetComponentDir())) {
    ScreenAIComponentInstallerPolicy::DeleteComponent();
  }
}

void RegisterScreenAIComponent(ComponentUpdateService* cus) {
  RegisterScreenAIComponentInternal(cus, /*on_demand=*/true);
}

}  // namespace component_updater
