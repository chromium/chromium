// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_COMPONENT_UPDATER_PLATFORM_RUNTIME_COMPONENT_INSTALLER_H_
#define CHROME_BROWSER_COMPONENT_UPDATER_PLATFORM_RUNTIME_COMPONENT_INSTALLER_H_

#include <stdint.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/component_updater/install_product_component.h"
#include "components/component_updater/component_installer.h"
#include "components/component_updater/component_updater_service.h"

class PrefRegistrySimple;
class PrefService;

namespace base {
class Version;
}  // namespace base

namespace component_updater {

// Local state preference storing the release/build timestamp of the currently
// installed Platform Runtime component.
inline constexpr char kPlatformRuntimeLastReleaseTime[] =
    "platform_runtime.last_release_time";
inline constexpr char kPlatformRuntimeLastInstalledVersion[] =
    "platform_runtime.last_installed_version";

// These values are persisted to UMA logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(PlatformRuntimeInstallTrigger)
enum class PlatformRuntimeInstallTrigger {
  kMissing = 0,
  kStale = 1,
  kBackground = 2,
  // On startup because the only available copy is the one bundled with the
  // Chrome installer.
  kPreinstalled = 3,
  kMaxValue = kPreinstalled,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PlatformRuntimeInstallTrigger)

BASE_DECLARE_FEATURE(kEnablePlatformRuntimeComponent);

#if BUILDFLAG(IS_WIN)
// Legacy alias for ProductComponentInstallerDelegate.
using PlatformRuntimeInstallerDelegate = ProductComponentInstallerDelegate;
#endif  // BUILDFLAG(IS_WIN)

class PlatformRuntimeComponentInstallerPolicy
    : public ComponentInstallerPolicy {
 public:
  PlatformRuntimeComponentInstallerPolicy();
  ~PlatformRuntimeComponentInstallerPolicy() override;
#if BUILDFLAG(IS_WIN)
  explicit PlatformRuntimeComponentInstallerPolicy(
      std::unique_ptr<PlatformRuntimeInstallerDelegate> delegate);
#endif
  PlatformRuntimeComponentInstallerPolicy(
      const PlatformRuntimeComponentInstallerPolicy&) = delete;
  PlatformRuntimeComponentInstallerPolicy& operator=(
      const PlatformRuntimeComponentInstallerPolicy&) = delete;

  static void RegisterPrefs(PrefRegistrySimple* registry);

  static void UpdateOnDemand(ComponentUpdateService* cus,
                             const std::string& id,
                             OnDemandUpdater::Priority priority);

  bool ShouldTriggerInstallOrUpdate(ComponentUpdateService* cus,
                                    PrefService* local_state,
                                    const std::string& crx_id);

  void ComponentReadyForTesting(const base::Version& version,
                                const base::FilePath& install_dir,
                                base::DictValue manifest) {
    ComponentReady(version, install_dir, std::move(manifest));
  }

  update_client::CrxInstaller::Result OnCustomInstallForTesting(
      const base::DictValue& manifest,
      const base::FilePath& install_dir) {
    return OnCustomInstall(manifest, install_dir);
  }

  bool VerifyInstallationForTesting(const base::DictValue& manifest,
                                    const base::FilePath& install_dir) const {
    return VerifyInstallation(manifest, install_dir);
  }

  void SetInstallTrigger(PlatformRuntimeInstallTrigger trigger) {
    install_trigger_ = trigger;
  }

  // Returns the path of the library to load for the component `version`
  // registered at `install_dir`, or an empty path if there is none. Performs
  // blocking I/O.
  static base::FilePath GetLibraryPathForTesting(
      const base::Version& version,
      const base::FilePath& install_dir);

#if BUILDFLAG(IS_WIN)
  // Returns the path of the latest component-updater-installed library in the
  // executable directory, or an empty path if none is present. Performs
  // blocking I/O.
  static base::FilePath FindInstalledLibraryPathForTesting();
#endif  // BUILDFLAG(IS_WIN)

  // ComponentInstallerPolicy overrides:
  void GetHash(std::vector<uint8_t>* hash) const override;

 private:
  // ComponentInstallerPolicy overrides:
  bool SupportsGroupPolicyEnabledComponentUpdates() const override;
  bool RequiresNetworkEncryption() const override;
  update_client::CrxInstaller::Result OnCustomInstall(
      const base::DictValue& manifest,
      const base::FilePath& install_dir) override;
  void OnCustomUninstall() override;
  bool VerifyInstallation(const base::DictValue& manifest,
                          const base::FilePath& install_dir) const override;
  void ComponentReady(const base::Version& version,
                      const base::FilePath& install_dir,
                      base::DictValue manifest) override;
  base::FilePath GetRelativeInstallDir() const override;
  std::string GetName() const override;
  update_client::InstallerAttributes GetInstallerAttributes() const override;

  PlatformRuntimeInstallTrigger install_trigger_ =
      PlatformRuntimeInstallTrigger::kBackground;

  // True if the component registered last was the copy bundled with the Chrome
  // installer rather than a copy installed by the component updater.
  bool is_preinstalled_ = false;

#if BUILDFLAG(IS_WIN)
  std::unique_ptr<PlatformRuntimeInstallerDelegate> installer_delegate_;
#endif
};

// Asynchronously searches for an already-installed Platform Runtime library and
// notifies PlatformRuntimeHost if found. No-op when the feature is disabled or
// on unsupported builds.
void MaybeLoadInstalledPlatformRuntimeComponent();

void MaybeRegisterPlatformRuntimeComponent(ComponentUpdateService* cus);

}  // namespace component_updater

#endif  // CHROME_BROWSER_COMPONENT_UPDATER_PLATFORM_RUNTIME_COMPONENT_INSTALLER_H_
