// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>

#include "base/scoped_observation.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/ui/webui/help/version_updater.h"
#include "chrome/browser/upgrade_detector/build_state.h"
#include "chrome/browser/upgrade_detector/build_state_observer.h"
#include "chrome/browser/upgrade_detector/upgrade_detector.h"

namespace {

// Bare bones implementation just checks if a new version is ready.
class VersionUpdaterBasic : public VersionUpdater, public BuildStateObserver {
 public:
  VersionUpdaterBasic() {
    build_state_observation_.Observe(g_browser_process->GetBuildState());
  }
  VersionUpdaterBasic(const VersionUpdaterBasic&) = delete;
  VersionUpdaterBasic& operator=(const VersionUpdaterBasic&) = delete;
  ~VersionUpdaterBasic() override = default;

  // VersionUpdater implementation.
  void CheckForUpdate(StatusCallback callback, PromoteCallback) override {
    callback_ = std::move(callback);
    ReportStatus();
  }

  // BuildStateObserver implementation.
  void OnUpdate(const BuildState* build_state) override {
    if (callback_) {
      ReportStatus();
    }
  }

 private:
  void ReportStatus() {
    // The upgrade detector delays its notification after a new version is
    // installed, so also consult the build state directly. This lets the
    // relaunch button appear as soon as a new version is found on disk.
    const bool update_ready =
        UpgradeDetector::GetInstance()->is_upgrade_available() ||
        g_browser_process->GetBuildState()->update_type() !=
            BuildState::UpdateType::kNone;
    callback_.Run(update_ready ? NEARLY_UPDATED : DISABLED, 0, false, false,
                  std::string(), 0, std::u16string());
  }

  StatusCallback callback_;
  base::ScopedObservation<BuildState, BuildStateObserver>
      build_state_observation_{this};
};

}  // namespace

std::unique_ptr<VersionUpdater> VersionUpdater::Create(
    content::WebContents* web_contents) {
  return std::make_unique<VersionUpdaterBasic>();
}
