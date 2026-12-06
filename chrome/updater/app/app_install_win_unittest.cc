// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <windows.h>

#include <shlobj.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/test_reg_util_win.h"
#include "base/time/time.h"
#include "base/version.h"
#include "base/win/registry.h"
#include "chrome/updater/app/app_install_progress.h"
#include "chrome/updater/app/app_install_win_internal.h"
#include "chrome/updater/branded_constants.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/update_service.h"
#include "chrome/updater/updater_scope.h"
#include "chrome/updater/util/win_util.h"
#include "chrome/updater/win/ui/l10n_util.h"
#include "chrome/updater/win/ui/resources/updater_installer_strings.h"
#include "chrome/updater/win/win_constants.h"
#include "components/update_client/update_client_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace updater {
namespace {

using ::testing::_;
using ::testing::Field;
using ::testing::StrictMock;

class MockAppInstallProgress : public AppInstallProgress {
 public:
  MOCK_METHOD(void, OnCheckingForUpdate, (), (override));
  MOCK_METHOD(void,
              OnUpdateAvailable,
              (const std::string& app_id,
               const std::u16string& app_name,
               const base::Version& version),
              (override));
  MOCK_METHOD(void,
              OnWaitingToDownload,
              (const std::string& app_id, const std::u16string& app_name),
              (override));
  MOCK_METHOD(void,
              OnDownloading,
              (const std::string& app_id,
               const std::u16string& app_name,
               std::optional<base::TimeDelta> time_remaining,
               int pos),
              (override));
  MOCK_METHOD(void,
              OnWaitingRetryDownload,
              (const std::string& app_id,
               const std::u16string& app_name,
               base::Time next_retry_time),
              (override));
  MOCK_METHOD(void,
              OnWaitingToInstall,
              (const std::string& app_id, const std::u16string& app_name),
              (override));
  MOCK_METHOD(void,
              OnInstalling,
              (const std::string& app_id,
               const std::u16string& app_name,
               std::optional<base::TimeDelta> time_remaining,
               int pos),
              (override));
  MOCK_METHOD(void, OnPause, (), (override));
  MOCK_METHOD(void,
              OnComplete,
              (const ObserverCompletionInfo& observer_info),
              (override));
};

ObserverCompletionInfo MakeCompletionInfo(const std::u16string& text) {
  return {.completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
          .completion_text = text};
}

}  // namespace

class AppInstallProgressForwarderTest : public ::testing::Test {
 protected:
  // Matching a `const std::u16string&` argument against a `u""` literal needs
  // an explicit `std::u16string`: gmock only has a literal shortcut for
  // `std::string`.
  const std::string app_id_ = "app";
  const std::u16string app_name_ = u"App";
};

TEST_F(AppInstallProgressForwarderTest, ForwardsToTarget) {
  StrictMock<MockAppInstallProgress> target;
  AppInstallProgressForwarder forwarder;
  forwarder.SetTarget(&target);

  EXPECT_CALL(target, OnCheckingForUpdate());
  forwarder.OnCheckingForUpdate();

  EXPECT_CALL(target, OnDownloading(app_id_, app_name_, _, 42));
  forwarder.OnDownloading(app_id_, app_name_, std::nullopt, 42);
}

TEST_F(AppInstallProgressForwarderTest, DropsCallsWithoutTargetUntilSet) {
  StrictMock<MockAppInstallProgress> target;
  AppInstallProgressForwarder forwarder;

  // Nothing to forward to yet: the call is remembered, not dropped for good.
  forwarder.OnComplete(MakeCompletionInfo(u"done"));

  EXPECT_CALL(target, OnComplete(Field(&ObserverCompletionInfo::completion_text,
                                       u"done")));
  forwarder.SetTarget(&target);
}

// A UI which takes over after the install completed must show the completion
// state, since no further notifications arrive.
TEST_F(AppInstallProgressForwarderTest, ReplaysCompletionToNewTarget) {
  StrictMock<MockAppInstallProgress> first;
  StrictMock<MockAppInstallProgress> second;
  AppInstallProgressForwarder forwarder;
  forwarder.SetTarget(&first);

  EXPECT_CALL(first, OnInstalling(app_id_, app_name_, _, 70));
  EXPECT_CALL(first, OnComplete(Field(&ObserverCompletionInfo::completion_text,
                                      u"done")));
  forwarder.OnInstalling(app_id_, app_name_, std::nullopt, 70);
  forwarder.OnComplete(MakeCompletionInfo(u"done"));

  // Only the most recent call is replayed.
  EXPECT_CALL(second, OnComplete(Field(&ObserverCompletionInfo::completion_text,
                                       u"done")));
  forwarder.SetTarget(&second);

  // Later calls go to the new target only.
  EXPECT_CALL(second, OnPause());
  forwarder.OnPause();
}

// A UI which takes over mid-install shows the current progress instead of its
// initial state.
TEST_F(AppInstallProgressForwarderTest, ReplaysProgressToNewTarget) {
  StrictMock<MockAppInstallProgress> first;
  StrictMock<MockAppInstallProgress> second;
  AppInstallProgressForwarder forwarder;
  forwarder.SetTarget(&first);

  EXPECT_CALL(first, OnCheckingForUpdate());
  EXPECT_CALL(first, OnDownloading(app_id_, app_name_, _, 25));
  forwarder.OnCheckingForUpdate();
  forwarder.OnDownloading(app_id_, app_name_, base::Seconds(10), 25);

  EXPECT_CALL(
      second,
      OnDownloading(app_id_, app_name_,
                    std::optional<base::TimeDelta>(base::Seconds(10)), 25));
  forwarder.SetTarget(&second);
}

TEST_F(AppInstallProgressForwarderTest, NullTargetDropsCalls) {
  StrictMock<MockAppInstallProgress> target;
  AppInstallProgressForwarder forwarder;
  forwarder.SetTarget(&target);

  EXPECT_CALL(target, OnCheckingForUpdate());
  forwarder.OnCheckingForUpdate();

  forwarder.SetTarget(nullptr);
  forwarder.OnPause();
}

namespace {

struct AppInstallWinHandleInstallResultTestCase {
  const std::string name;
  const UpdateService::UpdateState::State state;
  const bool is_app_installed = false;
  const UpdateService::ErrorCategory error_category =
      UpdateService::ErrorCategory::kNone;
  const int error_code = 0;
  const int extra_code1 = 0;
  const std::string installer_text;
  const std::string installer_cmd_line;
  const std::wstring lang;
  const CompletionCodes expected_completion_code;
  const std::u16string expected_completion_text;
  const AppCompletionInfo expected_app_info;
  const int expected_exit_code = kErrorOk;
};

class AppInstallWinHandleInstallResultTest
    : public ::testing::TestWithParam<
          AppInstallWinHandleInstallResultTestCase> {};

// Returns the name of the test case in `info`.
std::string TestCaseName(
    const ::testing::TestParamInfo<AppInstallWinHandleInstallResultTestCase>&
        info) {
  return info.param.name;
}

// Returns test cases in which the install succeeds with each reboot code, with
// and without a launch command.
std::vector<AppInstallWinHandleInstallResultTestCase> MakeRebootTestCases() {
  struct RebootCode {
    std::string_view name;
    int error_code;
  };
  static constexpr auto kRebootCodes = std::to_array<RebootCode>({
      {"RebootInitiated", ERROR_SUCCESS_REBOOT_INITIATED},
      {"RebootRequired", ERROR_SUCCESS_REBOOT_REQUIRED},
      {"RestartRequired", ERROR_SUCCESS_RESTART_REQUIRED},
  });
  std::vector<AppInstallWinHandleInstallResultTestCase> test_cases;
  for (const auto& [name, error_code] : kRebootCodes) {
    for (const bool has_launch_command : {false, true}) {
      const std::string launch_command = has_launch_command ? "launch.exe" : "";
      test_cases.push_back(
          {.name = base::StrCat(
               {name, has_launch_command ? "WithLaunchCommand" : ""}),
           .state = UpdateService::UpdateState::State::kUpdated,
           .error_code = error_code,
           .installer_cmd_line = launch_command,
           .expected_completion_code = CompletionCodes::COMPLETION_CODE_SUCCESS,
           .expected_completion_text = base::WideToUTF16(
               GetLocalizedString(IDS_BUNDLE_INSTALLED_SUCCESSFULLY_BASE)),
           // The reboot code decides the completion code, with or without a
           // launch command.
           .expected_app_info = {
               .app_id = "test1",
               .completion_code =
                   CompletionCodes::COMPLETION_CODE_REBOOT_NOTICE_ONLY,
               .error_code = error_code,
               .post_install_launch_command_line = launch_command}});
    }
  }
  return test_cases;
}

}  // namespace

INSTANTIATE_TEST_SUITE_P(
    AppInstallWinHandleInstallResultTestCases,
    AppInstallWinHandleInstallResultTest,
    ::testing::ValuesIn(std::vector<AppInstallWinHandleInstallResultTestCase>{
        {.name = "Updated",
         .state = UpdateService::UpdateState::State::kUpdated,
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_SUCCESS,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_BUNDLE_INSTALLED_SUCCESSFULLY_BASE)),
         .expected_app_info = {.app_id = "test1"}},
        {.name = "UpdatedWithLaunchCommand",
         .state = UpdateService::UpdateState::State::kUpdated,
         .installer_cmd_line = "launch.exe",
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_SUCCESS,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_BUNDLE_INSTALLED_SUCCESSFULLY_BASE)),
         .expected_app_info =
             {.app_id = "test1",
              .completion_code = CompletionCodes::
                  COMPLETION_CODE_EXIT_SILENTLY_ON_LAUNCH_COMMAND,
              .post_install_launch_command_line = "launch.exe"}},
        {.name = "NoUpdate",
         .state = UpdateService::UpdateState::State::kNoUpdate,
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text =
             base::WideToUTF16(GetLocalizedString(IDS_NO_UPDATE_RESPONSE_BASE)),
         .expected_app_info = {.app_id = "test1",
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = GOOPDATE_E_NO_UPDATE_RESPONSE,
                               .is_noupdate = true},
         .expected_exit_code = GOOPDATE_E_NO_UPDATE_RESPONSE},
        // A no-update result reports nothing from the installer.
        {.name = "NoUpdateWithInstallerResult",
         .state = UpdateService::UpdateState::State::kNoUpdate,
         .extra_code1 = 5,
         .installer_text = "Installer text",
         .installer_cmd_line = "launch.exe",
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text =
             base::WideToUTF16(GetLocalizedString(IDS_NO_UPDATE_RESPONSE_BASE)),
         .expected_app_info = {.app_id = "test1",
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = GOOPDATE_E_NO_UPDATE_RESPONSE,
                               .is_noupdate = true},
         .expected_exit_code = GOOPDATE_E_NO_UPDATE_RESPONSE},
        // A no-update result for an installed app has no error code, so the
        // install exits with `kErrorOk`.
        {.name = "NoUpdateAppInstalled",
         .state = UpdateService::UpdateState::State::kNoUpdate,
         .is_app_installed = true,
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text =
             base::WideToUTF16(GetLocalizedString(IDS_NO_UPDATE_RESPONSE_BASE)),
         .expected_app_info = {.app_id = "test1",
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_SUCCESS,
                               .error_code = kErrorOk,
                               .is_noupdate = true},
         .expected_exit_code = kErrorOk},
        {.name = "UpdateError",
         .state = UpdateService::UpdateState::State::kUpdateError,
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_INSTALL_UPDATER_FAILED_BASE)),
         .expected_app_info = {.app_id = "test1",
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = kErrorNoErrorCode},
         .expected_exit_code = kErrorNoErrorCode},
        // A failed install with no error code gets `COMPLETION_CODE_ERROR`, so
        // its launch command doesn't run.
        {.name = "UpdateErrorWithLaunchCommand",
         .state = UpdateService::UpdateState::State::kUpdateError,
         .installer_cmd_line = "launch.exe",
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_INSTALL_UPDATER_FAILED_BASE)),
         .expected_app_info =
             {.app_id = "test1",
              .completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
              .error_code = kErrorNoErrorCode,
              .post_install_launch_command_line = "launch.exe"},
         .expected_exit_code = kErrorNoErrorCode},
        {.name = "ServiceErrorCanceled",
         .state = UpdateService::UpdateState::State::kUpdateError,
         .error_category = UpdateService::ErrorCategory::kService,
         .error_code =
             std::to_underlying(update_client::ServiceError::CANCELLED),
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_SERVICE_ERROR_CANCELLED_BASE)),
         .expected_app_info = {.app_id = "test1",
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = std::to_underlying(
                                   update_client::ServiceError::CANCELLED),
                               .is_canceled = true},
         .expected_exit_code =
             std::to_underlying(update_client::ServiceError::CANCELLED)},
        {.name = "ServiceErrorUpdateDisabled",
         .state = UpdateService::UpdateState::State::kUpdateError,
         .error_category = UpdateService::ErrorCategory::kService,
         .error_code =
             std::to_underlying(update_client::ServiceError::UPDATE_DISABLED),
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_INSTALL_UPDATER_FAILED_BASE)),
         .expected_app_info =
             {.app_id = "test1",
              .completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
              .error_code = std::to_underlying(
                  update_client::ServiceError::UPDATE_DISABLED)},
         .expected_exit_code =
             std::to_underlying(update_client::ServiceError::UPDATE_DISABLED)},
        {.name = "UpdateCheckErrorWithCanceledCode",
         .state = UpdateService::UpdateState::State::kUpdateError,
         .error_category = UpdateService::ErrorCategory::kUpdateCheck,
         .error_code =
             std::to_underlying(update_client::ServiceError::CANCELLED),
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_INSTALL_UPDATER_FAILED_BASE)),
         .expected_app_info = {.app_id = "test1",
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = std::to_underlying(
                                   update_client::ServiceError::CANCELLED)},
         .expected_exit_code =
             std::to_underlying(update_client::ServiceError::CANCELLED)},
        {.name = "InstallerErrorWithCanceledCode",
         .state = UpdateService::UpdateState::State::kUpdateError,
         .error_category = UpdateService::ErrorCategory::kInstaller,
         .error_code =
             std::to_underlying(update_client::ServiceError::CANCELLED),
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_INSTALL_UPDATER_FAILED_BASE)),
         .expected_app_info = {.app_id = "test1",
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = std::to_underlying(
                                   update_client::ServiceError::CANCELLED)},
         .expected_exit_code =
             std::to_underlying(update_client::ServiceError::CANCELLED)},
        // An update server response for an unsupported OS reports the same
        // code as an offline install for an unsupported OS.
        {.name = "UpdateCheckOsNotSupported",
         .state = UpdateService::UpdateState::State::kUpdateError,
         .error_category = UpdateService::ErrorCategory::kUpdateCheck,
         .error_code =
             std::to_underlying(update_client::ProtocolError::OS_NOT_SUPPORTED),
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_INSTALL_UPDATER_FAILED_BASE)),
         .expected_app_info = {.app_id = "test1",
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = GOOPDATE_E_OS_NOT_SUPPORTED},
         .expected_exit_code = GOOPDATE_E_OS_NOT_SUPPORTED},
        // An installer error that happens to use the same code keeps its code.
        {.name = "InstallerErrorWithOsNotSupportedCode",
         .state = UpdateService::UpdateState::State::kUpdateError,
         .error_category = UpdateService::ErrorCategory::kInstaller,
         .error_code =
             std::to_underlying(update_client::ProtocolError::OS_NOT_SUPPORTED),
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_INSTALL_UPDATER_FAILED_BASE)),
         .expected_app_info =
             {.app_id = "test1",
              .completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
              .error_code = std::to_underlying(
                  update_client::ProtocolError::OS_NOT_SUPPORTED)},
         .expected_exit_code = std::to_underlying(
             update_client::ProtocolError::OS_NOT_SUPPORTED)},
        {.name = "InstallerError",
         .state = UpdateService::UpdateState::State::kUpdateError,
         .error_category = UpdateService::ErrorCategory::kInstaller,
         .error_code = 1603,
         .extra_code1 = 5,
         .installer_text = "Installer error",
         .installer_cmd_line = "launch.exe",
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_INSTALL_UPDATER_FAILED_BASE)),
         .expected_app_info =
             {.app_id = "test1",
              .completion_message = u"Installer error",
              .completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
              .error_code = 1603,
              .extra_code1 = 5,
              .post_install_launch_command_line = "launch.exe"},
         .expected_exit_code = 1603},
        {.name = "UpdateErrorWithHresult",
         .state = UpdateService::UpdateState::State::kUpdateError,
         .error_category = UpdateService::ErrorCategory::kInstall,
         .error_code = E_FAIL,
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_INSTALL_UPDATER_FAILED_BASE)),
         .expected_app_info = {.app_id = "test1",
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = E_FAIL},
         .expected_exit_code = E_FAIL},
        // The state decides the result of the install, and the error code
        // decides the result of the app.
        {.name = "UpdateErrorWithRebootCode",
         .state = UpdateService::UpdateState::State::kUpdateError,
         .error_category = UpdateService::ErrorCategory::kInstaller,
         .error_code = ERROR_SUCCESS_REBOOT_REQUIRED,
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_INSTALL_UPDATER_FAILED_BASE)),
         .expected_app_info =
             {.app_id = "test1",
              .completion_code =
                  CompletionCodes::COMPLETION_CODE_REBOOT_NOTICE_ONLY,
              .error_code = ERROR_SUCCESS_REBOOT_REQUIRED},
         .expected_exit_code = ERROR_SUCCESS_REBOOT_REQUIRED},
        {.name = "UpdatedWithErrorCode",
         .state = UpdateService::UpdateState::State::kUpdated,
         .error_code = 1603,
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_SUCCESS,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_BUNDLE_INSTALLED_SUCCESSFULLY_BASE)),
         .expected_app_info = {.app_id = "test1",
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = 1603},
         .expected_exit_code = kErrorOk},
        // An install that didn't start reports its error on the updater's
        // entry.
        {.name = "WrongUser",
         .state = UpdateService::UpdateState::State::kNotStarted,
         .error_code = kErrorWrongUser,
         .lang = L"de",
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(GetLocalizedString(
             ::IsUserAnAdmin() ? IDS_WRONG_USER_DEELEVATION_REQUIRED_ERROR_BASE
                               : IDS_WRONG_USER_ELEVATION_REQUIRED_ERROR_BASE,
             L"de")),
         .expected_app_info = {.app_id = kUpdaterAppId,
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = kErrorWrongUser},
         .expected_exit_code = kErrorWrongUser},
        {.name = "SetupLockFailed",
         .state = UpdateService::UpdateState::State::kNotStarted,
         .error_code = kErrorFailedToLockSetupMutex,
         .lang = L"hi",
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_UNABLE_TO_GET_SETUP_LOCK_BASE, L"hi")),
         .expected_app_info = {.app_id = kUpdaterAppId,
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = kErrorFailedToLockSetupMutex},
         .expected_exit_code = kErrorFailedToLockSetupMutex},
        // An install that didn't start reports nothing from the installer.
        {.name = "SetupLockFailedWithInstallerResult",
         .state = UpdateService::UpdateState::State::kNotStarted,
         .error_code = kErrorFailedToLockSetupMutex,
         .extra_code1 = 5,
         .installer_text = "Installer text",
         .installer_cmd_line = "launch.exe",
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedString(IDS_UNABLE_TO_GET_SETUP_LOCK_BASE)),
         .expected_app_info = {.app_id = kUpdaterAppId,
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = kErrorFailedToLockSetupMutex},
         .expected_exit_code = kErrorFailedToLockSetupMutex},
        {.name = "StartupError",
         .state = UpdateService::UpdateState::State::kNotStarted,
         .error_code = kErrorFailedToLockPrefsMutex,
         .lang = L"ar",
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(GetLocalizedStringF(
             IDS_GENERIC_STARTUP_ERROR_BASE,
             GetTextForSystemError(kErrorFailedToLockPrefsMutex),
             L"ar")),
         .expected_app_info = {.app_id = kUpdaterAppId,
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = kErrorFailedToLockPrefsMutex},
         .expected_exit_code = kErrorFailedToLockPrefsMutex},
        {.name = "NotStartedWithoutErrorCode",
         .state = UpdateService::UpdateState::State::kNotStarted,
         .expected_completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
         .expected_completion_text = base::WideToUTF16(
             GetLocalizedStringF(IDS_GENERIC_STARTUP_ERROR_BASE,
                                 GetTextForSystemError(kErrorNoErrorCode))),
         .expected_app_info = {.app_id = kUpdaterAppId,
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR,
                               .error_code = kErrorNoErrorCode},
         .expected_exit_code = kErrorNoErrorCode},
    }),
    &TestCaseName);

INSTANTIATE_TEST_SUITE_P(RebootCodes,
                         AppInstallWinHandleInstallResultTest,
                         ::testing::ValuesIn(MakeRebootTestCases()),
                         &TestCaseName);

TEST_P(AppInstallWinHandleInstallResultTest, TestCases) {
  UpdateService::UpdateState update_state;
  update_state.app_id = "test1";
  update_state.state = GetParam().state;
  update_state.error_category = GetParam().error_category;
  update_state.error_code = GetParam().error_code;
  update_state.extra_code1 = GetParam().extra_code1;
  update_state.installer_text = GetParam().installer_text;
  update_state.installer_cmd_line = GetParam().installer_cmd_line;
  const ObserverCompletionInfo info = HandleInstallResult(
      update_state, GetParam().is_app_installed, GetParam().lang);
  EXPECT_EQ(info.completion_code, GetParam().expected_completion_code);
  EXPECT_EQ(info.completion_text, GetParam().expected_completion_text);
  ASSERT_EQ(info.apps_info.size(), 1u);
  const AppCompletionInfo& app_info = info.apps_info[0];
  const AppCompletionInfo& expected_app_info = GetParam().expected_app_info;
  EXPECT_EQ(app_info.app_id, expected_app_info.app_id);
  EXPECT_EQ(app_info.display_name, expected_app_info.display_name);
  EXPECT_EQ(app_info.completion_message, expected_app_info.completion_message);
  EXPECT_EQ(app_info.completion_code, expected_app_info.completion_code);
  EXPECT_EQ(app_info.error_code, expected_app_info.error_code);
  EXPECT_EQ(app_info.extra_code1, expected_app_info.extra_code1);
  EXPECT_EQ(app_info.installer_result_code,
            expected_app_info.installer_result_code);
  EXPECT_EQ(app_info.is_canceled, expected_app_info.is_canceled);
  EXPECT_EQ(app_info.is_noupdate, expected_app_info.is_noupdate);
  EXPECT_EQ(app_info.post_install_launch_command_line,
            expected_app_info.post_install_launch_command_line);
  EXPECT_EQ(app_info.post_install_url, expected_app_info.post_install_url);

  // The help URL reports the error code of the app.
  EXPECT_EQ(info.help_url.query(),
            base::StrCat({"product=test1&error=",
                          base::NumberToString(expected_app_info.error_code)}));
  EXPECT_EQ(GetInstallExitCode(info), GetParam().expected_exit_code);
}

TEST(AppInstallWinGetInstallExitCodeTest, NoCompletionInfo) {
  EXPECT_EQ(GetInstallExitCode(std::nullopt), kErrorNoObserverCompletionInfo);
}

TEST(AppInstallWinGetInstallExitCodeTest, NoApps) {
  EXPECT_EQ(GetInstallExitCode(ObserverCompletionInfo{
                .completion_code = CompletionCodes::COMPLETION_CODE_ERROR}),
            kErrorNoApps);
}

TEST(AppInstallWinGetInstallExitCodeTest, HighestPriorityApp) {
  EXPECT_EQ(
      GetInstallExitCode(ObserverCompletionInfo{
          .completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
          .apps_info =
              {{.app_id = "test1",
                .completion_code = CompletionCodes::COMPLETION_CODE_SUCCESS},
               {.app_id = "test2",
                .completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
                .error_code = 1603},
               {.app_id = "test3",
                .completion_code = CompletionCodes::COMPLETION_CODE_SUCCESS}}}),
      1603);
}

// Among the apps with the highest-priority completion code, the first one
// decides the exit code.
TEST(AppInstallWinGetInstallExitCodeTest, FirstHighestPriorityApp) {
  EXPECT_EQ(GetInstallExitCode(ObserverCompletionInfo{
                .completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
                .apps_info =
                    {{.app_id = "test1",
                      .completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
                      .error_code = 1603},
                     {.app_id = "test2",
                      .completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
                      .error_code = 1618}}}),
            1603);
}

// A failed install whose app has no error code exits with `kErrorNoErrorCode`.
TEST(AppInstallWinGetInstallExitCodeTest, ErrorWithoutErrorCode) {
  EXPECT_EQ(GetInstallExitCode(ObserverCompletionInfo{
                .completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
                .apps_info = {{.app_id = "test1",
                               .completion_code =
                                   CompletionCodes::COMPLETION_CODE_ERROR}}}),
            kErrorNoErrorCode);
}

TEST(AppInstallWinMakeOsNotSupportedCompletionInfoTest, ReportsOsNotSupported) {
  const ObserverCompletionInfo info =
      MakeOsNotSupportedCompletionInfo("test1", /*lang=*/{});
  EXPECT_EQ(info.completion_code, CompletionCodes::COMPLETION_CODE_ERROR);
  EXPECT_EQ(
      info.completion_text,
      base::WideToUTF16(GetLocalizedString(IDS_UPDATER_OS_NOT_SUPPORTED_BASE)));
  EXPECT_EQ(info.help_url.query(),
            base::StrCat({"product=test1&error=",
                          base::NumberToString(GOOPDATE_E_OS_NOT_SUPPORTED)}));
  ASSERT_EQ(info.apps_info.size(), 1u);
  EXPECT_EQ(info.apps_info[0].app_id, "test1");
  EXPECT_EQ(info.apps_info[0].completion_code,
            CompletionCodes::COMPLETION_CODE_ERROR);
  EXPECT_EQ(info.apps_info[0].error_code, GOOPDATE_E_OS_NOT_SUPPORTED);
  EXPECT_EQ(GetInstallExitCode(info), GOOPDATE_E_OS_NOT_SUPPORTED);
}

TEST(AppInstallWinMakeUpdateStateForResultTest, SuccessAppInstalled) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kSuccess, /*is_offline_install=*/false,
      /*initial_version=*/{},
      /*installed_version=*/base::Version("1.0.0.0"));
  EXPECT_EQ(update_state.app_id, "test1");
  EXPECT_EQ(update_state.state, UpdateService::UpdateState::State::kUpdated);
  EXPECT_EQ(update_state.error_category, UpdateService::ErrorCategory::kNone);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(UpdateService::Result::kSuccess));
  EXPECT_EQ(GetInstallExitCode(HandleInstallResult(
                update_state, /*is_app_installed=*/false, /*lang=*/{})),
            kErrorOk);
}

TEST(AppInstallWinMakeUpdateStateForResultTest, SuccessAppNotInstalled) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kSuccess, /*is_offline_install=*/false,
      /*initial_version=*/{},
      /*installed_version=*/{});
  EXPECT_EQ(update_state.app_id, "test1");
  EXPECT_EQ(update_state.state,
            UpdateService::UpdateState::State::kUpdateError);
  EXPECT_EQ(update_state.error_category,
            UpdateService::ErrorCategory::kUnknown);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(UpdateService::Result::kSuccess));
  EXPECT_EQ(GetInstallExitCode(HandleInstallResult(
                update_state, /*is_app_installed=*/false, /*lang=*/{})),
            kErrorNoErrorCode);
}

TEST(AppInstallWinMakeUpdateStateForResultTest, SuccessAppNullVersion) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kSuccess, /*is_offline_install=*/false,
      /*initial_version=*/{},
      /*installed_version=*/base::Version(kNullVersion));
  EXPECT_EQ(update_state.state,
            UpdateService::UpdateState::State::kUpdateError);
  EXPECT_EQ(update_state.error_category,
            UpdateService::ErrorCategory::kUnknown);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(UpdateService::Result::kSuccess));
  EXPECT_EQ(GetInstallExitCode(HandleInstallResult(
                update_state, /*is_app_installed=*/false, /*lang=*/{})),
            kErrorNoErrorCode);
}

TEST(AppInstallWinMakeUpdateStateForResultTest, SuccessAppUpgraded) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kSuccess, /*is_offline_install=*/false,
      /*initial_version=*/base::Version("1.0.0.0"),
      /*installed_version=*/base::Version("2.0.0.0"));
  EXPECT_EQ(update_state.state, UpdateService::UpdateState::State::kUpdated);
  EXPECT_EQ(update_state.error_category, UpdateService::ErrorCategory::kNone);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(UpdateService::Result::kSuccess));
  EXPECT_EQ(GetInstallExitCode(HandleInstallResult(
                update_state, /*is_app_installed=*/false, /*lang=*/{})),
            kErrorOk);
}

// A pre-existing version does not prove that this install succeeded.
TEST(AppInstallWinMakeUpdateStateForResultTest, SuccessAppUnchanged) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kSuccess, /*is_offline_install=*/false,
      /*initial_version=*/base::Version("1.0.0.0"),
      /*installed_version=*/base::Version("1.0.0.0"));
  EXPECT_EQ(update_state.state,
            UpdateService::UpdateState::State::kUpdateError);
  EXPECT_EQ(update_state.error_category,
            UpdateService::ErrorCategory::kUnknown);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(UpdateService::Result::kSuccess));
  EXPECT_EQ(GetInstallExitCode(HandleInstallResult(
                update_state, /*is_app_installed=*/false, /*lang=*/{})),
            kErrorNoErrorCode);
}

// A lower version does not prove that this install succeeded.
TEST(AppInstallWinMakeUpdateStateForResultTest, SuccessAppDowngraded) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kSuccess, /*is_offline_install=*/false,
      /*initial_version=*/base::Version("2.0.0.0"),
      /*installed_version=*/base::Version("1.0.0.0"));
  EXPECT_EQ(update_state.state,
            UpdateService::UpdateState::State::kUpdateError);
  EXPECT_EQ(update_state.error_category,
            UpdateService::ErrorCategory::kUnknown);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(UpdateService::Result::kSuccess));
  EXPECT_EQ(GetInstallExitCode(HandleInstallResult(
                update_state, /*is_app_installed=*/false, /*lang=*/{})),
            kErrorNoErrorCode);
}

// An offline install reports `kSuccess` only if the installer succeeded, so it
// succeeds even if the version didn't change.
TEST(AppInstallWinMakeUpdateStateForResultTest, SuccessOfflineAppUnchanged) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kSuccess, /*is_offline_install=*/true,
      /*initial_version=*/base::Version("1.0.0.0"),
      /*installed_version=*/base::Version("1.0.0.0"));
  EXPECT_EQ(update_state.state, UpdateService::UpdateState::State::kUpdated);
  EXPECT_EQ(update_state.error_category, UpdateService::ErrorCategory::kNone);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(UpdateService::Result::kSuccess));
  EXPECT_EQ(GetInstallExitCode(HandleInstallResult(
                update_state, /*is_app_installed=*/false, /*lang=*/{})),
            kErrorOk);
}

TEST(AppInstallWinMakeUpdateStateForResultTest, Canceled) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kUpdateCanceled,
      /*is_offline_install=*/false, /*initial_version=*/{},
      /*installed_version=*/{});
  EXPECT_EQ(update_state.app_id, "test1");
  EXPECT_EQ(update_state.state,
            UpdateService::UpdateState::State::kUpdateError);
  EXPECT_EQ(update_state.error_category,
            UpdateService::ErrorCategory::kService);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(update_client::ServiceError::CANCELLED));
  const ObserverCompletionInfo info = HandleInstallResult(
      update_state, /*is_app_installed=*/false, /*lang=*/{});
  EXPECT_EQ(
      info.completion_text,
      base::WideToUTF16(GetLocalizedString(IDS_SERVICE_ERROR_CANCELLED_BASE)));
  ASSERT_EQ(info.apps_info.size(), 1u);
  EXPECT_TRUE(info.apps_info[0].is_canceled);
  EXPECT_EQ(GetInstallExitCode(info),
            std::to_underlying(update_client::ServiceError::CANCELLED));
}

TEST(AppInstallWinMakeUpdateStateForResultTest, UpdateCheckFailed) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kUpdateCheckFailed,
      /*is_offline_install=*/false,
      /*initial_version=*/{}, /*installed_version=*/{});
  EXPECT_EQ(update_state.state,
            UpdateService::UpdateState::State::kUpdateError);
  EXPECT_EQ(update_state.error_category,
            UpdateService::ErrorCategory::kUpdateCheck);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(UpdateService::Result::kUpdateCheckFailed));
}

TEST(AppInstallWinMakeUpdateStateForResultTest, InstallFailed) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kInstallFailed,
      /*is_offline_install=*/false, /*initial_version=*/{},
      /*installed_version=*/{});
  EXPECT_EQ(update_state.state,
            UpdateService::UpdateState::State::kUpdateError);
  EXPECT_EQ(update_state.error_category,
            UpdateService::ErrorCategory::kInstall);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(UpdateService::Result::kInstallFailed));
}

TEST(AppInstallWinMakeUpdateStateForResultTest, ServiceFailed) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kServiceFailed,
      /*is_offline_install=*/false, /*initial_version=*/{},
      /*installed_version=*/{});
  EXPECT_EQ(update_state.state,
            UpdateService::UpdateState::State::kUpdateError);
  EXPECT_EQ(update_state.error_category,
            UpdateService::ErrorCategory::kUnknown);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(UpdateService::Result::kServiceFailed));
}

// `kRetryLater` equals `ServiceError::CANCELLED`, but isn't a cancellation.
// Foreground installs aren't throttled, so they don't get this result.
TEST(AppInstallWinMakeUpdateStateForResultTest, RetryLater) {
  const UpdateService::UpdateState update_state = MakeUpdateStateForResult(
      "test1", UpdateService::Result::kRetryLater, /*is_offline_install=*/false,
      /*initial_version=*/{},
      /*installed_version=*/{});
  EXPECT_EQ(update_state.state,
            UpdateService::UpdateState::State::kUpdateError);
  EXPECT_EQ(update_state.error_category,
            UpdateService::ErrorCategory::kUnknown);
  EXPECT_EQ(update_state.error_code,
            std::to_underlying(UpdateService::Result::kRetryLater));
  const ObserverCompletionInfo info = HandleInstallResult(
      update_state, /*is_app_installed=*/false, /*lang=*/{});
  ASSERT_EQ(info.apps_info.size(), 1u);
  EXPECT_FALSE(info.apps_info[0].is_canceled);
}

namespace {

class AppInstallWinIsAppInstalledTest
    : public ::testing::TestWithParam<UpdaterScope> {
 protected:
  static constexpr char kAppId[] = "{55d6c27c-8b97-4b76-a691-2df8810004ed}";

  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(
        registry_override_.OverrideRegistry(UpdaterScopeToHKeyRoot(scope_)));
  }

  // Creates `key_path`, and writes `pv` to it unless `pv` is empty.
  void WriteVersion(const std::wstring& key_path, const std::wstring& pv) {
    base::win::RegKey key;
    ASSERT_EQ(key.Create(UpdaterScopeToHKeyRoot(scope_), key_path.c_str(),
                         Wow6432(KEY_WRITE)),
              ERROR_SUCCESS);
    if (!pv.empty()) {
      ASSERT_EQ(key.WriteValue(kRegValuePV, pv.c_str()), ERROR_SUCCESS);
    }
  }

  const UpdaterScope scope_ = GetParam();
  registry_util::RegistryOverrideManager registry_override_;
};

}  // namespace

INSTANTIATE_TEST_SUITE_P(UpdaterScope,
                         AppInstallWinIsAppInstalledTest,
                         ::testing::Values(UpdaterScope::kUser,
                                           UpdaterScope::kSystem));

TEST_P(AppInstallWinIsAppInstalledTest, NotRegistered) {
  EXPECT_FALSE(IsAppInstalled(scope_, kAppId));
}

TEST_P(AppInstallWinIsAppInstalledTest, ClientsVersion) {
  ASSERT_NO_FATAL_FAILURE(WriteVersion(GetAppClientsKey(kAppId), L"1.0.0.0"));
  EXPECT_TRUE(IsAppInstalled(scope_, kAppId));
}

TEST_P(AppInstallWinIsAppInstalledTest, ClientsNullVersion) {
  ASSERT_NO_FATAL_FAILURE(WriteVersion(GetAppClientsKey(kAppId), L"0.0.0.0"));
  EXPECT_FALSE(IsAppInstalled(scope_, kAppId));
}

// The `ClientState` version counts if the `Clients` key has no valid version.
TEST_P(AppInstallWinIsAppInstalledTest, ClientStateVersion) {
  ASSERT_NO_FATAL_FAILURE(WriteVersion(GetAppClientsKey(kAppId), L"invalid"));
  ASSERT_NO_FATAL_FAILURE(
      WriteVersion(GetAppClientStateKey(kAppId), L"1.0.0.0"));
  EXPECT_TRUE(IsAppInstalled(scope_, kAppId));
}

TEST_P(AppInstallWinIsAppInstalledTest, ClientStateNullVersion) {
  ASSERT_NO_FATAL_FAILURE(WriteVersion(GetAppClientsKey(kAppId), L""));
  ASSERT_NO_FATAL_FAILURE(
      WriteVersion(GetAppClientStateKey(kAppId), L"0.0.0.0"));
  EXPECT_FALSE(IsAppInstalled(scope_, kAppId));
}

// An uninstaller may delete the `Clients` key and leave the `ClientState` key.
TEST_P(AppInstallWinIsAppInstalledTest, ClientStateVersionWithoutClientsKey) {
  ASSERT_NO_FATAL_FAILURE(
      WriteVersion(GetAppClientStateKey(kAppId), L"1.0.0.0"));
  EXPECT_FALSE(IsAppInstalled(scope_, kAppId));
}

// A valid null version in `Clients` overrides `ClientState`.
TEST_P(AppInstallWinIsAppInstalledTest,
       ClientsNullVersionOverridesClientState) {
  ASSERT_NO_FATAL_FAILURE(WriteVersion(GetAppClientsKey(kAppId), L"0.0.0.0"));
  ASSERT_NO_FATAL_FAILURE(
      WriteVersion(GetAppClientStateKey(kAppId), L"1.0.0.0"));
  EXPECT_FALSE(IsAppInstalled(scope_, kAppId));
}

}  // namespace updater
