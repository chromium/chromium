// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/shell_integration_win.h"

#include <stddef.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/base_paths_win.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/path_service.h"
#include "base/strings/cstring_view.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_reg_util_win.h"
#include "base/test/test_shortcut_win.h"
#include "base/threading/sequence_bound.h"
#include "base/time/time.h"
#include "base/win/registry.h"
#include "base/win/scoped_com_initializer.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/shortcuts/platform_util_win.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/install_static/install_details.h"
#include "chrome/install_static/install_util.h"
#include "chrome/installer/util/install_util.h"
#include "chrome/installer/util/shell_util.h"
#include "chrome/installer/util/util_constants.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace shell_integration {
namespace win {

namespace {

constexpr wchar_t kLocalOnlyValueName[] = L"LocalOnly";

TEST(LocalOnlyAppProtocolQueryResultTest, ClassifiesResults) {
  EXPECT_EQ(LocalOnlyAppProtocolState::kLocalOnly,
            ClassifyLocalOnlyAppProtocolQueryResult(S_OK));
  EXPECT_EQ(LocalOnlyAppProtocolState::kNotLocalOnly,
            ClassifyLocalOnlyAppProtocolQueryResult(
                HRESULT_FROM_WIN32(ERROR_NO_ASSOCIATION)));
  EXPECT_EQ(LocalOnlyAppProtocolState::kUnknown,
            ClassifyLocalOnlyAppProtocolQueryResult(S_FALSE));
  EXPECT_EQ(LocalOnlyAppProtocolState::kUnknown,
            ClassifyLocalOnlyAppProtocolQueryResult(
                HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)));
  EXPECT_EQ(LocalOnlyAppProtocolState::kUnknown,
            ClassifyLocalOnlyAppProtocolQueryResult(
                HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND)));
  EXPECT_EQ(LocalOnlyAppProtocolState::kUnknown,
            ClassifyLocalOnlyAppProtocolQueryResult(E_ACCESSDENIED));
  EXPECT_EQ(LocalOnlyAppProtocolState::kUnknown,
            ClassifyLocalOnlyAppProtocolQueryResult(E_FAIL));
}

class LocalOnlyAppProtocolTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_CLASSES_ROOT));
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_CURRENT_USER));
  }

  void RegisterProtocol(const wchar_t* scheme) {
    base::win::RegKey key(HKEY_CLASSES_ROOT, scheme, KEY_WRITE);
    ASSERT_TRUE(key.Valid());
    ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(nullptr, L"Test protocol"));
    ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(ShellUtil::kRegUrlProtocol, L""));
  }

  base::win::ScopedCOMInitializer com_initializer_;
  registry_util::RegistryOverrideManager registry_override_manager_;
};

TEST_F(LocalOnlyAppProtocolTest, MissingRegistration) {
  EXPECT_EQ(LocalOnlyAppProtocolState::kNotLocalOnly,
            GetLocalOnlyAppProtocolState("missing-test-protocol"));
}

TEST_F(LocalOnlyAppProtocolTest, RegistrationWithoutLocalOnly) {
  RegisterProtocol(L"test-protocol");
  EXPECT_EQ(LocalOnlyAppProtocolState::kNotLocalOnly,
            GetLocalOnlyAppProtocolState("test-protocol"));
}

TEST_F(LocalOnlyAppProtocolTest, InvalidScheme) {
  EXPECT_EQ(LocalOnlyAppProtocolState::kUnknown,
            GetLocalOnlyAppProtocolState(""));
  EXPECT_EQ(LocalOnlyAppProtocolState::kUnknown,
            GetLocalOnlyAppProtocolState(std::string(1, '\x80')));
  EXPECT_EQ(LocalOnlyAppProtocolState::kUnknown,
            GetLocalOnlyAppProtocolState("test-protocol:"));
}

TEST_F(LocalOnlyAppProtocolTest, LocalOnlyStringValue) {
  RegisterProtocol(L"local-only-string-test-protocol");
  base::win::RegKey key(HKEY_CLASSES_ROOT, L"local-only-string-test-protocol",
                        KEY_WRITE);
  ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(kLocalOnlyValueName, L"ignored"));

  EXPECT_EQ(LocalOnlyAppProtocolState::kLocalOnly,
            GetLocalOnlyAppProtocolState("local-only-string-test-protocol"));
}

TEST_F(LocalOnlyAppProtocolTest, LocalOnlyEmptyStringValue) {
  RegisterProtocol(L"local-only-empty-string-test-protocol");
  base::win::RegKey key(HKEY_CLASSES_ROOT,
                        L"local-only-empty-string-test-protocol", KEY_WRITE);
  ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(kLocalOnlyValueName, L""));

  EXPECT_EQ(
      LocalOnlyAppProtocolState::kLocalOnly,
      GetLocalOnlyAppProtocolState("local-only-empty-string-test-protocol"));
}

TEST_F(LocalOnlyAppProtocolTest, LocalOnlyValueOnNonProtocolRegistration) {
  base::win::RegKey key(HKEY_CLASSES_ROOT, L"non-protocol-registration",
                        KEY_WRITE);
  ASSERT_TRUE(key.Valid());
  ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(nullptr, L"Not a protocol"));
  ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(kLocalOnlyValueName, L"ignored"));

  EXPECT_EQ(LocalOnlyAppProtocolState::kNotLocalOnly,
            GetLocalOnlyAppProtocolState("non-protocol-registration"));
}

TEST_F(LocalOnlyAppProtocolTest, LocalOnlyNoDataValue) {
  RegisterProtocol(L"local-only-no-data-test-protocol");
  base::win::RegKey key(HKEY_CLASSES_ROOT, L"local-only-no-data-test-protocol",
                        KEY_WRITE);
  ASSERT_EQ(ERROR_SUCCESS,
            key.WriteValue(kLocalOnlyValueName, nullptr, 0, REG_NONE));

  EXPECT_EQ(LocalOnlyAppProtocolState::kLocalOnly,
            GetLocalOnlyAppProtocolState("local-only-no-data-test-protocol"));
}

TEST_F(LocalOnlyAppProtocolTest, LocalOnlyDwordValue) {
  RegisterProtocol(L"local-only-dword-test-protocol");
  base::win::RegKey key(HKEY_CLASSES_ROOT, L"local-only-dword-test-protocol",
                        KEY_WRITE);
  ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(kLocalOnlyValueName, DWORD{1}));

  EXPECT_EQ(LocalOnlyAppProtocolState::kLocalOnly,
            GetLocalOnlyAppProtocolState("local-only-dword-test-protocol"));
}

// The marker is a presence flag, so a zero DWORD still means local-only. This
// pins that contract down so it is not "fixed" into a value check later.
TEST_F(LocalOnlyAppProtocolTest, LocalOnlyZeroDwordValue) {
  RegisterProtocol(L"local-only-zero-test-protocol");
  base::win::RegKey key(HKEY_CLASSES_ROOT, L"local-only-zero-test-protocol",
                        KEY_WRITE);
  ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(kLocalOnlyValueName, DWORD{0}));

  EXPECT_EQ(LocalOnlyAppProtocolState::kLocalOnly,
            GetLocalOnlyAppProtocolState("local-only-zero-test-protocol"));
}

struct ShortcutTestObject {
  base::FilePath path;
  base::win::ShortcutProperties properties;
};

class ShellIntegrationWinMigrateShortcutTest : public testing::Test {
 public:
  ShellIntegrationWinMigrateShortcutTest(
      const ShellIntegrationWinMigrateShortcutTest&) = delete;
  ShellIntegrationWinMigrateShortcutTest& operator=(
      const ShellIntegrationWinMigrateShortcutTest&) = delete;

 protected:
  ShellIntegrationWinMigrateShortcutTest() = default;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    ASSERT_TRUE(
        temp_dir_sub_dir_.CreateUniqueTempDirUnderPath(temp_dir_.GetPath()));
    // A path to a random target.
    base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &other_target_);

    // This doesn't need to actually have a base name of "chrome.exe".
    base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &chrome_exe_);

    chrome_app_id_ = ShellUtil::GetBrowserModelId(true);

    base::FilePath default_user_data_dir;
    chrome::GetDefaultUserDataDirectory(&default_user_data_dir);
    base::FilePath default_profile_path =
        default_user_data_dir.AppendASCII(chrome::kInitialProfile);
    non_default_user_data_dir_ = base::FilePath(FILE_PATH_LITERAL("root"))
        .Append(FILE_PATH_LITERAL("Non Default Data Dir"));
    non_default_profile_ = L"NonDefault";
    non_default_profile_chrome_app_id_ = GetAppUserModelIdForBrowser(
        default_user_data_dir.Append(non_default_profile_));
    non_default_user_data_dir_chrome_app_id_ = GetAppUserModelIdForBrowser(
        non_default_user_data_dir_.AppendASCII(chrome::kInitialProfile));
    non_default_user_data_dir_and_profile_chrome_app_id_ =
        GetAppUserModelIdForBrowser(
            non_default_user_data_dir_.Append(non_default_profile_));

    extension_id_ = L"chromiumexampleappidforunittests";
    std::wstring app_name =
        base::UTF8ToWide(web_app::GenerateApplicationNameFromAppId(
            base::WideToUTF8(extension_id_)));
    extension_app_id_ = GetAppUserModelIdForApp(app_name, default_profile_path);
    non_default_profile_extension_app_id_ = GetAppUserModelIdForApp(
        app_name, default_user_data_dir.Append(non_default_profile_));
  }

  // Creates a test shortcut corresponding to |shortcut_properties| and resets
  // |shortcut_properties| after copying it to an internal structure for later
  // verification.
  void AddTestShortcutAndResetProperties(
      const base::FilePath& shortcut_dir,
      base::win::ShortcutProperties* shortcut_properties) {
    ShortcutTestObject shortcut_test_object;
    base::FilePath shortcut_path = shortcut_dir.Append(
        L"Shortcut " + base::NumberToWString(shortcuts_.size()) +
        installer::kLnkExt);
    shortcut_test_object.path = shortcut_path;
    shortcut_test_object.properties = *shortcut_properties;
    shortcuts_.push_back(shortcut_test_object);
    ASSERT_TRUE(base::win::CreateOrUpdateShortcutLink(
        shortcut_path, *shortcut_properties,
        base::win::ShortcutOperation::kCreateAlways));
    shortcut_properties->options = 0U;
  }

  void CreateShortcuts() {
    // A temporary object to pass properties to
    // AddTestShortcutAndResetProperties().
    base::win::ShortcutProperties temp_properties;

    // Shortcut 0 doesn't point to chrome.exe and thus should never be migrated.
    temp_properties.set_target(other_target_);
    temp_properties.set_app_id(L"Dumbo");
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 1 points to chrome.exe and thus should be migrated.
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(L"Dumbo");
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 2 points to chrome.exe, and already has the right appid and
    // source shortcut location.
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(chrome_app_id_);
    temp_properties.set_arguments(L"--source-shortcut-location=taskbar");
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 3 is like shortcut 1, but it's appid is a prefix of the expected
    // appid instead of being totally different.
    std::wstring chrome_app_id_is_prefix(chrome_app_id_);
    chrome_app_id_is_prefix.push_back(L'1');
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(chrome_app_id_is_prefix);
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 4 is like shortcut 1, but it's appid is of the same size as the
    // expected appid.
    std::wstring same_size_as_chrome_app_id(chrome_app_id_.size(), L'1');
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(same_size_as_chrome_app_id);
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 5 doesn't have an app_id, it should
    // be set as expected upon migration.
    temp_properties.set_target(chrome_exe_);
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 6 has a non-default profile directory and so should get a non-
    // default app id.
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(L"Dumbo");
    temp_properties.set_arguments(
        L"--profile-directory=" + non_default_profile_);
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 7 has a non-default user data directory and so should get a non-
    // default app id.
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(L"Dumbo");
    temp_properties.set_arguments(
        L"--user-data-dir=\"" + non_default_user_data_dir_.value() + L"\"");
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 8 has a non-default user data directory as well as a non-default
    // profile directory and so should get a non-default app id.
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(L"Dumbo");
    temp_properties.set_arguments(
        L"--user-data-dir=\"" + non_default_user_data_dir_.value() + L"\" " +
        L"--profile-directory=" + non_default_profile_);
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 9 is a shortcut to an app and should get an app id for that app
    // rather than the chrome app id.
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(L"Dumbo");
    temp_properties.set_arguments(
        L"--app-id=" + extension_id_);
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 10 is a shortcut to an app with a non-default profile and should
    // get an app id for that app with a non-default app id rather than the
    // chrome app id.
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(L"Dumbo");
    temp_properties.set_arguments(
        L"--app-id=" + extension_id_ +
        L" --profile-directory=" + non_default_profile_);
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 11 is like shortcut 1, but it's appid explicitly includes the
    // default profile.
    std::wstring chrome_app_id_with_default_profile =
        chrome_app_id_ + L".Default";
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(chrome_app_id_with_default_profile);
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 12 already has the right appid, but is missing
    // --source-shortcut-location=taskbar.
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(chrome_app_id_);
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // Shortcut 13 already has the right appid, but was pinned from the Start
    // Menu and carries --source-shortcut-location=start-menu.
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(chrome_app_id_);
    temp_properties.set_arguments(L"--source-shortcut-location=start-menu");
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));

    // The Omnibox Everywhere window's AUMI does not depend on the launching
    // executable, so chrome.exe-targeted Omnibox Everywhere shortcuts get it
    // too.
    temp_properties.set_target(chrome_exe_);
    temp_properties.set_app_id(L"Dumbo");
    temp_properties.set_arguments(L"--omnibox-everywhere");
    ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
        temp_dir_.GetPath(), &temp_properties));
  }

  base::win::ScopedCOMInitializer com_initializer_;

  base::ScopedTempDir temp_dir_;

  // Used to test migration of shortcuts in ImplicitApps sub-directories.
  base::ScopedTempDir temp_dir_sub_dir_;

  // Test shortcuts.
  std::vector<ShortcutTestObject> shortcuts_;

  // The path to a fake chrome.exe.
  base::FilePath chrome_exe_;

  // The path to a random target.
  base::FilePath other_target_;

  // Chrome's AppUserModelId.
  std::wstring chrome_app_id_;

  // A profile that isn't the Default profile.
  std::wstring non_default_profile_;

  // A user data dir that isn't the default.
  base::FilePath non_default_user_data_dir_;

  // Chrome's AppUserModelId for the non-default profile.
  std::wstring non_default_profile_chrome_app_id_;

  // Chrome's AppUserModelId for the non-default user data dir.
  std::wstring non_default_user_data_dir_chrome_app_id_;

  // Chrome's AppUserModelId for the non-default user data dir and non-default
  // profile.
  std::wstring non_default_user_data_dir_and_profile_chrome_app_id_;

  // An example extension id of an example app.
  std::wstring extension_id_;

  // The app id of the example app for the default profile and user data dir.
  std::wstring extension_app_id_;

  // The app id of the example app for the non-default profile.
  std::wstring non_default_profile_extension_app_id_;
};

}  // namespace

TEST_F(ShellIntegrationWinMigrateShortcutTest, AdjustAppIds) {
  CreateShortcuts();
  // 13 shortcuts should have their app id or arguments updated below.
  EXPECT_EQ(13,
            MigrateShortcutsInPathInternal(chrome_exe_, temp_dir_.GetPath()));

  // Shortcut 1, 3, 4, 5, 6, 7, 8, 9, 10, 11, and 14 should have had their
  // app_id fixed, and shortcuts 1 and 3..14 should have
  // --source-shortcut-location=taskbar.
  shortcuts_[1].properties.set_app_id(chrome_app_id_);
  shortcuts_[1].properties.set_arguments(L"--source-shortcut-location=taskbar");
  shortcuts_[3].properties.set_app_id(chrome_app_id_);
  shortcuts_[3].properties.set_arguments(L"--source-shortcut-location=taskbar");
  shortcuts_[4].properties.set_app_id(chrome_app_id_);
  shortcuts_[4].properties.set_arguments(L"--source-shortcut-location=taskbar");
  shortcuts_[5].properties.set_app_id(chrome_app_id_);
  shortcuts_[5].properties.set_arguments(L"--source-shortcut-location=taskbar");
  shortcuts_[6].properties.set_app_id(non_default_profile_chrome_app_id_);
  shortcuts_[6].properties.set_arguments(
      base::StrCat({shortcuts_[6].properties.arguments,
                    L" --source-shortcut-location=taskbar"}));
  shortcuts_[7].properties.set_app_id(non_default_user_data_dir_chrome_app_id_);
  shortcuts_[7].properties.set_arguments(
      base::StrCat({shortcuts_[7].properties.arguments,
                    L" --source-shortcut-location=taskbar"}));
  shortcuts_[8].properties.set_app_id(
      non_default_user_data_dir_and_profile_chrome_app_id_);
  shortcuts_[8].properties.set_arguments(
      base::StrCat({shortcuts_[8].properties.arguments,
                    L" --source-shortcut-location=taskbar"}));
  shortcuts_[9].properties.set_app_id(extension_app_id_);
  shortcuts_[9].properties.set_arguments(
      base::StrCat({shortcuts_[9].properties.arguments,
                    L" --source-shortcut-location=taskbar"}));
  shortcuts_[10].properties.set_app_id(non_default_profile_extension_app_id_);
  shortcuts_[10].properties.set_arguments(
      base::StrCat({shortcuts_[10].properties.arguments,
                    L" --source-shortcut-location=taskbar"}));
  shortcuts_[11].properties.set_app_id(chrome_app_id_);
  shortcuts_[11].properties.set_arguments(
      L"--source-shortcut-location=taskbar");
  shortcuts_[12].properties.set_arguments(
      L"--source-shortcut-location=taskbar");
  shortcuts_[13].properties.set_arguments(
      L"--source-shortcut-location=taskbar");
  shortcuts_[14].properties.set_app_id(GetAppUserModelIdForApp(
      chrome::kOmniboxEverywhereAppName, base::FilePath()));
  shortcuts_[14].properties.set_arguments(
      base::StrCat({shortcuts_[14].properties.arguments,
                    L" --source-shortcut-location=taskbar"}));

  for (size_t i = 0; i < shortcuts_.size(); ++i) {
    SCOPED_TRACE(i);
    base::win::ValidateShortcut(shortcuts_[i].path, shortcuts_[i].properties);
  }

  // Make sure shortcuts are not re-migrated.
  EXPECT_EQ(0,
            MigrateShortcutsInPathInternal(chrome_exe_, temp_dir_.GetPath()));
}

// Test that chrome_proxy.exe shortcuts (PWA) have their app_id migrated to not
// include the default profile name, are tagged with
// --source-shortcut-location=taskbar, and record
// Windows.TaskbarShortcutMigrationCount. This tests both shortcuts in
// DIR_TASKBAR_PINS and sub-directories of DIR_IMPLICIT_APP_SHORTCUTS.
TEST_F(ShellIntegrationWinMigrateShortcutTest, MigrateChromeProxyTest) {
  // Create shortcut to chrome_proxy_exe in executable directory,
  // using the default profile, with the AppModelId not containing the
  // profile name.
  base::win::ShortcutProperties temp_properties;
  temp_properties.set_target(shortcuts::GetChromeProxyPath());
  temp_properties.set_app_id(L"Dumbo.Default");
  ASSERT_NO_FATAL_FAILURE(
      AddTestShortcutAndResetProperties(temp_dir_.GetPath(), &temp_properties));
  temp_properties.set_target(shortcuts::GetChromeProxyPath());
  temp_properties.set_app_id(L"Dumbo2.Default");
  ASSERT_NO_FATAL_FAILURE(AddTestShortcutAndResetProperties(
      temp_dir_sub_dir_.GetPath(), &temp_properties));

  // Check that a chrome proxy shortcut whose app_id is just the extension app
  // id has its AUMI migrated to start with the browser's app_id.
  // It technically doesn't matter what ShortcutProperties's app_id is,
  // since the migration is based on ShortcutProperties.arguments.
  temp_properties.set_target(shortcuts::GetChromeProxyPath());
  temp_properties.set_app_id(L"Dumbo3.Default");
  base::CommandLine cmd_line = shell_integration::CommandLineArgsForLauncher(
      GURL(), base::WideToUTF8(extension_id_), base::FilePath(), "");
  ASSERT_EQ(cmd_line.GetCommandLineString(), L" --app-id=" + extension_id_);
  temp_properties.set_arguments(cmd_line.GetCommandLineString());
  ASSERT_NO_FATAL_FAILURE(
      AddTestShortcutAndResetProperties(temp_dir_.GetPath(), &temp_properties));

  // Check that a chrome proxy shortcut with a kApp url in its command line
  // has its AUMI migrated to start with the browser's app_id.
  temp_properties.set_target(shortcuts::GetChromeProxyPath());
  temp_properties.set_app_id(L"Dumbo4.Default");
  GURL url("http://www.example.com");
  cmd_line = shell_integration::CommandLineArgsForLauncher(
      url, std::string(), base::FilePath(), "");
  ASSERT_EQ(cmd_line.GetCommandLineString(), L" --app=http://www.example.com/");
  temp_properties.set_arguments(cmd_line.GetCommandLineString());
  ASSERT_NO_FATAL_FAILURE(
      AddTestShortcutAndResetProperties(temp_dir_.GetPath(), &temp_properties));

  // Check that an Omnibox Everywhere chrome_proxy.exe shortcut has its AUMI
  // migrated to the Omnibox Everywhere AppUserModelId rather than the main
  // browser's app_id.
  temp_properties.set_target(shortcuts::GetChromeProxyPath());
  temp_properties.set_app_id(L"Dumbo5.Default");
  temp_properties.set_arguments(L"--omnibox-everywhere");
  ASSERT_NO_FATAL_FAILURE(
      AddTestShortcutAndResetProperties(temp_dir_.GetPath(), &temp_properties));

  base::HistogramTester histogram_tester;
  MigrateTaskbarPinsCallback(temp_dir_.GetPath(), temp_dir_.GetPath());
  histogram_tester.ExpectUniqueSample("Windows.TaskbarShortcutMigrationCount",
                                      5, 1);

  // Verify that the migrated shortcut in temp_dir_ does not contain the default
  // profile name.
  shortcuts_[0].properties.set_app_id(chrome_app_id_);
  shortcuts_[0].properties.set_arguments(L"--source-shortcut-location=taskbar");
  base::win::ValidateShortcut(shortcuts_[0].path, shortcuts_[0].properties);
  // Verify that the migrated shortcut in temp_dir_sub does not contain the
  // default profile name.
  shortcuts_[1].properties.set_app_id(chrome_app_id_);
  shortcuts_[1].properties.set_arguments(L"--source-shortcut-location=taskbar");
  base::win::ValidateShortcut(shortcuts_[1].path, shortcuts_[1].properties);

  shortcuts_[2].properties.set_app_id(extension_app_id_);
  shortcuts_[2].properties.set_arguments(base::StrCat(
      {L"--app-id=", extension_id_, L" --source-shortcut-location=taskbar"}));
  base::win::ValidateShortcut(shortcuts_[2].path, shortcuts_[2].properties);

  shortcuts_[3].properties.set_app_id(GetAppUserModelIdForApp(
      base::UTF8ToWide(web_app::GenerateApplicationNameFromURL(url)),
      base::FilePath()));
  shortcuts_[3].properties.set_arguments(
      L"--app=http://www.example.com/ --source-shortcut-location=taskbar");
  base::win::ValidateShortcut(shortcuts_[3].path, shortcuts_[3].properties);

  shortcuts_[4].properties.set_app_id(GetAppUserModelIdForApp(
      chrome::kOmniboxEverywhereAppName, base::FilePath()));
  shortcuts_[4].properties.set_arguments(
      L"--omnibox-everywhere --source-shortcut-location=taskbar");
  base::win::ValidateShortcut(shortcuts_[4].path, shortcuts_[4].properties);

  // A subsequent scan when all shortcuts are already migrated should record 0.
  MigrateTaskbarPinsCallback(temp_dir_.GetPath(), temp_dir_.GetPath());
  histogram_tester.ExpectBucketCount("Windows.TaskbarShortcutMigrationCount", 0,
                                     1);
}

TEST_F(ShellIntegrationWinMigrateShortcutTest,
       MigrateShortcutLocationFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kMigrateTaskbarShortcutLocation);

  base::win::ShortcutProperties temp_properties;
  temp_properties.set_target(chrome_exe_);
  temp_properties.set_app_id(L"Dumbo");
  ASSERT_NO_FATAL_FAILURE(
      AddTestShortcutAndResetProperties(temp_dir_.GetPath(), &temp_properties));

  temp_properties.set_target(chrome_exe_);
  temp_properties.set_app_id(chrome_app_id_);
  ASSERT_NO_FATAL_FAILURE(
      AddTestShortcutAndResetProperties(temp_dir_.GetPath(), &temp_properties));

  EXPECT_EQ(1,
            MigrateShortcutsInPathInternal(chrome_exe_, temp_dir_.GetPath()));

  shortcuts_[0].properties.set_app_id(chrome_app_id_);
  base::win::ValidateShortcut(shortcuts_[0].path, shortcuts_[0].properties);
  base::win::ValidateShortcut(shortcuts_[1].path, shortcuts_[1].properties);
}

// This test verifies that MigrateTaskbarPins does a case-insensitive
// comparison when comparing the shortcut target with the chrome exe path.
TEST_F(ShellIntegrationWinMigrateShortcutTest, MigrateMixedCaseDirTest) {
  base::win::ShortcutProperties temp_properties;
  base::FilePath chrome_proxy_path(shortcuts::GetChromeProxyPath());
  ASSERT_EQ(chrome_proxy_path.Extension(), FILE_PATH_LITERAL(".exe"));
  temp_properties.set_target(
      chrome_proxy_path.ReplaceExtension(FILE_PATH_LITERAL("EXE")));
  temp_properties.set_app_id(L"Dumbo.Default");
  ASSERT_NO_FATAL_FAILURE(
      AddTestShortcutAndResetProperties(temp_dir_.GetPath(), &temp_properties));
  MigrateTaskbarPinsCallback(temp_dir_.GetPath(), temp_dir_.GetPath());
  // Verify that the shortcut was migrated, i.e., its app_id does not contain
  // the default profile name.
  shortcuts_[0].properties.set_app_id(chrome_app_id_);
  shortcuts_[0].properties.set_arguments(L"--source-shortcut-location=taskbar");
  base::win::ValidateShortcut(shortcuts_[0].path, shortcuts_[0].properties);
}

TEST_F(ShellIntegrationWinMigrateShortcutTest,
       MigrateStartMenuProfileShortcutsTest) {
  base::ScopedPathOverride exe_override(base::FILE_EXE, chrome_exe_,
                                        /*is_absolute=*/true, /*create=*/false);
  const std::wstring product_name =
      base::AsWString(l10n_util::GetStringUTF16(IDS_SHORT_PRODUCT_NAME));

  // 1. Canonical profile shortcut pinned from Desktop to Start Menu.
  const base::FilePath profile_shortcut_path = temp_dir_.GetPath().Append(
      base::StrCat({L"Person 1 - ", product_name, installer::kLnkExt}));
  base::win::ShortcutProperties profile_props;
  profile_props.set_target(chrome_exe_);
  profile_props.set_app_id(non_default_profile_chrome_app_id_);
  profile_props.set_arguments(
      base::StrCat({L"--profile-directory=", non_default_profile_,
                    L" --source-shortcut-location=desktop"}));
  ASSERT_TRUE(base::win::CreateOrUpdateShortcutLink(
      profile_shortcut_path, profile_props,
      base::win::ShortcutOperation::kCreateAlways));

  // 2. Uniquified canonical profile shortcut ("Person 1 - Chrome (1).lnk").
  const base::FilePath uniquified_profile_shortcut_path =
      temp_dir_.GetPath().Append(base::StrCat(
          {L"Person 1 - ", product_name, L" (1)", installer::kLnkExt}));
  ASSERT_TRUE(base::win::CreateOrUpdateShortcutLink(
      uniquified_profile_shortcut_path, profile_props,
      base::win::ShortcutOperation::kCreateAlways));

  // 3. Non-profile shortcut in Start Menu (e.g., main Chrome shortcut or
  // third-party shortcut) should not be modified.
  const base::FilePath main_shortcut_path =
      temp_dir_.GetPath().Append(L"Google Chrome.lnk");
  base::win::ShortcutProperties main_props;
  main_props.set_target(chrome_exe_);
  main_props.set_app_id(chrome_app_id_);
  main_props.set_arguments(L"--source-shortcut-location=desktop");
  ASSERT_TRUE(base::win::CreateOrUpdateShortcutLink(
      main_shortcut_path, main_props,
      base::win::ShortcutOperation::kCreateAlways));

  // 4. Shortcut matching the profile filename pattern but missing
  // --profile-directory should not be modified.
  const base::FilePath fake_profile_shortcut_path = temp_dir_.GetPath().Append(
      base::StrCat({L"Fake - ", product_name, installer::kLnkExt}));
  ASSERT_TRUE(base::win::CreateOrUpdateShortcutLink(
      fake_profile_shortcut_path, main_props,
      base::win::ShortcutOperation::kCreateAlways));

  base::HistogramTester histogram_tester;
  MigrateTaskbarPinsCallback(/*pins_path=*/base::FilePath(),
                             /*implicit_apps_path=*/base::FilePath(),
                             /*start_menu_path=*/temp_dir_.GetPath());
  histogram_tester.ExpectUniqueSample("Windows.TaskbarShortcutMigrationCount",
                                      2, 1);

  profile_props.set_arguments(
      base::StrCat({L"--profile-directory=", non_default_profile_,
                    L" --source-shortcut-location=start-menu"}));
  base::win::ValidateShortcut(profile_shortcut_path, profile_props);
  base::win::ValidateShortcut(uniquified_profile_shortcut_path, profile_props);
  base::win::ValidateShortcut(main_shortcut_path, main_props);
  base::win::ValidateShortcut(fake_profile_shortcut_path, main_props);

  // Subsequent runs should not re-migrate already updated shortcuts.
  MigrateTaskbarPinsCallback(/*pins_path=*/base::FilePath(),
                             /*implicit_apps_path=*/base::FilePath(),
                             /*start_menu_path=*/temp_dir_.GetPath());
  histogram_tester.ExpectBucketCount("Windows.TaskbarShortcutMigrationCount", 0,
                                     1);
}

TEST_F(ShellIntegrationWinMigrateShortcutTest, GetIsPinnedToTaskbar3StateTest) {
  base::ScopedPathOverride exe_override(base::FILE_EXE, chrome_exe_,
                                        /*is_absolute=*/true, /*create=*/false);
  base::ScopedPathOverride taskbar_override(base::DIR_TASKBAR_PINS,
                                            temp_dir_.GetPath());
  base::ScopedPathOverride implicit_override(base::DIR_IMPLICIT_APP_SHORTCUTS,
                                             temp_dir_sub_dir_.GetPath());

  // 1. Initial state: No shortcuts exist -> kNotPinned.
  EXPECT_EQ(IsPinnedToTaskbarResult::kNotPinned, GetIsPinnedToTaskbar3State());

  // 2. Add chrome.exe shortcut to Taskbar directory.
  base::win::ShortcutProperties chrome_props;
  chrome_props.set_target(chrome_exe_);
  ASSERT_TRUE(base::win::CreateOrUpdateShortcutLink(
      temp_dir_.GetPath().Append(L"Chrome.lnk"), chrome_props,
      base::win::ShortcutOperation::kCreateAlways));

  EXPECT_NE(IsPinnedToTaskbarResult::kPinned, GetIsPinnedToTaskbar3State());
}

TEST_F(ShellIntegrationWinMigrateShortcutTest,
       GetIsPinnedToTaskbar3StateFailuresTest) {
  // Failure: Both taskbar and implicit app shortcut paths fail to resolve.
  base::ScopedPathOverride exe_override(
      base::FILE_EXE, chrome_exe_, /*is_absolute=*/true, /*create=*/false);
  base::ScopedPathOverride taskbar_override(base::DIR_TASKBAR_PINS,
                                            base::FilePath(),
                                            /*should_skip_check=*/true);
  base::ScopedPathOverride implicit_override(base::DIR_IMPLICIT_APP_SHORTCUTS,
                                             base::FilePath(),
                                             /*should_skip_check=*/true);

  EXPECT_EQ(IsPinnedToTaskbarResult::kFailure, GetIsPinnedToTaskbar3State());
}

TEST(ShellIntegrationWinTest, GetAppModelIdForProfileTest) {
  const std::wstring base_app_id(install_static::GetBaseAppId());

  // Empty profile path should get chrome::kBrowserAppID
  std::wstring app_name = L"app";
  std::wstring expected_model_id_without_profile =
      base_app_id + L"." + app_name;
  base::FilePath empty_path;
  EXPECT_EQ(expected_model_id_without_profile,
            GetAppUserModelIdForApp(app_name, empty_path));

  // Default profile path should get chrome::kBrowserAppID
  base::FilePath default_user_data_dir;
  chrome::GetDefaultUserDataDirectory(&default_user_data_dir);
  base::FilePath default_profile_path =
      default_user_data_dir.AppendASCII(chrome::kInitialProfile);
  EXPECT_EQ(expected_model_id_without_profile,
            GetAppUserModelIdForApp(app_name, default_profile_path));

  // Non-default profile path should get chrome::kBrowserAppID joined with
  // profile info.
  base::FilePath profile_path(FILE_PATH_LITERAL("root"));
  profile_path = profile_path.Append(FILE_PATH_LITERAL("udd"));
  profile_path = profile_path.Append(FILE_PATH_LITERAL("User Data - Test"));
  EXPECT_EQ(expected_model_id_without_profile + L".udd.UserDataTest",
            GetAppUserModelIdForApp(app_name, profile_path));
}

namespace {

constexpr wchar_t kUrlAssociationsKeyPath[] =
    L"SOFTWARE\\Microsoft\\Windows\\Shell\\Associations\\UrlAssociations";
constexpr std::wstring_view kUserChoiceSuffix = L"\\UserChoice";
constexpr std::wstring_view kUserChoiceLatestProgIdSuffix =
    L"\\UserChoiceLatest\\ProgId";

constexpr std::wstring_view kBrowserSchemes[] = {L"http", L"https"};
constexpr std::wstring_view kMailtoScheme[] = {L"mailto"};

std::wstring UrlAssociationPath(std::wstring_view scheme,
                                std::wstring_view suffix) {
  return base::StrCat({kUrlAssociationsKeyPath, L"\\", scheme, suffix});
}

std::wstring GetExpectedChromeBrowserProgId() {
  return base::StrCat({install_static::GetBrowserProgIdPrefix(),
                       ShellUtil::GetCurrentInstallationSuffix(
                           base::PathService::CheckedGet(base::FILE_EXE))});
}

void CreateHkcuKey(base::wcstring_view path) {
  base::win::RegKey key;
  ASSERT_EQ(key.Create(HKEY_CURRENT_USER, path.c_str(), KEY_WRITE),
            ERROR_SUCCESS);
}

void CreateAndWriteHkcuProgId(base::wcstring_view path,
                              base::wcstring_view prog_id) {
  base::win::RegKey key;
  ASSERT_EQ(key.Create(HKEY_CURRENT_USER, path.c_str(), KEY_WRITE),
            ERROR_SUCCESS);
  ASSERT_EQ(key.WriteValue(L"ProgId", prog_id.c_str()), ERROR_SUCCESS);
}

void WriteHkcuProgIdToExistingKey(base::wcstring_view path,
                                  base::wcstring_view prog_id) {
  base::win::RegKey key;
  ASSERT_EQ(key.Open(HKEY_CURRENT_USER, path.c_str(), KEY_WRITE),
            ERROR_SUCCESS);
  ASSERT_EQ(key.WriteValue(L"ProgId", prog_id.c_str()), ERROR_SUCCESS);
}

class OpenSystemSettingsHelperRegistryTest : public testing::Test {
 protected:
  OpenSystemSettingsHelperRegistryTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        kOpenSystemSettingsWatchUrlAssociations,
        {{kOpenSystemSettingsQuietPeriod.name, "0ms"}});
  }

  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_CURRENT_USER));
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_LOCAL_MACHINE));
    chrome_prog_id_ = GetExpectedChromeBrowserProgId();
    ASSERT_FALSE(chrome_prog_id_.empty());
  }

  void BeginMonitor(base::span<const std::wstring_view> schemes,
                    base::OnceClosure on_finished_callback) {
    BeginSystemSettingsMonitorForTesting(
        schemes, std::move(on_finished_callback),
        base::BindRepeating(
            &OpenSystemSettingsHelperRegistryTest::ReadHkcuEffectiveProgId),
        /*watch_callback=*/{});
  }

  const std::wstring& chrome_prog_id() const { return chrome_prog_id_; }

 private:
  static std::optional<std::wstring> ReadHkcuEffectiveProgId(
      std::wstring_view scheme) {
    const std::wstring path =
        UrlAssociationPath(scheme, kUserChoiceLatestProgIdSuffix);
    base::win::RegKey key;
    std::wstring prog_id;
    if (key.Open(HKEY_CURRENT_USER, path.c_str(), KEY_QUERY_VALUE) ==
            ERROR_SUCCESS &&
        key.ReadValue(L"ProgId", &prog_id) == ERROR_SUCCESS) {
      return prog_id;
    }
    return std::nullopt;
  }

  registry_util::RegistryOverrideManager registry_override_manager_;
  std::wstring chrome_prog_id_;
  base::test::ScopedFeatureList feature_list_;
  base::test::SingleThreadTaskEnvironment task_environment_;
};

TEST_F(OpenSystemSettingsHelperRegistryTest,
       DetectsUserChoiceLatestWriteWithoutLegacyUserChoice) {
  // Create only the `UrlAssociations` root key (no per-scheme or `UserChoice`
  // subkeys yet) and verify newly created `UserChoiceLatest\ProgId` keys are
  // observed when switching to Chrome.
  ASSERT_NO_FATAL_FAILURE(CreateHkcuKey(kUrlAssociationsKeyPath));

  const std::wstring http_latest =
      UrlAssociationPath(L"http", kUserChoiceLatestProgIdSuffix);
  const std::wstring https_latest =
      UrlAssociationPath(L"https", kUserChoiceLatestProgIdSuffix);

  base::test::TestFuture<void> chrome_finished;
  BeginMonitor(kBrowserSchemes, chrome_finished.GetCallback());
  ASSERT_NO_FATAL_FAILURE(
      CreateAndWriteHkcuProgId(http_latest, chrome_prog_id()));
  ASSERT_NO_FATAL_FAILURE(
      CreateAndWriteHkcuProgId(https_latest, chrome_prog_id()));
  ASSERT_TRUE(chrome_finished.Wait());

  // Then verify switching existing `UserChoiceLatest\ProgId` keys to a
  // non-Chrome browser (`FirefoxURL`).
  base::test::TestFuture<void> firefox_finished;
  BeginMonitor(kBrowserSchemes, firefox_finished.GetCallback());
  ASSERT_NO_FATAL_FAILURE(
      WriteHkcuProgIdToExistingKey(http_latest, L"FirefoxURL"));
  ASSERT_NO_FATAL_FAILURE(
      WriteHkcuProgIdToExistingKey(https_latest, L"FirefoxURL"));
  EXPECT_TRUE(firefox_finished.Wait());
}

TEST_F(OpenSystemSettingsHelperRegistryTest,
       SupportsSingleSchemeProtocolCaller) {
  const std::wstring mailto_latest =
      UrlAssociationPath(L"mailto", kUserChoiceLatestProgIdSuffix);
  ASSERT_NO_FATAL_FAILURE(
      CreateAndWriteHkcuProgId(mailto_latest, L"OldMailApp"));

  // Use a non-Chrome ProgId so completion exercises the changed-ProgId path
  // rather than short-circuiting on Chrome default equality.
  base::test::TestFuture<void> finished;
  BeginMonitor(kMailtoScheme, finished.GetCallback());
  ASSERT_NO_FATAL_FAILURE(
      WriteHkcuProgIdToExistingKey(mailto_latest, L"NewMailApp"));
  EXPECT_TRUE(finished.Wait());
}

class OpenSystemSettingsHelperStateMachineTest : public testing::Test {
 protected:
  OpenSystemSettingsHelperStateMachineTest() {
    feature_list_.InitAndEnableFeature(kOpenSystemSettingsWatchUrlAssociations);
  }

  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_CURRENT_USER));
    ASSERT_NO_FATAL_FAILURE(
        registry_override_manager_.OverrideRegistry(HKEY_LOCAL_MACHINE));
    chrome_prog_id_ = GetExpectedChromeBrowserProgId();
    ASSERT_FALSE(chrome_prog_id_.empty());

    available_keys_ = {std::wstring(kUrlAssociationsKeyPath),
                       UrlAssociationPath(L"http", kUserChoiceSuffix),
                       UrlAssociationPath(L"https", kUserChoiceSuffix)};
    SetEffectiveProgId(L"http", L"MSEdgeHTM");
    SetEffectiveProgId(L"https", L"MSEdgeHTM");
  }

  void TearDown() override {
    if (!HasFailure()) {
      EXPECT_TRUE(active_monitor_ids_.empty());
      EXPECT_TRUE(pending_callbacks_.empty());
    }
  }

  void BeginMonitor(
      base::OnceClosure on_finished_callback,
      base::span<const std::wstring_view> schemes = kBrowserSchemes) {
    const int monitor_id = next_monitor_id_++;
    active_monitor_ids_.insert(monitor_id);
    BeginSystemSettingsMonitorForTesting(
        schemes,
        base::BindOnce(
            &OpenSystemSettingsHelperStateMachineTest::OnMonitorFinished,
            base::Unretained(this), monitor_id,
            std::move(on_finished_callback)),
        base::BindLambdaForTesting(
            [this](std::wstring_view scheme) -> std::optional<std::wstring> {
              ++prog_id_query_count_;
              const auto it = effective_prog_ids_.find(scheme);
              return it != effective_prog_ids_.end() ? it->second
                                                     : std::nullopt;
            }),
        base::BindLambdaForTesting(
            [this, monitor_id](std::wstring_view key_path,
                               base::OnceClosure on_change_callback) {
              ++arm_counts_[key_path];
              if (!available_keys_.contains(key_path)) {
                return false;
              }
              pending_callbacks_[key_path].push_back(
                  {monitor_id, std::move(on_change_callback)});
              return true;
            }));
  }

  void SetKeyAvailable(std::wstring_view key_path, bool available) {
    if (available) {
      available_keys_.emplace(key_path);
    } else {
      available_keys_.erase(key_path);
    }
  }

  void SetEffectiveProgId(std::wstring_view scheme,
                          std::optional<std::wstring> prog_id) {
    effective_prog_ids_[scheme] = std::move(prog_id);
  }

  void SimulateKeyWrite(std::wstring_view key_path) {
    auto it = pending_callbacks_.find(key_path);
    ASSERT_TRUE(it != pending_callbacks_.end());
    std::vector<PendingWatch> watches = std::move(it->second);
    pending_callbacks_.erase(it);
    ASSERT_FALSE(watches.empty());
    for (PendingWatch& watch : watches) {
      if (active_monitor_ids_.contains(watch.monitor_id)) {
        ASSERT_TRUE(watch.callback);
        std::move(watch.callback).Run();
      }
    }
  }

  void SimulateRootWrite() { SimulateKeyWrite(kUrlAssociationsKeyPath); }

  void WriteSchemeProgId(std::wstring_view scheme,
                         std::optional<std::wstring> prog_id) {
    SetEffectiveProgId(scheme, std::move(prog_id));
    SimulateRootWrite();
  }

  void AdvanceQuietPeriod() {
    task_environment_.FastForwardBy(kOpenSystemSettingsQuietPeriod.Get());
  }

  int GetArmCount(std::wstring_view key_path) const {
    const auto it = arm_counts_.find(key_path);
    return it != arm_counts_.end() ? it->second : 0;
  }

  int prog_id_query_count() const { return prog_id_query_count_; }
  const std::wstring& chrome_prog_id() const { return chrome_prog_id_; }
  base::test::SingleThreadTaskEnvironment& task_environment() {
    return task_environment_;
  }

 private:
  struct PendingWatch {
    int monitor_id;
    base::OnceClosure callback;
  };

  void OnMonitorFinished(int monitor_id, base::OnceClosure callback) {
    active_monitor_ids_.erase(monitor_id);
    for (auto it = pending_callbacks_.begin();
         it != pending_callbacks_.end();) {
      std::erase_if(it->second, [monitor_id](const PendingWatch& watch) {
        return watch.monitor_id == monitor_id;
      });
      if (it->second.empty()) {
        it = pending_callbacks_.erase(it);
      } else {
        ++it;
      }
    }
    std::move(callback).Run();
  }

  registry_util::RegistryOverrideManager registry_override_manager_;
  std::wstring chrome_prog_id_;
  base::test::ScopedFeatureList feature_list_;
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::flat_set<std::wstring> available_keys_;
  base::flat_set<int> active_monitor_ids_;
  base::flat_map<std::wstring, std::vector<PendingWatch>> pending_callbacks_;
  base::flat_map<std::wstring, int> arm_counts_;
  base::flat_map<std::wstring, std::optional<std::wstring>> effective_prog_ids_;
  int next_monitor_id_ = 0;
  int prog_id_query_count_ = 0;
};

TEST_F(OpenSystemSettingsHelperStateMachineTest,
       WatchesLegacyUserChoiceKeysWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(
      kOpenSystemSettingsWatchUrlAssociations);

  const std::wstring http_legacy =
      UrlAssociationPath(L"http", kUserChoiceSuffix);
  const std::wstring https_legacy =
      UrlAssociationPath(L"https", kUserChoiceSuffix);

  base::test::TestFuture<void> finished;
  BeginMonitor(finished.GetCallback());
  EXPECT_EQ(GetArmCount(http_legacy), 1);
  EXPECT_EQ(GetArmCount(https_legacy), 1);
  EXPECT_EQ(GetArmCount(kUrlAssociationsKeyPath), 0);

  SimulateKeyWrite(http_legacy);
  EXPECT_FALSE(finished.IsReady());
  SimulateKeyWrite(https_legacy);
  EXPECT_TRUE(finished.IsReady());
}

TEST_F(OpenSystemSettingsHelperStateMachineTest,
       CoalescesSubtreeWriteBurstAcrossQuietPeriod) {
  const base::TimeDelta quiet_period = kOpenSystemSettingsQuietPeriod.Get();
  ASSERT_GT(quiet_period, base::Milliseconds(10));

  base::test::TestFuture<void> finished;
  BeginMonitor(finished.GetCallback());
  EXPECT_EQ(GetArmCount(kUrlAssociationsKeyPath), 1);

  // Set both schemes to Chrome before the second write so a non-resetting
  // (leading-edge) timer would conclude early.
  SimulateRootWrite();
  EXPECT_EQ(GetArmCount(kUrlAssociationsKeyPath), 2);
  task_environment().FastForwardBy(quiet_period - base::Milliseconds(10));
  EXPECT_FALSE(finished.IsReady());

  SetEffectiveProgId(L"https", chrome_prog_id());
  WriteSchemeProgId(L"http", chrome_prog_id());
  EXPECT_EQ(GetArmCount(kUrlAssociationsKeyPath), 3);
  task_environment().FastForwardBy(quiet_period - base::Milliseconds(1));
  EXPECT_FALSE(finished.IsReady());

  task_environment().FastForwardBy(base::Milliseconds(1));
  EXPECT_TRUE(finished.IsReady());
}

TEST_F(OpenSystemSettingsHelperStateMachineTest,
       ConcludesEarlyWhenAllSchemesDefaultEvenIfOnlyOneSchemeChanged) {
  // `https` is already Chrome before Settings opens; only `http` changes.
  SetEffectiveProgId(L"https", chrome_prog_id());

  base::test::TestFuture<void> finished;
  BeginMonitor(finished.GetCallback());
  WriteSchemeProgId(L"http", chrome_prog_id());
  AdvanceQuietPeriod();
  EXPECT_TRUE(finished.IsReady());
}

TEST_F(OpenSystemSettingsHelperStateMachineTest,
       WaitsForAllSchemesWhenSetOneByOne) {
  base::test::TestFuture<void> finished;
  BeginMonitor(finished.GetCallback());

  WriteSchemeProgId(L"http", chrome_prog_id());
  AdvanceQuietPeriod();
  EXPECT_FALSE(finished.IsReady());

  task_environment().FastForwardBy(base::Seconds(5));
  EXPECT_FALSE(finished.IsReady());

  WriteSchemeProgId(L"https", chrome_prog_id());
  AdvanceQuietPeriod();
  EXPECT_TRUE(finished.IsReady());
}

TEST_F(OpenSystemSettingsHelperStateMachineTest,
       IgnoresBenignWritesAndUnconfirmedQueries) {
  base::test::TestFuture<void> finished;
  BeginMonitor(finished.GetCallback());

  // Unrelated or benign write short-circuits on the first unchanged scheme.
  const int queries_after_begin = prog_id_query_count();
  SimulateRootWrite();
  AdvanceQuietPeriod();
  EXPECT_FALSE(finished.IsReady());
  EXPECT_EQ(prog_id_query_count(), queries_after_begin + 1);

  // Setting `http` to Chrome followed by a benign write, an empty ProgId, or a
  // query failure (`std::nullopt`) on `https` must keep waiting.
  WriteSchemeProgId(L"http", chrome_prog_id());
  AdvanceQuietPeriod();
  EXPECT_FALSE(finished.IsReady());

  SimulateRootWrite();
  AdvanceQuietPeriod();
  EXPECT_FALSE(finished.IsReady());

  WriteSchemeProgId(L"https", L"");
  AdvanceQuietPeriod();
  EXPECT_FALSE(finished.IsReady());

  WriteSchemeProgId(L"https", std::nullopt);
  AdvanceQuietPeriod();
  EXPECT_FALSE(finished.IsReady());

  // Once `https` settles on a confirmed different ProgId, conclude early.
  WriteSchemeProgId(L"https", L"FirefoxURL");
  AdvanceQuietPeriod();
  EXPECT_TRUE(finished.IsReady());

  // Unknown initial ProgIds (`std::nullopt`) must not trigger early non-default
  // on benign writes once queries succeed later, though Chrome still concludes.
  SetEffectiveProgId(L"http", std::nullopt);
  SetEffectiveProgId(L"https", std::nullopt);
  base::test::TestFuture<void> unknown_initial_finished;
  BeginMonitor(unknown_initial_finished.GetCallback());

  SetEffectiveProgId(L"http", L"MSEdgeHTM");
  WriteSchemeProgId(L"https", L"MSEdgeHTM");
  AdvanceQuietPeriod();
  EXPECT_FALSE(unknown_initial_finished.IsReady());

  SetEffectiveProgId(L"http", chrome_prog_id());
  WriteSchemeProgId(L"https", chrome_prog_id());
  AdvanceQuietPeriod();
  EXPECT_TRUE(unknown_initial_finished.IsReady());
}

TEST_F(OpenSystemSettingsHelperStateMachineTest,
       ConcludesNotDefaultEarlyWhenUserSelectsAnotherBrowser) {
  base::test::TestFuture<void> finished;
  BeginMonitor(finished.GetCallback());

  SetEffectiveProgId(L"http", L"FirefoxURL");
  WriteSchemeProgId(L"https", L"FirefoxURL");
  AdvanceQuietPeriod();
  EXPECT_TRUE(finished.IsReady());
}

TEST_F(OpenSystemSettingsHelperStateMachineTest,
       FallsBackToTwoMinuteTimerWhenNoChangesOrMissingRootKey) {
  base::test::TestFuture<void> no_change_finished;
  BeginMonitor(no_change_finished.GetCallback());
  task_environment().FastForwardBy(base::Minutes(2) - base::Milliseconds(1));
  EXPECT_FALSE(no_change_finished.IsReady());
  task_environment().FastForwardBy(base::Milliseconds(1));
  EXPECT_TRUE(no_change_finished.IsReady());

  // When the `UrlAssociations` root key cannot be watched, skip initial ProgId
  // queries and wait for the 2-minute fallback timer.
  SetKeyAvailable(kUrlAssociationsKeyPath, false);
  const int queries_before = prog_id_query_count();
  base::test::TestFuture<void> missing_key_finished;
  BeginMonitor(missing_key_finished.GetCallback());
  EXPECT_EQ(prog_id_query_count(), queries_before);
  task_environment().FastForwardBy(base::Minutes(2) - base::Milliseconds(1));
  EXPECT_FALSE(missing_key_finished.IsReady());
  task_environment().FastForwardBy(base::Milliseconds(1));
  EXPECT_TRUE(missing_key_finished.IsReady());
}

TEST_F(OpenSystemSettingsHelperStateMachineTest,
       ConcludesEvenIfRearmFailsAfterConfirmedChange) {
  SetEffectiveProgId(L"mailto", L"OldMailApp");
  base::test::TestFuture<void> finished;
  BeginMonitor(finished.GetCallback(), kMailtoScheme);

  SetKeyAvailable(kUrlAssociationsKeyPath, false);
  WriteSchemeProgId(L"mailto", L"NewMailApp");
  AdvanceQuietPeriod();
  EXPECT_TRUE(finished.IsReady());
}

TEST_F(OpenSystemSettingsHelperStateMachineTest,
       SupportsConcurrentMonitorsAndReentrantBegin) {
  SetEffectiveProgId(L"mailto", L"OldMailApp");

  base::test::TestFuture<void> browser_finished;
  BeginMonitor(browser_finished.GetCallback());

  base::test::TestFuture<void> mailto_finished;
  base::test::TestFuture<void> reentrant_finished;
  BeginMonitor(base::BindLambdaForTesting([&]() {
                 mailto_finished.SetValue();
                 BeginMonitor(reentrant_finished.GetCallback(), kMailtoScheme);
               }),
               kMailtoScheme);

  // Changing `mailto` concludes only the `mailto` monitor, which re-entrantly
  // starts a new monitor while the concurrent browser monitor stays active.
  WriteSchemeProgId(L"mailto", L"NewMailApp");
  AdvanceQuietPeriod();
  EXPECT_TRUE(mailto_finished.IsReady());
  EXPECT_FALSE(browser_finished.IsReady());
  EXPECT_FALSE(reentrant_finished.IsReady());

  // Switching `http` and `https` to Chrome concludes the browser monitor
  // without disturbing the re-entrantly started `mailto` monitor.
  SetEffectiveProgId(L"https", chrome_prog_id());
  WriteSchemeProgId(L"http", chrome_prog_id());
  AdvanceQuietPeriod();
  EXPECT_TRUE(browser_finished.IsReady());
  EXPECT_FALSE(reentrant_finished.IsReady());

  // The re-entrantly started monitor still runs to its 2-minute fallback.
  task_environment().FastForwardBy(base::Minutes(2));
  EXPECT_TRUE(reentrant_finished.IsReady());
}

// Sequence-bound harness owning one monitor and its fake registry watch on a
// dedicated `SequencedTaskRunner`.
class SequenceMonitorHarness {
 public:
  SequenceMonitorHarness(scoped_refptr<base::SequencedTaskRunner> runner,
                         std::wstring initial_prog_id)
      : runner_(std::move(runner)), prog_id_(std::move(initial_prog_id)) {}

  SequenceMonitorHarness(const SequenceMonitorHarness&) = delete;
  SequenceMonitorHarness& operator=(const SequenceMonitorHarness&) = delete;
  ~SequenceMonitorHarness() = default;

  void Start(std::vector<std::wstring> schemes,
             base::OnceCallback<void(bool)> on_finished) {
    const std::vector<std::wstring_view> scheme_views(schemes.begin(),
                                                      schemes.end());
    BeginSystemSettingsMonitorForTesting(
        scheme_views,
        base::BindOnce(&SequenceMonitorHarness::OnFinished,
                       base::Unretained(this), std::move(on_finished)),
        base::BindRepeating(&SequenceMonitorHarness::GetProgId,
                            base::Unretained(this)),
        base::BindRepeating(&SequenceMonitorHarness::WatchKey,
                            base::Unretained(this)));
  }

  bool TriggerChange(std::wstring new_prog_id) {
    prog_id_ = std::move(new_prog_id);
    if (!trigger_watch_) {
      return false;
    }
    std::move(trigger_watch_).Run();
    return true;
  }

 private:
  std::optional<std::wstring> GetProgId(std::wstring_view) const {
    return prog_id_;
  }

  bool WatchKey(std::wstring_view, base::OnceClosure on_change) {
    if (trigger_watch_) {
      return false;
    }
    trigger_watch_ = std::move(on_change);
    return true;
  }

  void OnFinished(base::OnceCallback<void(bool)> on_finished) {
    const bool on_expected_sequence = runner_->RunsTasksInCurrentSequence();
    // Clear the pending watch on the originating sequence after completion.
    trigger_watch_.Reset();
    std::move(on_finished).Run(on_expected_sequence);
  }

  scoped_refptr<base::SequencedTaskRunner> runner_;
  std::wstring prog_id_;
  base::OnceClosure trigger_watch_;
};

TEST(OpenSystemSettingsHelperCrossSequenceTest,
     SupportsIndependentMonitorsOnDifferentSequences) {
  registry_util::RegistryOverrideManager registry_override_manager;
  ASSERT_NO_FATAL_FAILURE(
      registry_override_manager.OverrideRegistry(HKEY_CURRENT_USER));
  ASSERT_NO_FATAL_FAILURE(
      registry_override_manager.OverrideRegistry(HKEY_LOCAL_MACHINE));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kOpenSystemSettingsWatchUrlAssociations,
      {{kOpenSystemSettingsQuietPeriod.name, "0ms"}});
  base::test::TaskEnvironment task_environment;

  const scoped_refptr<base::SequencedTaskRunner> runner_a =
      base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()});
  const scoped_refptr<base::SequencedTaskRunner> runner_b =
      base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()});

  base::SequenceBound<SequenceMonitorHarness> harness_a(
      runner_a, runner_a, std::wstring(L"OldAppA"));
  base::SequenceBound<SequenceMonitorHarness> harness_b(
      runner_b, runner_b, std::wstring(L"OldAppB"));

  base::test::TestFuture<void> started_a;
  base::test::TestFuture<void> started_b;
  base::test::TestFuture<bool> finished_a;
  base::test::TestFuture<bool> finished_b;

  harness_a.AsyncCall(&SequenceMonitorHarness::Start)
      .WithArgs(std::vector<std::wstring>{L"http", L"https"},
                finished_a.GetSequenceBoundCallback())
      .Then(started_a.GetCallback());
  harness_b.AsyncCall(&SequenceMonitorHarness::Start)
      .WithArgs(std::vector<std::wstring>{L"mailto"},
                finished_b.GetSequenceBoundCallback())
      .Then(started_b.GetCallback());

  ASSERT_TRUE(started_a.Wait());
  ASSERT_TRUE(started_b.Wait());

  // Both monitors are active simultaneously on different sequences. Triggering
  // monitor A must conclude A on `runner_a` without affecting monitor B.
  base::test::TestFuture<bool> triggered_a;
  harness_a.AsyncCall(&SequenceMonitorHarness::TriggerChange)
      .WithArgs(std::wstring(L"NewAppA"))
      .Then(triggered_a.GetCallback());
  ASSERT_TRUE(triggered_a.Wait());
  ASSERT_TRUE(triggered_a.Get());
  ASSERT_TRUE(finished_a.Wait());
  EXPECT_TRUE(finished_a.Get());
  task_environment.RunUntilIdle();
  EXPECT_FALSE(finished_b.IsReady());

  // Monitor B still completes independently on `runner_b`.
  base::test::TestFuture<bool> triggered_b;
  harness_b.AsyncCall(&SequenceMonitorHarness::TriggerChange)
      .WithArgs(std::wstring(L"NewAppB"))
      .Then(triggered_b.GetCallback());
  ASSERT_TRUE(triggered_b.Wait());
  ASSERT_TRUE(triggered_b.Get());
  ASSERT_TRUE(finished_b.Wait());
  EXPECT_TRUE(finished_b.Get());

  // Flush `SequenceBound` destruction on `runner_a`/`runner_b` before
  // `task_environment` tears down.
  harness_a.SynchronouslyResetForTest();
  harness_b.SynchronouslyResetForTest();
}

}  // namespace

}  // namespace win

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST(ShellIntegrationWinTest, GetDirectLaunchUrlScheme) {
  std::string scheme = GetDirectLaunchUrlScheme();
  // For branded builds, the scheme should either be "google-chrome"
  // (primary install mode) or empty (secondary/side-by-side install modes)
  // for security reasons.
  if (install_static::InstallDetails::Get().is_primary_mode()) {
    EXPECT_EQ(scheme, "google-chrome");
  } else {
    EXPECT_EQ(scheme, std::string());
  }
}
#else  // !BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST(ShellIntegrationWinTest, GetDirectLaunchUrlSchemeUnbranded) {
  EXPECT_EQ("chromium", GetDirectLaunchUrlScheme());
}
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

}  // namespace shell_integration
