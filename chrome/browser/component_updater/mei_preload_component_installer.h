// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_COMPONENT_UPDATER_MEI_PRELOAD_COMPONENT_INSTALLER_H_
#define CHROME_BROWSER_COMPONENT_UPDATER_MEI_PRELOAD_COMPONENT_INSTALLER_H_

#include <stdint.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/values.h"
#include "components/component_updater/component_installer.h"

class MediaEngagementPreloadedList;

namespace base {
class FilePath;
class SequencedTaskRunner;
}  // namespace base

namespace component_updater {

class ComponentUpdateService;

class MediaEngagementPreloadComponentInstallerPolicy
    : public ComponentInstallerPolicy {
 public:
  MediaEngagementPreloadComponentInstallerPolicy(
      base::WeakPtr<MediaEngagementPreloadedList> preloaded_list,
      base::OnceClosure on_load_closure);
  MediaEngagementPreloadComponentInstallerPolicy(
      const MediaEngagementPreloadComponentInstallerPolicy&) = delete;
  MediaEngagementPreloadComponentInstallerPolicy& operator=(
      const MediaEngagementPreloadComponentInstallerPolicy&) = delete;
  ~MediaEngagementPreloadComponentInstallerPolicy() override;

 private:
  // The following methods override ComponentInstallerPolicy.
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
  void GetHash(std::vector<uint8_t>* hash) const override;
  std::string GetName() const override;
  update_client::InstallerAttributes GetInstallerAttributes() const override;

  static base::FilePath GetInstalledPath(const base::FilePath& base);

  // The preloaded list to populate when component data is ready.
  const base::WeakPtr<MediaEngagementPreloadedList> preloaded_list_;

  // Called when the data is loaded into the preloaded list. Must be safe to
  // destroy on any sequence because ComponentInstaller is RefCountedThreadSafe.
  base::OnceClosure on_load_closure_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Sequenced runner used to read and parse component updates off the calling
  // sequence in installation order.
  const scoped_refptr<base::SequencedTaskRunner> loading_task_runner_;

  SEQUENCE_CHECKER(sequence_checker_);
};

// Call once during startup to make the component update service aware of
// the MEI Preload component.
void RegisterMediaEngagementPreloadComponent(ComponentUpdateService* cus,
                                             base::OnceClosure on_load);

}  // namespace component_updater

#endif  // CHROME_BROWSER_COMPONENT_UPDATER_MEI_PRELOAD_COMPONENT_INSTALLER_H_
