// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/os_integration/web_app_handler_registration_utils_win.h"

#include <memory>
#include <optional>
#include <string>

#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "base/test/test_reg_util_win.h"
#include "base/win/registry.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/installer/util/shell_util.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace web_app {

namespace {

constexpr unsigned int kMaxProgIdLen = 39;
constexpr char kAppId1[] = "app_id12345678901234567890123456789012345678901234";
constexpr char kAppId2[] = "different_appid";

// Writes `HKCU\Software\Classes\<prog_id>`. If `command` has a value, also
// writes it as the default value of `shell\open\command`.
void WriteProgIdKey(const std::wstring& prog_id,
                    const std::optional<std::wstring>& command) {
  std::wstring key_path =
      base::StrCat({ShellUtil::kRegClasses, L"\\", prog_id});
  base::win::RegKey key;
  ASSERT_EQ(key.Create(HKEY_CURRENT_USER, key_path.c_str(), KEY_WRITE),
            ERROR_SUCCESS);
  if (!command.has_value()) {
    return;
  }
  key_path += ShellUtil::kRegShellOpen;
  ASSERT_EQ(key.Create(HKEY_CURRENT_USER, key_path.c_str(), KEY_WRITE),
            ERROR_SUCCESS);
  ASSERT_EQ(key.WriteValue(L"", command->c_str()), ERROR_SUCCESS);
}

}  // namespace

class WebAppHandlerRegistrationUtilsWinTest : public testing::Test {
 protected:
  WebAppHandlerRegistrationUtilsWinTest() = default;

  void SetUp() override {
    // Set up fake windows registry
    ASSERT_NO_FATAL_FAILURE(
        registry_override_.OverrideRegistry(HKEY_LOCAL_MACHINE));
    ASSERT_NO_FATAL_FAILURE(
        registry_override_.OverrideRegistry(HKEY_CURRENT_USER));
    testing_profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(testing_profile_manager_->SetUp());
    profile_ =
        testing_profile_manager_->CreateTestingProfile(chrome::kInitialProfile);
  }
  void TearDown() override {
    profile_ = nullptr;
    testing_profile_manager_->DeleteAllTestingProfiles();
  }

  Profile* profile() const { return profile_; }
  ProfileManager* profile_manager() const {
    return testing_profile_manager_->profile_manager();
  }
  TestingProfileManager* testing_profile_manager() const {
    return testing_profile_manager_.get();
  }
  const webapps::AppId& app_id() const { return app_id_; }
  const std::wstring& app_name() const { return app_name_; }

  // Adds a launcher file and OS registry entries for the given app parameters.
  void RegisterApp(const webapps::AppId& app_id,
                   const std::wstring& app_name,
                   const std::wstring& app_name_extension,
                   const base::FilePath& profile_path) {
    base::FilePath web_app_path(
        GetOsIntegrationResourcesDirectoryForApp(profile_path, app_id, GURL()));

    std::optional<base::FilePath> launcher_path =
        CreateAppLauncherFile(app_name, app_name_extension, web_app_path);
    ASSERT_TRUE(launcher_path.has_value());

    base::CommandLine launcher_command =
        GetAppLauncherCommand(app_id, launcher_path.value(), profile_path);
    std::wstring prog_id = GetProgIdForApp(profile_path, app_id);
    std::wstring user_visible_app_name(app_name);
    user_visible_app_name.append(app_name_extension);

    base::FilePath icon_path =
        internals::GetIconFilePath(web_app_path, base::AsString16(app_name));

    ASSERT_TRUE(ShellUtil::AddApplicationClass(prog_id, launcher_command,
                                               user_visible_app_name,
                                               std::wstring(), icon_path));
  }

  // Tests that an app with |app_id| is registered with the expected name,
  // icon and extension.
  void TestRegisteredApp(const webapps::AppId& app_id,
                         const std::wstring& expected_app_name,
                         const std::wstring& expected_app_name_extension,
                         const base::FilePath& profile_path) {
    // Ensure that the OS registry contains the expected app name.
    std::wstring expected_user_visible_app_name(app_name());
    expected_user_visible_app_name.append(expected_app_name_extension);
    std::wstring app_progid = GetProgIdForApp(profile_path, app_id);
    ShellUtil::ApplicationInfo registered_app =
        ShellUtil::GetApplicationInfoForProgId(app_progid);

    EXPECT_EQ(expected_user_visible_app_name, registered_app.application_name);

    // Ensure that the OS registry contains the expected icon path.
    EXPECT_EQ(registered_app.application_icon_path,
              profile_path.Append(base::FilePath(FILE_PATH_LITERAL(
                  "Web Applications\\_crx_app_id\\app_name.ico"))));

    // Ensure that the launcher file contains the expected app name.
    base::FilePath registered_launcher_path =
        ShellUtil::GetApplicationPathForProgId(app_progid);
    ASSERT_TRUE(base::PathExists(registered_launcher_path));
    EXPECT_EQ(registered_launcher_path.BaseName(),
              base::FilePath(expected_user_visible_app_name.append(L".exe")));
  }

  // Runs `CheckAndUpdateExternalInstallations()` for `app_id()` from
  // `profile_path` and waits for the result.
  Result CheckAndUpdateExternalInstallationsAndWait(
      const base::FilePath& profile_path) {
    base::test::TestFuture<Result> future;
    CheckAndUpdateExternalInstallations(profile_path, app_id(),
                                        future.GetCallback());
    return future.Get();
  }

 private:
  registry_util::RegistryOverrideManager registry_override_;
  base::ScopedTempDir temp_version_dir_;
  content::BrowserTaskEnvironment task_environment_{
      content::BrowserTaskEnvironment::IO_MAINLOOP};
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<TestingProfileManager> testing_profile_manager_;
  const webapps::AppId app_id_ = "app_id";
  const std::wstring app_name_ = L"app_name";
};

TEST_F(WebAppHandlerRegistrationUtilsWinTest,
       GetAppNameExtensionForNextInstall) {
  // If no installations are present in any profile, the next app name extension
  // should be an empty string.
  std::wstring app_name_extension =
      GetAppNameExtensionForNextInstall(app_id(), profile()->GetPath());
  EXPECT_EQ(app_name_extension, std::wstring());

  // After registering an app, the next app name should include a
  // profile-specific extension.
  RegisterApp(app_id(), app_name(), app_name_extension, profile()->GetPath());
  Profile* profile2 =
      testing_profile_manager()->CreateTestingProfile("Profile 2");
  ProfileAttributesStorage& storage =
      profile_manager()->GetProfileAttributesStorage();
  ASSERT_EQ(2u, storage.GetNumberOfProfiles());

  app_name_extension =
      GetAppNameExtensionForNextInstall(app_id(), profile2->GetPath());
  EXPECT_EQ(app_name_extension, L" (Profile 2)");
}

// Test various attributes of ProgIds returned by GetAppIdForApp.
TEST_F(WebAppHandlerRegistrationUtilsWinTest, GetProgIdForApp) {
  // Create a long app_id and verify that the prog id is less than 39
  // characters, and only contains alphanumeric characters and non-leading '.'s.
  // See https://docs.microsoft.com/en-us/windows/win32/com/-progid--key.
  const std::wstring prog_id1 = GetProgIdForApp(profile()->GetPath(), kAppId1);
  EXPECT_LE(prog_id1.length(), kMaxProgIdLen);
  for (auto itr = prog_id1.begin(); itr != prog_id1.end(); itr++) {
    EXPECT_TRUE(base::IsAsciiAlphaNumeric(*itr) ||
                (*itr == '.' && itr != prog_id1.begin()));
  }
  // Check that different app ids in the same profile have different prog ids.
  EXPECT_NE(prog_id1, GetProgIdForApp(profile()->GetPath(), kAppId2));

  // Create a different profile, and verify that the prog id for the same app_id
  // in a different profile is different.
  const TestingProfile profile2;
  EXPECT_NE(prog_id1, GetProgIdForApp(profile2.GetPath(), kAppId1));
}

TEST_F(WebAppHandlerRegistrationUtilsWinTest, GetProgIdForAppFileHandler) {
  // Create a long app_id and file-extensions string, and verify that the prog
  // id is less than 39 characters and only contains alphanumeric characters
  // and non-leading '.'s.
  // See https://docs.microsoft.com/en-us/windows/win32/com/-progid--key.
  const std::set<std::string> file_extensions1 = {
      ".txt", ".csv", ".md", ".cc", ".h", ".mm", ".py", ".etc"};
  const std::wstring prog_id1 = GetProgIdForAppFileHandler(
      profile()->GetPath(), kAppId1, file_extensions1);
  EXPECT_LE(prog_id1.length(), kMaxProgIdLen);
  for (auto itr = prog_id1.begin(); itr != prog_id1.end(); itr++) {
    EXPECT_TRUE(base::IsAsciiAlphaNumeric(*itr) ||
                (*itr == '.' && itr != prog_id1.begin()));
  }
  // Check that different app ids in the same profile with the same file
  // extensions have different prog ids.
  EXPECT_NE(prog_id1, GetProgIdForAppFileHandler(profile()->GetPath(), kAppId2,
                                                 file_extensions1));

  // Create a different profile, and verify that the prog id for the same app_id
  // with the same file extensions in a different profile is different.
  const TestingProfile profile2;
  EXPECT_NE(prog_id1, GetProgIdForAppFileHandler(profile2.GetPath(), kAppId1,
                                                 file_extensions1));

  // Verify that the prog id for the same app_id and profile with different file
  // extensions is different.
  const std::set<std::string> file_extensions2 = {".jpg"};
  EXPECT_NE(GetProgIdForAppFileHandler(profile()->GetPath(), kAppId1,
                                       file_extensions1),
            GetProgIdForAppFileHandler(profile()->GetPath(), kAppId1,
                                       file_extensions2));

  // Verify that a prog id that includes file extensions is different from the
  // equivalent prog id without file extensions.
  EXPECT_NE(GetProgIdForApp(profile()->GetPath(), kAppId1),
            GetProgIdForAppFileHandler(profile()->GetPath(), kAppId1,
                                       file_extensions1));
}

TEST_F(WebAppHandlerRegistrationUtilsWinTest,
       CheckAndUpdateExternalInstallationsAfterRegistration) {
  // Register the same app to profile1 and profile2.
  Profile* profile1 = profile();
  RegisterApp(app_id(), app_name(), std::wstring(), profile1->GetPath());

  Profile* profile2 =
      testing_profile_manager()->CreateTestingProfile("Profile 2");

  std::wstring app_name_extension(
      GetAppNameExtensionForNextInstall(app_id(), profile2->GetPath()));
  RegisterApp(app_id(), app_name(), app_name_extension, profile2->GetPath());

  // Update installations external to profile 2 (i.e. profile1).
  CheckAndUpdateExternalInstallations(profile2->GetPath(), app_id(),
                                      base::DoNothing());
  base::ThreadPoolInstance::Get()->FlushForTesting();

  // Test that the profile1 installation is updated with a profile-specific
  // name.
  TestRegisteredApp(
      app_id(), app_name(),
      GetAppNameExtensionForNextInstall(app_id(), profile1->GetPath()),
      profile1->GetPath());
}

TEST_F(WebAppHandlerRegistrationUtilsWinTest,
       CheckAndUpdateExternalInstallationsAfterUnregistration) {
  // Create a profile-specific installation for an app without any duplicate
  // external installations. This is the state of a profile-specific app that
  // remains after its external duplicate is unregistered.
  RegisterApp(app_id(), app_name(), L" (Default)", profile()->GetPath());

  Profile* profile2 =
      testing_profile_manager()->CreateTestingProfile("Profile 2");
  CheckAndUpdateExternalInstallations(profile2->GetPath(), app_id(),
                                      base::DoNothing());
  base::ThreadPoolInstance::Get()->FlushForTesting();

  // Ensure that after updating from profile2 (which has no installation),
  // the single app installation is updated with a non profile-specific name.
  TestRegisteredApp(app_id(), app_name(), std::wstring(), profile()->GetPath());
}

TEST_F(WebAppHandlerRegistrationUtilsWinTest,
       CheckAndUpdateExternalInstallationsWithTwoExternalApps) {
  // Register the same profile-specific apps to profile1 and profile2.
  Profile* profile1 = profile();
  RegisterApp(app_id(), app_name(), L" (Default)", profile1->GetPath());
  TestRegisteredApp(app_id(), app_name(), L" (Default)", profile1->GetPath());

  Profile* profile2 =
      testing_profile_manager()->CreateTestingProfile("Profile 2");
  RegisterApp(app_id(), app_name(), L" (Profile 2)", profile2->GetPath());
  TestRegisteredApp(app_id(), app_name(), L" (Profile 2)", profile2->GetPath());

  Profile* profile3 =
      testing_profile_manager()->CreateTestingProfile("Profile 3");

  // Attempting updates from profile3 when there are already 2 app installations
  // in other profiles shouldn't change the original 2 installations since they
  // already have app-specific names.
  CheckAndUpdateExternalInstallations(profile3->GetPath(), app_id(),
                                      base::DoNothing());
  base::ThreadPoolInstance::Get()->FlushForTesting();

  TestRegisteredApp(app_id(), app_name(), L" (Default)", profile1->GetPath());
  TestRegisteredApp(app_id(), app_name(), L" (Profile 2)", profile2->GetPath());
}

TEST_F(WebAppHandlerRegistrationUtilsWinTest, CreateAppLauncherFile) {
  std::wstring app_name_extension = L" extension";
  std::optional<base::FilePath> launcher_path =
      CreateAppLauncherFile(app_name(), app_name_extension,
                            GetOsIntegrationResourcesDirectoryForApp(
                                profile()->GetPath(), app_id(), GURL()));
  EXPECT_TRUE(launcher_path.has_value());
  EXPECT_TRUE(base::PathExists(launcher_path.value()));

  std::wstring expected_user_visible_app_name(app_name());
  expected_user_visible_app_name.append(app_name_extension);
  EXPECT_EQ(launcher_path.value().BaseName(),
            base::FilePath(expected_user_visible_app_name.append(L".exe")));
}

// Test that invalid file name characters in app_name are replaced with ' '.
TEST_F(WebAppHandlerRegistrationUtilsWinTest, AppNameWithInvalidChars) {
  // '*' is an invalid char in Windows file names, so it should be replaced
  // with ' '.
  EXPECT_EQ(GetAppSpecificLauncherFilename(L"app*name"),
            base::FilePath(L"app name.exe"));
}

// Test that an app name that is a reserved filename on Windows has '_'
// prepended to it when used as a filename for its launcher.
TEST_F(WebAppHandlerRegistrationUtilsWinTest, AppNameIsReservedFilename) {
  // "con" is a reserved filename on Windows, so it should have '_' prepended.
  EXPECT_EQ(GetAppSpecificLauncherFilename(L"con"),
            base::FilePath(L"_con.exe"));
}

TEST_F(WebAppHandlerRegistrationUtilsWinTest, GetProgIdOwnership) {
  using State = ProgIdOwnershipState;
  const base::FilePath profile_path = profile()->GetPath();
  ASSERT_EQ(profile_path.BaseName().value(), L"Default");

  const struct {
    const wchar_t* prog_id;
    std::optional<std::wstring> command;
    State expected;
  } kTestCases[] = {
      {L"Test.Owned", L"a.exe --profile-directory=Default --app-id=app_id",
       State::kOwnedByApp},
      {L"Test.ProfileCase",
       L"a.exe --profile-directory=dEFAULT --app-id=app_id",
       State::kOwnedByApp},
      {L"Test.QuotedPaths",
       L"\"C:\\a b\\a.exe\" --user-data-dir=\"C:\\u d\" "
       L"--profile-directory=Default --app-id=app_id \"%1\"",
       State::kOwnedByApp},
      {L"Test.SingleArgument",
       L"a.exe --profile-directory=Default --app-id=app_id --single-argument "
       L"%1",
       State::kOwnedByApp},
      {L"Test.OtherApp", L"a.exe --profile-directory=Default --app-id=other",
       State::kOwnedByOther},
      {L"Test.OtherProfile",
       L"a.exe \"--profile-directory=Profile 2\" --app-id=app_id",
       State::kOwnedByOther},
      {L"Test.NoProfile", L"a.exe --app-id=app_id", State::kOwnedByOther},
      {L"Test.NoAppId", L"a.exe --profile-directory=Default",
       State::kOwnedByOther},
      {L"Test.EmptyCommand", L"", State::kOwnedByOther},
      {L"Test.NoCommand", std::nullopt, State::kOwnedByOther},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.prog_id);
    ASSERT_NO_FATAL_FAILURE(
        WriteProgIdKey(test_case.prog_id, test_case.command));
    EXPECT_EQ(GetProgIdOwnership(test_case.prog_id, profile_path, app_id()),
              test_case.expected);
    EXPECT_EQ(
        CanRegisterProgIdForApp(test_case.prog_id, profile_path, app_id()),
        test_case.expected != State::kOwnedByOther);
  }

  // A missing key is unregistered. An empty `prog_id` is never writable.
  const std::wstring prog_id = GetProgIdForApp(profile_path, app_id());
  EXPECT_EQ(GetProgIdOwnership(prog_id, profile_path, app_id()),
            State::kUnregistered);
  EXPECT_TRUE(CanRegisterProgIdForApp(prog_id, profile_path, app_id()));
  EXPECT_EQ(GetProgIdOwnership(L"", profile_path, app_id()),
            State::kOwnedByOther);
  EXPECT_FALSE(CanRegisterProgIdForApp(L"", profile_path, app_id()));

  // The app owns its own registration only in its own profile.
  RegisterApp(app_id(), app_name(), std::wstring(), profile_path);
  EXPECT_EQ(GetProgIdOwnership(prog_id, profile_path, app_id()),
            State::kOwnedByApp);
  EXPECT_EQ(GetProgIdOwnership(prog_id, profile_path, kAppId2),
            State::kOwnedByOther);
  Profile* profile2 =
      testing_profile_manager()->CreateTestingProfile("Profile 2");
  EXPECT_EQ(GetProgIdOwnership(prog_id, profile2->GetPath(), app_id()),
            State::kOwnedByOther);
}

// A ProgID that another app owns does not count as an installation of the app,
// and it is not renamed.
TEST_F(WebAppHandlerRegistrationUtilsWinTest,
       CheckAndUpdateExternalInstallationsSkipsProgIdOwnedByOtherApp) {
  const std::wstring prog_id = GetProgIdForApp(profile()->GetPath(), app_id());
  const std::optional<base::FilePath> other_launcher_path =
      CreateAppLauncherFile(L"other (Default)", L"",
                            GetOsIntegrationResourcesDirectoryForApp(
                                profile()->GetPath(), kAppId2, GURL()));
  ASSERT_TRUE(other_launcher_path.has_value());
  ASSERT_TRUE(ShellUtil::AddApplicationClass(
      prog_id,
      GetAppLauncherCommand(kAppId2, other_launcher_path.value(),
                            profile()->GetPath()),
      L"other (Default)", std::wstring(), base::FilePath()));

  Profile* profile2 =
      testing_profile_manager()->CreateTestingProfile("Profile 2");
  EXPECT_EQ(GetAppNameExtensionForNextInstall(app_id(), profile2->GetPath()),
            std::wstring());
  EXPECT_EQ(CheckAndUpdateExternalInstallationsAndWait(profile2->GetPath()),
            Result::kOk);

  EXPECT_EQ(ShellUtil::GetAppName(prog_id), L"other (Default)");
  EXPECT_EQ(ShellUtil::GetApplicationPathForProgId(prog_id),
            other_launcher_path.value());
  EXPECT_TRUE(base::PathExists(other_launcher_path.value()));
}

// A rename updates only the file handler ProgIDs that the app owns. It does not
// create a deleted key again, or change a ProgID of another app.
TEST_F(WebAppHandlerRegistrationUtilsWinTest,
       CheckAndUpdateExternalInstallationsUpdatesOnlyOwnedFileHandlerProgIds) {
  const base::FilePath profile_path = profile()->GetPath();
  RegisterApp(app_id(), app_name(), std::wstring(), profile_path);
  const std::wstring prog_id = GetProgIdForApp(profile_path, app_id());
  const std::wstring owned_prog_id =
      GetProgIdForAppFileHandler(profile_path, app_id(), {".txt"});
  const std::wstring deleted_prog_id =
      GetProgIdForAppFileHandler(profile_path, app_id(), {".doc"});
  const std::wstring other_prog_id =
      GetProgIdForAppFileHandler(profile_path, app_id(), {".md"});
  ASSERT_TRUE(ShellUtil::AddApplicationClass(
      owned_prog_id,
      GetAppLauncherCommand(app_id(),
                            ShellUtil::GetApplicationPathForProgId(prog_id),
                            profile_path),
      app_name(), std::wstring(), base::FilePath()));
  ASSERT_NO_FATAL_FAILURE(WriteProgIdKey(
      other_prog_id, L"a.exe --profile-directory=Default --app-id=other"));
  ASSERT_TRUE(ShellUtil::RegisterFileHandlerProgIdsForAppId(
      prog_id, {owned_prog_id, deleted_prog_id, other_prog_id}));

  Profile* profile2 =
      testing_profile_manager()->CreateTestingProfile("Profile 2");
  RegisterApp(app_id(), app_name(), L" (Profile 2)", profile2->GetPath());
  EXPECT_EQ(CheckAndUpdateExternalInstallationsAndWait(profile2->GetPath()),
            Result::kOk);

  TestRegisteredApp(app_id(), app_name(), L" (Default)", profile_path);
  EXPECT_EQ(ShellUtil::GetAppName(owned_prog_id), L"app_name (Default)");
  EXPECT_EQ(GetProgIdOwnership(deleted_prog_id, profile_path, app_id()),
            ProgIdOwnershipState::kUnregistered);
  EXPECT_EQ(GetProgIdOwnership(other_prog_id, profile_path, app_id()),
            ProgIdOwnershipState::kOwnedByOther);
  EXPECT_TRUE(ShellUtil::GetAppName(other_prog_id).empty());
}

// An external installation with no app name is not renamed.
TEST_F(WebAppHandlerRegistrationUtilsWinTest,
       CheckAndUpdateExternalInstallationsSkipsEmptyAppName) {
  RegisterApp(app_id(), app_name(), std::wstring(), profile()->GetPath());
  const std::wstring prog_id = GetProgIdForApp(profile()->GetPath(), app_id());
  const base::FilePath launcher_path =
      ShellUtil::GetApplicationPathForProgId(prog_id);
  base::win::RegKey application_key(
      HKEY_CURRENT_USER,
      base::StrCat(
          {ShellUtil::kRegClasses, L"\\", prog_id, ShellUtil::kRegApplication})
          .c_str(),
      KEY_SET_VALUE);
  ASSERT_EQ(application_key.DeleteValue(ShellUtil::kRegApplicationName),
            ERROR_SUCCESS);
  ASSERT_TRUE(ShellUtil::GetAppName(prog_id).empty());

  Profile* profile2 =
      testing_profile_manager()->CreateTestingProfile("Profile 2");
  RegisterApp(app_id(), app_name(), L" (Profile 2)", profile2->GetPath());
  EXPECT_EQ(CheckAndUpdateExternalInstallationsAndWait(profile2->GetPath()),
            Result::kOk);

  EXPECT_TRUE(ShellUtil::GetAppName(prog_id).empty());
  EXPECT_EQ(ShellUtil::GetApplicationPathForProgId(prog_id), launcher_path);
  EXPECT_TRUE(base::PathExists(launcher_path));
}

}  // namespace web_app
