// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ON_DEVICE_TRANSLATION_TEST_BROWSER_TEST_INSTALLER_H_
#define CHROME_BROWSER_ON_DEVICE_TRANSLATION_TEST_BROWSER_TEST_INSTALLER_H_

#include <cstddef>
#include <map>
#include <memory>
#include <vector>

#include "base/files/file_path.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/on_device_translation/installer_impl.h"
#include "components/component_updater/component_updater_service.h"
#include "components/on_device_translation/public/language_pack.h"

namespace on_device_translation {

class TranslateKitLibrarySource;

namespace internal {

// Constructed before and destroyed after `OnDeviceTranslationInstallerImpl`,
// which observes `component_updater` until its own destructor runs.
struct FakeComponentUpdaterHolder {
  class FakeComponentUpdateService;

  FakeComponentUpdaterHolder();
  ~FakeComponentUpdaterHolder();

  std::unique_ptr<FakeComponentUpdateService> component_updater;
};

}  // namespace internal

// The production installer for browser tests that run on desktop and on
// Android, with a library source that the test passes in and a fake
// `ComponentUpdateService` in place of network CRX downloads.
//
// Pre-download checks (network, Data Saver, disk space) and progress tracking
// run through production code. The fake `ComponentUpdateService` pre-lists all
// language pack IDs so downloads take the already-registered (startup) path
// rather than `ComponentInstaller::Register()`, which runs an async disk scan
// with `base::Unretained(cus)` that can race test teardown; first-registration
// is covered by `installer_impl_unittest.cc`. Fake language packs come from a
// local directory and work with the mock TranslateKit library: it translates
// "hello" from en to es as "en to es: hello".
//
// The service controllers of a profile observe the installer, so the test must
// destroy them before it destroys the installer.
class BrowserTestInstaller : private internal::FakeComponentUpdaterHolder,
                             public OnDeviceTranslationInstallerImpl {
 public:
  // What a language pack download does.
  enum class LanguagePackBehavior {
    // Installs the fake language pack in a posted task.
    kInstall,
    // Waits for `InstallLanguagePackNow()`.
    kWait,
    // Fails the install with `InstallError::kFailed` in a posted task.
    kFail,
  };

  // Clears the language pack prefs in local state. `language_pack_dir` is
  // where `InstallLanguagePackNow()` writes the fake language packs.
  BrowserTestInstaller(
      std::unique_ptr<TranslateKitLibrarySource> library_source,
      base::FilePath language_pack_dir);
  ~BrowserTestInstaller() override;

  BrowserTestInstaller(const BrowserTestInstaller&) = delete;
  BrowserTestInstaller& operator=(const BrowserTestInstaller&) = delete;

  // OnDeviceTranslationInstallerImpl:
  void InstallLanguagePack(LanguagePackKey language_pack) override;

  void set_language_pack_behavior(LanguagePackBehavior behavior) {
    language_pack_behavior_ = behavior;
  }

  // How often a controller asked for a language pack. A request for a pack
  // whose download already runs counts too.
  size_t install_request_count() const { return install_request_count_; }

  // The language packs that this installer started to download, in order.
  // Downloads blocked by pre-download checks are not in the list.
  const std::vector<LanguagePackKey>& requested_language_packs() const {
    return requested_language_packs_;
  }

  // Writes the fake files of `language_pack` and sets the local state prefs,
  // like the language pack component installer does. Completes any in-progress
  // on-demand update for `language_pack`.
  void InstallLanguagePackNow(LanguagePackKey language_pack);

 private:
  void StartLanguagePackDownload(LanguagePackKey language_pack,
                                 component_updater::Callback callback);
  void FailLanguagePackDownload(LanguagePackKey language_pack);

  const base::FilePath language_pack_dir_;
  LanguagePackBehavior language_pack_behavior_ = LanguagePackBehavior::kInstall;
  size_t install_request_count_ = 0;
  std::vector<LanguagePackKey> requested_language_packs_;
  std::map<LanguagePackKey, component_updater::Callback>
      pending_update_callbacks_;
  base::WeakPtrFactory<BrowserTestInstaller> weak_ptr_factory_{this};
};

}  // namespace on_device_translation

#endif  // CHROME_BROWSER_ON_DEVICE_TRANSLATION_TEST_BROWSER_TEST_INSTALLER_H_
