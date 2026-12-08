// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <vector>

#include "base/test/mock_callback.h"
#include "base/version.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/ui/webui/help/version_updater.h"
#include "chrome/browser/upgrade_detector/build_state.h"
#include "components/version_info/version_info.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;

class VersionUpdaterBasicTest : public testing::Test {
 protected:
  void TearDown() override { SetUpdate(BuildState::UpdateType::kNone); }

  static void SetUpdate(BuildState::UpdateType update_type) {
    base::Version version;
    if (update_type != BuildState::UpdateType::kNone) {
      std::vector<uint32_t> components =
          version_info::GetVersion().components();
      ++components[3];
      version = base::Version(components);
    }
    g_browser_process->GetBuildState()->SetUpdate(update_type, version,
                                                  std::nullopt);
  }

  content::BrowserTaskEnvironment task_environment_;
};

// A new version installed on disk is reported as soon as the build state
// learns of it, both on a fresh check and to a page that is already open.
TEST_F(VersionUpdaterBasicTest, ReportsInstalledUpdate) {
  base::MockCallback<VersionUpdater::StatusCallback> callback;
  std::unique_ptr<VersionUpdater> updater = VersionUpdater::Create(nullptr);

  EXPECT_CALL(callback, Run(VersionUpdater::DISABLED, _, _, _, _, _, _));
  updater->CheckForUpdate(callback.Get(), VersionUpdater::PromoteCallback());
  testing::Mock::VerifyAndClearExpectations(&callback);

  EXPECT_CALL(callback, Run(VersionUpdater::NEARLY_UPDATED, _, _, _, _, _, _));
  SetUpdate(BuildState::UpdateType::kNormalUpdate);
  testing::Mock::VerifyAndClearExpectations(&callback);

  EXPECT_CALL(callback, Run(VersionUpdater::NEARLY_UPDATED, _, _, _, _, _, _));
  updater->CheckForUpdate(callback.Get(), VersionUpdater::PromoteCallback());
  testing::Mock::VerifyAndClearExpectations(&callback);

  EXPECT_CALL(callback, Run(VersionUpdater::DISABLED, _, _, _, _, _, _));
  SetUpdate(BuildState::UpdateType::kNone);
}

// A build state change before the first check reports nothing, and the
// check that follows sees the update.
TEST_F(VersionUpdaterBasicTest, UpdateBeforeCheck) {
  base::MockCallback<VersionUpdater::StatusCallback> callback;
  std::unique_ptr<VersionUpdater> updater = VersionUpdater::Create(nullptr);

  SetUpdate(BuildState::UpdateType::kNormalUpdate);

  EXPECT_CALL(callback, Run(VersionUpdater::NEARLY_UPDATED, _, _, _, _, _, _));
  updater->CheckForUpdate(callback.Get(), VersionUpdater::PromoteCallback());
}
