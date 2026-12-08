// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/component_updater/screen_ai_component_installer.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/time/time.h"
#include "chrome/browser/screen_ai/pref_names.h"
#include "chrome/browser/screen_ai/screen_ai_install_state.h"
#include "components/component_updater/component_updater_paths.h"
#include "components/component_updater/component_updater_service.h"
#include "components/component_updater/mock_component_updater_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "content/public/test/browser_task_environment.h"
#include "services/screen_ai/public/cpp/utilities.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"

namespace component_updater {
namespace {

using ::testing::_;
using ::testing::Return;
using ::testing::ReturnRef;

class MockOnDemandUpdater : public OnDemandUpdater {
 public:
  MOCK_METHOD(void,
              OnDemandUpdate,
              (const std::string& id, Priority priority, Callback callback),
              (override));
};

class ScreenAIComponentInstallerTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(user_install_dir_.CreateUniqueTempDir());
    ASSERT_TRUE(preinstalled_dir_.CreateUniqueTempDir());
    user_path_override_ = std::make_unique<base::ScopedPathOverride>(
        DIR_COMPONENT_USER, user_install_dir_.GetPath());
    preinstalled_path_override_ = std::make_unique<base::ScopedPathOverride>(
        DIR_COMPONENT_PREINSTALLED, preinstalled_dir_.GetPath());

    screen_ai::ScreenAIInstallState::GetInstance()->ResetForTesting();
    screen_ai::ScreenAIInstallState::SetDeviceCompatibleForTesting(true);
  }

  void TearDown() override {
    screen_ai::ScreenAIInstallState::GetInstance()->ResetForTesting();
  }

  void CreateValidInstalledComponent() {
    base::FilePath version_dir = user_install_dir_.GetPath()
                                     .Append(screen_ai::GetRelativeInstallDir())
                                     .AppendASCII("140.3");
    ASSERT_TRUE(base::CreateDirectory(version_dir));
    ASSERT_TRUE(base::WriteFile(version_dir.AppendASCII("manifest.json"),
                                R"({
      "manifest_version": 2,
      "name": "ScreenAI Library",
      "version": "140.3"
    })"));
  }

  content::BrowserTaskEnvironment env_;
  base::ScopedTempDir user_install_dir_;
  base::ScopedTempDir preinstalled_dir_;
  std::unique_ptr<base::ScopedPathOverride> user_path_override_;
  std::unique_ptr<base::ScopedPathOverride> preinstalled_path_override_;
  testing::NiceMock<MockComponentUpdateService> mock_cus_;
  MockOnDemandUpdater mock_on_demand_updater_;
};

TEST_F(ScreenAIComponentInstallerTest,
       RegisterTriggersOnDemandUpdateWhenNotInstalled) {
  base::RunLoop run_loop;

  EXPECT_CALL(mock_cus_, RegisterComponent(_)).WillOnce(Return(true));
  EXPECT_CALL(mock_cus_, GetOnDemandUpdater())
      .WillOnce(ReturnRef(mock_on_demand_updater_));
  EXPECT_CALL(mock_on_demand_updater_,
              OnDemandUpdate(ScreenAIComponentInstallerPolicy::GetOmahaId(),
                             OnDemandUpdater::Priority::FOREGROUND, _))
      .WillOnce([&](const std::string&, OnDemandUpdater::Priority, Callback) {
        run_loop.Quit();
      });

  RegisterScreenAIComponent(&mock_cus_);
  run_loop.Run();

  EXPECT_EQ(screen_ai::ScreenAIInstallState::GetInstance()->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloading);
  EXPECT_FALSE(
      screen_ai::ScreenAIInstallState::GetInstance()->IsComponentAvailable());
}

TEST_F(ScreenAIComponentInstallerTest,
       RegisterDoesNotTriggerOnDemandUpdateWhenAlreadyInstalled) {
  CreateValidInstalledComponent();

  EXPECT_CALL(mock_cus_, RegisterComponent(_)).WillOnce(Return(true));
  EXPECT_CALL(mock_cus_, GetOnDemandUpdater()).Times(0);
  EXPECT_CALL(mock_on_demand_updater_, OnDemandUpdate(_, _, _)).Times(0);

  RegisterScreenAIComponent(&mock_cus_);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return screen_ai::ScreenAIInstallState::GetInstance()
        ->IsComponentAvailable();
  }));

  EXPECT_EQ(screen_ai::ScreenAIInstallState::GetInstance()->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloaded);
}

TEST_F(ScreenAIComponentInstallerTest, OnDemandUpdateFailureSetsFailedState) {
  base::RunLoop run_loop;
  Callback on_demand_callback;

  EXPECT_CALL(mock_cus_, RegisterComponent(_)).WillOnce(Return(true));
  EXPECT_CALL(mock_cus_, GetOnDemandUpdater())
      .WillOnce(ReturnRef(mock_on_demand_updater_));
  EXPECT_CALL(mock_on_demand_updater_,
              OnDemandUpdate(ScreenAIComponentInstallerPolicy::GetOmahaId(),
                             OnDemandUpdater::Priority::FOREGROUND, _))
      .WillOnce([&](const std::string&, OnDemandUpdater::Priority,
                    Callback callback) {
        on_demand_callback = std::move(callback);
        run_loop.Quit();
      });

  RegisterScreenAIComponent(&mock_cus_);
  run_loop.Run();

  std::move(on_demand_callback).Run(update_client::Error::UPDATE_CHECK_ERROR);

  EXPECT_EQ(screen_ai::ScreenAIInstallState::GetInstance()->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloadFailed);
}

TEST_F(ScreenAIComponentInstallerTest,
       OnDemandUpdateInProgressKeepsDownloadingState) {
  base::RunLoop run_loop;
  Callback on_demand_callback;

  EXPECT_CALL(mock_cus_, RegisterComponent(_)).WillOnce(Return(true));
  EXPECT_CALL(mock_cus_, GetOnDemandUpdater())
      .WillOnce(ReturnRef(mock_on_demand_updater_));
  EXPECT_CALL(mock_on_demand_updater_,
              OnDemandUpdate(ScreenAIComponentInstallerPolicy::GetOmahaId(),
                             OnDemandUpdater::Priority::FOREGROUND, _))
      .WillOnce([&](const std::string&, OnDemandUpdater::Priority,
                    Callback callback) {
        on_demand_callback = std::move(callback);
        run_loop.Quit();
      });

  RegisterScreenAIComponent(&mock_cus_);
  run_loop.Run();

  std::move(on_demand_callback).Run(update_client::Error::UPDATE_IN_PROGRESS);

  EXPECT_EQ(screen_ai::ScreenAIInstallState::GetInstance()->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloading);
}

TEST_F(ScreenAIComponentInstallerTest,
       OnDemandUpdateSuccessWithoutInstallSetsFailedState) {
  base::RunLoop run_loop;
  Callback on_demand_callback;

  EXPECT_CALL(mock_cus_, RegisterComponent(_)).WillOnce(Return(true));
  EXPECT_CALL(mock_cus_, GetOnDemandUpdater())
      .WillOnce(ReturnRef(mock_on_demand_updater_));
  EXPECT_CALL(mock_on_demand_updater_,
              OnDemandUpdate(ScreenAIComponentInstallerPolicy::GetOmahaId(),
                             OnDemandUpdater::Priority::FOREGROUND, _))
      .WillOnce([&](const std::string&, OnDemandUpdater::Priority,
                    Callback callback) {
        on_demand_callback = std::move(callback);
        run_loop.Quit();
      });

  RegisterScreenAIComponent(&mock_cus_);
  run_loop.Run();

  std::move(on_demand_callback).Run(update_client::Error::NONE);

  EXPECT_EQ(screen_ai::ScreenAIInstallState::GetInstance()->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloadFailed);
}

TEST_F(ScreenAIComponentInstallerTest,
       OnDemandUpdateCompletionWhenComponentInstalledKeepsDownloadedState) {
  base::RunLoop run_loop;
  Callback on_demand_callback;

  EXPECT_CALL(mock_cus_, RegisterComponent(_)).WillOnce(Return(true));
  EXPECT_CALL(mock_cus_, GetOnDemandUpdater())
      .WillOnce(ReturnRef(mock_on_demand_updater_));
  EXPECT_CALL(mock_on_demand_updater_,
              OnDemandUpdate(ScreenAIComponentInstallerPolicy::GetOmahaId(),
                             OnDemandUpdater::Priority::FOREGROUND, _))
      .WillOnce([&](const std::string&, OnDemandUpdater::Priority,
                    Callback callback) {
        on_demand_callback = std::move(callback);
        run_loop.Quit();
      });

  RegisterScreenAIComponent(&mock_cus_);
  run_loop.Run();

  // Simulate `ComponentInstaller::Install` posting `ComponentReady` before the
  // `OnDemandUpdate` completion callback runs.
  auto* install_state = screen_ai::ScreenAIInstallState::GetInstance();
  install_state->SetComponentFolder(user_install_dir_.GetPath());
  ASSERT_TRUE(install_state->IsComponentAvailable());
  ASSERT_EQ(install_state->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloaded);

  std::move(on_demand_callback).Run(update_client::Error::NONE);

  EXPECT_EQ(install_state->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloaded);
}

TEST_F(ScreenAIComponentInstallerTest,
       ManageRegistrationStartupDoesNotTriggerOnDemandUpdateWhenNotInstalled) {
  TestingPrefServiceSimple pref_service;
  screen_ai::RegisterLocalStatePrefs(pref_service.registry());
  pref_service.SetTime(prefs::kScreenAILastUsedTimePrefName, base::Time::Now());

  base::RunLoop run_loop;
  EXPECT_CALL(mock_cus_, RegisterComponent(_))
      .WillOnce([&](const ComponentRegistration&) {
        run_loop.Quit();
        return true;
      });
  EXPECT_CALL(mock_cus_, GetOnDemandUpdater()).Times(0);
  EXPECT_CALL(mock_on_demand_updater_, OnDemandUpdate(_, _, _)).Times(0);

  ManageScreenAIComponentRegistration(&mock_cus_, &pref_service);
  run_loop.Run();

  EXPECT_EQ(screen_ai::ScreenAIInstallState::GetInstance()->get_state(),
            screen_ai::ScreenAIInstallState::State::kNotDownloaded);
}

TEST_F(ScreenAIComponentInstallerTest,
       RegisterInTestModeSkipsComponentUpdateService) {
  base::test::ScopedFeatureList feature_list{features::kScreenAITestMode};

  EXPECT_CALL(mock_cus_, RegisterComponent(_)).Times(0);
  EXPECT_CALL(mock_cus_, GetOnDemandUpdater()).Times(0);

  RegisterScreenAIComponent(&mock_cus_);

  EXPECT_EQ(screen_ai::ScreenAIInstallState::GetInstance()->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloading);
}

TEST_F(ScreenAIComponentInstallerTest,
       RegisterWhenAlreadyRegisteredTriggersOnDemandUpdateDirectly) {
  Callback on_demand_callback;
  EXPECT_CALL(mock_cus_, GetComponentIDs())
      .WillOnce(Return(std::vector<std::string>{
          ScreenAIComponentInstallerPolicy::GetOmahaId()}));
  EXPECT_CALL(mock_cus_, RegisterComponent(_)).Times(0);
  EXPECT_CALL(mock_cus_, GetOnDemandUpdater())
      .WillOnce(ReturnRef(mock_on_demand_updater_));
  EXPECT_CALL(mock_on_demand_updater_,
              OnDemandUpdate(ScreenAIComponentInstallerPolicy::GetOmahaId(),
                             OnDemandUpdater::Priority::FOREGROUND, _))
      .WillOnce(
          [&](const std::string&, OnDemandUpdater::Priority,
              Callback callback) { on_demand_callback = std::move(callback); });

  RegisterScreenAIComponent(&mock_cus_);

  EXPECT_EQ(screen_ai::ScreenAIInstallState::GetInstance()->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloading);
  ASSERT_TRUE(on_demand_callback);

  std::move(on_demand_callback).Run(update_client::Error::UPDATE_CHECK_ERROR);
  EXPECT_EQ(screen_ai::ScreenAIInstallState::GetInstance()->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloadFailed);
}

TEST_F(ScreenAIComponentInstallerTest,
       RetryAfterFailureTriggersOnDemandUpdateWithoutReregistering) {
  auto* install_state = screen_ai::ScreenAIInstallState::GetInstance();
  install_state->SetStateForTesting(
      screen_ai::ScreenAIInstallState::State::kDownloadFailed);

  Callback on_demand_callback;
  EXPECT_CALL(mock_cus_, GetComponentIDs())
      .WillOnce(Return(std::vector<std::string>{
          ScreenAIComponentInstallerPolicy::GetOmahaId()}));
  EXPECT_CALL(mock_cus_, RegisterComponent(_)).Times(0);
  EXPECT_CALL(mock_cus_, GetOnDemandUpdater())
      .WillOnce(ReturnRef(mock_on_demand_updater_));
  EXPECT_CALL(mock_on_demand_updater_,
              OnDemandUpdate(ScreenAIComponentInstallerPolicy::GetOmahaId(),
                             OnDemandUpdater::Priority::FOREGROUND, _))
      .WillOnce(
          [&](const std::string&, OnDemandUpdater::Priority,
              Callback callback) { on_demand_callback = std::move(callback); });

  RegisterScreenAIComponent(&mock_cus_);

  EXPECT_EQ(install_state->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloading);
  ASSERT_TRUE(on_demand_callback);

  install_state->SetComponentFolder(user_install_dir_.GetPath());
  std::move(on_demand_callback).Run(update_client::Error::NONE);
  EXPECT_EQ(install_state->get_state(),
            screen_ai::ScreenAIInstallState::State::kDownloaded);
}

TEST_F(ScreenAIComponentInstallerTest,
       ManageRegistrationStartupSkipsReregistrationWhenAlreadyRegistered) {
  TestingPrefServiceSimple pref_service;
  screen_ai::RegisterLocalStatePrefs(pref_service.registry());
  pref_service.SetTime(prefs::kScreenAILastUsedTimePrefName, base::Time::Now());

  EXPECT_CALL(mock_cus_, GetComponentIDs())
      .WillOnce(Return(std::vector<std::string>{
          ScreenAIComponentInstallerPolicy::GetOmahaId()}));
  EXPECT_CALL(mock_cus_, RegisterComponent(_)).Times(0);
  EXPECT_CALL(mock_cus_, GetOnDemandUpdater()).Times(0);
  EXPECT_CALL(mock_on_demand_updater_, OnDemandUpdate(_, _, _)).Times(0);

  ManageScreenAIComponentRegistration(&mock_cus_, &pref_service);

  EXPECT_EQ(screen_ai::ScreenAIInstallState::GetInstance()->get_state(),
            screen_ai::ScreenAIInstallState::State::kNotDownloaded);
}

}  // namespace
}  // namespace component_updater
