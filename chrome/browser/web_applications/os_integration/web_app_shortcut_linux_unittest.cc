// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/os_integration/web_app_shortcut_linux.h"

#include <stddef.h>

#include <algorithm>
#include <cstdlib>
#include <map>
#include <string_view>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/nix/xdg_util.h"
#include "base/scoped_environment_variable_override.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "base/version_info/nix/version_extra_utils.h"
#include "build/config/linux/dbus/buildflags.h"
#include "chrome/browser/shell_integration_linux.h"
#include "chrome/browser/web_applications/os_integration/os_integration_test_override.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut.h"
#include "chrome/browser/web_applications/test/fake_environment.h"
#include "chrome/browser/web_applications/test/os_integration_test_override_impl.h"
#include "chrome/browser/web_applications/test/web_app_test.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/common/chrome_constants.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_family.h"
#include "ui/gfx/image/image_skia.h"
#include "url/gurl.h"

#if BUILDFLAG(USE_DBUS)
#include "components/dbus/utils/variant.h"
#endif

namespace web_app {

class WebAppShortcutLinuxTest : public base::test::WithFeatureOverride,
                                public WebAppTest {
 public:
  WebAppShortcutLinuxTest()
      : base::test::WithFeatureOverride(kWebAppsUseDynamicLauncherPortal) {
    // Use Chrome Stable's legacy submenu in both brandings.
    OsIntegrationTestOverrideImpl::Get()->environment()->Set(
        "CHROME_DESKTOP", "google-chrome.desktop");
  }

  // Makes both brandings use the desktop name google-chrome-beta.desktop.
  void UseBetaDesktopName() {
    FakeEnvironment* env = OsIntegrationTestOverrideImpl::Get()->environment();
    env->Set("CHROME_VERSION_EXTRA", "beta");
    env->Set("CHROME_DESKTOP", "google-chrome-beta.desktop");
  }

  // Records the argv of every xdg utility launch into `calls`, until the
  // returned runner resets the hook.
  [[nodiscard]] base::ScopedClosureRunner RecordXdgCalls(
      std::vector<std::vector<std::string>>& calls) {
    SetLaunchXdgUtilityForTesting(base::BindLambdaForTesting(
        [&calls](const std::vector<std::string>& argv, int* exit_code) -> bool {
          calls.push_back(argv);
          *exit_code = 0;
          return true;
        }));
    return base::ScopedClosureRunner(base::BindOnce(
        &SetLaunchXdgUtilityForTesting, LaunchXdgUtilityForTesting()));
  }

  base::FilePath CreateShortcutInPath(const base::FilePath& path) {
    EXPECT_TRUE(base::PathExists(path));
    base::FilePath shortcut_path = path.Append(GetTemplateFilename());
    EXPECT_TRUE(base::WriteFile(shortcut_path, ""));
    return shortcut_path;
  }

  void DeleteShortcutInPath(const base::FilePath& path) {
    EXPECT_TRUE(base::PathExists(path));
    base::FilePath shortcut_path = path.Append(GetTemplateFilename());
    EXPECT_TRUE(base::DeleteFile(shortcut_path));
  }

  std::unique_ptr<ShortcutInfo> GetShortcutInfo() {
    auto shortcut_info = std::make_unique<ShortcutInfo>();
    shortcut_info->app_id = GetAppId();
    shortcut_info->title = u"app";
    shortcut_info->profile_path =
        base::FilePath("/a/b/c").Append(GetProfilePath());
    gfx::ImageFamily image_family;
    SquareSizePx icon_size_in_px = GetDesiredIconSizesForShortcut().back();
    gfx::ImageSkia image_skia = CreateDefaultApplicationIcon(icon_size_in_px);
    image_family.Add(gfx::Image(image_skia));
    shortcut_info->favicon = std::move(image_family);
    return shortcut_info;
  }

  std::string GetAppId() { return std::string("test_extension"); }

  std::string GetTemplateFilename() {
    return std::string("chrome-test_extension-Profile_1.desktop");
  }

  std::string GetExpectedIconPath(
      std::string icon_name = "chrome-test_extension-Profile_1") {
    return OsIntegrationTestOverrideImpl::Get()
        ->xdg_data_home_dir()
        .Append("icons")
        .Append("hicolor")
        .Append("512x512")
        .Append("apps")
        .Append(base::FilePath(std::move(icon_name)).AddExtension("png"))
        .value();
  }

  base::FilePath GetProfilePath() { return base::FilePath("Profile 1"); }

  void ValidateDeleteApplicationsLaunchXdgUtility(
      const std::vector<std::string>& argv,
      int* exit_code) {
    EXPECT_TRUE(exit_code);
    *exit_code = 0;

    std::vector<std::string> expected_argv;
    expected_argv.push_back("xdg-desktop-menu");
    expected_argv.push_back("uninstall");
    expected_argv.push_back("--mode");
    expected_argv.push_back("user");
    expected_argv.push_back("chrome-apps.directory");
    expected_argv.push_back(GetTemplateFilename());

    EXPECT_EQ(argv, expected_argv);
  }

  void ValidateCreateDesktopShortcutLaunchXdgUtility(
      const std::vector<std::string>& argv,
      int* exit_code,
      const base::FilePath& expected_applications_path,
      int invoke_count) {
    EXPECT_TRUE(exit_code);
    *exit_code = 0;

    // There are 4 calls to this function:
    //  case 0) delete the existing shortcut
    //  case 1) install the icon for the new shortcut
    //  case 2) install the new shortcut
    //  case 3) update desktop database
    EXPECT_LE(invoke_count, 4);

    std::vector<std::string> expected_argv;
    switch (invoke_count) {
      case 0:
        expected_argv.push_back("xdg-desktop-menu");
        expected_argv.push_back("uninstall");
        expected_argv.push_back("--mode");
        expected_argv.push_back("user");
        expected_argv.push_back(GetTemplateFilename());
        break;

      case 1:
        // The icon is generated to a temporary path, but the file name
        // should be known Confirm the file name is what we expect, and use
        // the parameter passed in.
        ASSERT_GT(argv.size(), 6u) << base::JoinString(argv, " ");
        EXPECT_TRUE(argv[6].find("chrome-test_extension-Profile_1.png") !=
                    std::string::npos);
        expected_argv.push_back("xdg-icon-resource");
        expected_argv.push_back("install");
        expected_argv.push_back("--mode");
        expected_argv.push_back("user");
        expected_argv.push_back("--size");
        expected_argv.push_back("512");
        expected_argv.push_back(argv[6]);
        expected_argv.push_back("chrome-test_extension-Profile_1");
        break;

      case 2:
        // The desktop file is generated to a temporary path, but the file
        // name should be known Confirm the file name is what we expect, and
        // use the parameter passed in.
        EXPECT_EQ(argv.size(), 6u);
        EXPECT_TRUE(argv[4].find("chrome-apps.directory") != std::string::npos);
        EXPECT_TRUE(argv[5].find(GetTemplateFilename()) != std::string::npos);

        expected_argv.push_back("xdg-desktop-menu");
        expected_argv.push_back("install");
        expected_argv.push_back("--mode");
        expected_argv.push_back("user");
        expected_argv.push_back(argv[4]);
        expected_argv.push_back(argv[5]);
        break;

      case 3:
        expected_argv.push_back("update-desktop-database");
        expected_argv.push_back(expected_applications_path.value());
        break;
    }

    EXPECT_THAT(argv, testing::ElementsAreArray(expected_argv));
  }

  base::FilePath GetDesktopPath() {
    return OsIntegrationTestOverrideImpl::Get()->desktop();
  }
  base::FilePath GetApplicationsPath() {
    return OsIntegrationTestOverrideImpl::Get()->applications();
  }
  base::FilePath GetAutostartPath() {
    return OsIntegrationTestOverrideImpl::Get()->startup();
  }

 private:
  OsIntegrationTestOverrideBlockingRegistration os_integration_override_;
  // The portal is only used in app sandboxes.
  base::nix::ScopedAppSandboxOverrideForTesting app_sandbox_override_{
      base::nix::AppSandbox::kFlatpak};
};

TEST_P(WebAppShortcutLinuxTest, GetExistingShortcutLocations) {
  base::FilePath kTemplateFilepath(GetTemplateFilename());

  // No existing shortcuts.
  {
    ShortcutLocations result = GetExistingShortcutLocations(
        /*env=*/nullptr, GetProfilePath(), GetAppId());
    EXPECT_FALSE(result.on_desktop);
    EXPECT_EQ(APP_MENU_LOCATION_NONE, result.applications_menu_location);
    EXPECT_FALSE(result.in_quick_launch_bar);
    EXPECT_FALSE(result.in_startup);
  }

  // Shortcut on desktop.
  {
    CreateShortcutInPath(GetDesktopPath());
    ShortcutLocations result = GetExistingShortcutLocations(
        /*env=*/nullptr, GetProfilePath(), GetAppId());
    EXPECT_TRUE(result.on_desktop);
    EXPECT_EQ(APP_MENU_LOCATION_NONE, result.applications_menu_location);
    EXPECT_FALSE(result.in_quick_launch_bar);
    EXPECT_FALSE(result.in_startup);
    // Delete to reset the state.
    DeleteShortcutInPath(GetDesktopPath());
  }

  // Shortcut in applications directory.
  {
    CreateShortcutInPath(GetApplicationsPath());
    ShortcutLocations result = GetExistingShortcutLocations(
        /*env=*/nullptr, GetProfilePath(), GetAppId());
    EXPECT_FALSE(result.on_desktop);
    EXPECT_EQ(APP_MENU_LOCATION_SUBDIR_CHROMEAPPS,
              result.applications_menu_location);
    EXPECT_FALSE(result.in_quick_launch_bar);
    EXPECT_FALSE(result.in_startup);
    // Delete to reset the state.
    DeleteShortcutInPath(GetApplicationsPath());
  }

  // Shortcut in applications directory with NoDisplay=true.
  {
    ASSERT_TRUE(
        base::WriteFile(GetApplicationsPath().Append(GetTemplateFilename()),
                        "[Desktop Entry]\nNoDisplay=true"));
    ShortcutLocations result = GetExistingShortcutLocations(
        /*env=*/nullptr, GetProfilePath(), GetAppId());
    // Doesn't count as being in applications menu.
    EXPECT_FALSE(result.on_desktop);
    EXPECT_EQ(APP_MENU_LOCATION_HIDDEN, result.applications_menu_location);
    EXPECT_FALSE(result.in_quick_launch_bar);
    EXPECT_FALSE(result.in_startup);
    // Delete to reset the state.
    DeleteShortcutInPath(GetApplicationsPath());
  }

  // Shortcut in autostart directory.
  {
    CreateShortcutInPath(GetAutostartPath());
    ShortcutLocations result = GetExistingShortcutLocations(
        /*env=*/nullptr, GetProfilePath(), GetAppId());
    EXPECT_FALSE(result.on_desktop);
    EXPECT_EQ(APP_MENU_LOCATION_NONE, result.applications_menu_location);
    EXPECT_FALSE(result.in_quick_launch_bar);
    EXPECT_TRUE(result.in_startup);
    // Delete to reset the state.
    DeleteShortcutInPath(GetAutostartPath());
  }

  // Shortcut on desktop, in autostart folder, and in applications directory.
  {
    CreateShortcutInPath(GetDesktopPath());
    CreateShortcutInPath(GetApplicationsPath());
    CreateShortcutInPath(GetAutostartPath());

    ShortcutLocations result = GetExistingShortcutLocations(
        /*env=*/nullptr, GetProfilePath(), GetAppId());

    EXPECT_TRUE(result.on_desktop);
    EXPECT_EQ(APP_MENU_LOCATION_SUBDIR_CHROMEAPPS,
              result.applications_menu_location);
    EXPECT_FALSE(result.in_quick_launch_bar);
    EXPECT_TRUE(result.in_startup);
  }
}

TEST_P(WebAppShortcutLinuxTest, GetExtensionShortcutFilename) {
  EXPECT_EQ(base::FilePath("chrome-extensionid-Profile_1.desktop"),
            GetAppDesktopShortcutFilename(GetProfilePath(), "extensionid"));
}

TEST_P(WebAppShortcutLinuxTest, ShortcutIdentityDoesNotChangeWhenTitleChanges) {
  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  std::unique_ptr<ShortcutInfo> renamed_shortcut_info = GetShortcutInfo();
  renamed_shortcut_info->title = u"renamed app";

  EXPECT_EQ(GenerateApplicationNameFromInfo(*shortcut_info),
            GenerateApplicationNameFromInfo(*renamed_shortcut_info));
  EXPECT_EQ(GetAppDesktopShortcutFilename(shortcut_info->profile_path,
                                          shortcut_info->app_id),
            GetAppDesktopShortcutFilename(renamed_shortcut_info->profile_path,
                                          renamed_shortcut_info->app_id));
}

namespace {

bool CreateDesktopShortcutForTest(const ShortcutInfo& shortcut_info,
                                  const ShortcutLocations& creation_locations) {
  base::test::TestFuture<bool> future;
  CreateDesktopShortcut(shortcut_info, creation_locations,
                        future.GetCallback());
  return future.Get();
}

bool DeleteDesktopShortcutsForTest(const base::FilePath& profile_path,
                                   const std::string& extension_id) {
  base::test::TestFuture<bool> future;
  DeleteDesktopShortcuts(profile_path, extension_id, future.GetCallback());
  return future.Get();
}

bool DeleteAllDesktopShortcutsForTest(const base::FilePath& profile_path) {
  base::test::TestFuture<bool> future;
  DeleteAllDesktopShortcuts(profile_path, future.GetCallback());
  return future.Get();
}

bool UpdateDesktopShortcutsForTest(
    const ShortcutInfo& shortcut_info,
    std::optional<ShortcutLocations> user_specified_locations) {
  base::test::TestFuture<bool> future;
  UpdateDesktopShortcuts(shortcut_info, user_specified_locations,
                         future.GetCallback());
  return future.Get();
}

}  // namespace

TEST_P(WebAppShortcutLinuxTest, DeleteDesktopShortcuts) {
  base::FilePath autostart_shortcut_path =
      CreateShortcutInPath(GetAutostartPath());
  base::FilePath desktop_shortcut_path = CreateShortcutInPath(GetDesktopPath());
  int invoke_count = 0;
  auto DeleteApplicationsLaunchXdgUtility = base::BindLambdaForTesting(
      [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
        EXPECT_EQ(invoke_count, 0);
        invoke_count++;
        ValidateDeleteApplicationsLaunchXdgUtility(argv, exit_code);
        return true;
      });

  SetLaunchXdgUtilityForTesting(DeleteApplicationsLaunchXdgUtility);

  EXPECT_TRUE(base::PathExists(desktop_shortcut_path));
  EXPECT_TRUE(base::PathExists(autostart_shortcut_path));
  EXPECT_TRUE(DeleteDesktopShortcutsForTest(GetProfilePath(), GetAppId()));
  EXPECT_EQ(invoke_count, 1);
  EXPECT_FALSE(base::PathExists(desktop_shortcut_path));
  EXPECT_FALSE(base::PathExists(autostart_shortcut_path));
}

// Browsers other than Chrome Stable use their own submenu, and remove the
// shortcut from the legacy submenu that all browsers used to share.
TEST_P(WebAppShortcutLinuxTest, DeleteDesktopShortcutsOwnSubmenu) {
  UseBetaDesktopName();
  std::vector<std::vector<std::string>> calls;
  base::ScopedClosureRunner reset_xdg_hook = RecordXdgCalls(calls);

  EXPECT_TRUE(DeleteDesktopShortcutsForTest(GetProfilePath(), GetAppId()));
  using Argv = std::vector<std::string>;
  EXPECT_THAT(calls, testing::ElementsAre(
                         Argv{"xdg-desktop-menu", "uninstall", "--mode", "user",
                              "chrome-apps.directory", GetTemplateFilename()},
                         Argv{"xdg-desktop-menu", "uninstall", "--mode", "user",
                              "google-chrome-beta-apps.directory",
                              GetTemplateFilename()}));
}

TEST_P(WebAppShortcutLinuxTest, DeleteAllDesktopShortcuts) {
  base::FilePath desktop_shortcut_path = CreateShortcutInPath(GetDesktopPath());
  base::ScopedPathOverride user_desktop_override(base::DIR_USER_DESKTOP,
                                                 GetDesktopPath());

  base::FilePath autostart_shortcut_path =
      CreateShortcutInPath(GetAutostartPath());

  base::FilePath application_shortcut_path =
      CreateShortcutInPath(GetApplicationsPath());
  int invoke_count = 0;
  auto DeleteApplicationsLaunchXdgUtility = base::BindLambdaForTesting(
      [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
        EXPECT_EQ(invoke_count, 0);
        invoke_count++;
        ValidateDeleteApplicationsLaunchXdgUtility(argv, exit_code);
        return true;
      });

  SetLaunchXdgUtilityForTesting(DeleteApplicationsLaunchXdgUtility);

  EXPECT_TRUE(base::PathExists(desktop_shortcut_path));
  EXPECT_TRUE(base::PathExists(autostart_shortcut_path));
  EXPECT_TRUE(DeleteAllDesktopShortcutsForTest(GetProfilePath()));
  EXPECT_EQ(invoke_count, 1);
  EXPECT_FALSE(base::PathExists(desktop_shortcut_path));
  EXPECT_FALSE(base::PathExists(autostart_shortcut_path));
}

// A failure to delete one applications menu shortcut must not prevent the
// remaining shortcuts from being deleted.
TEST_P(WebAppShortcutLinuxTest,
       DeleteAllDesktopShortcutsContinuesAfterFailure) {
  ASSERT_TRUE(base::CreateDirectory(GetApplicationsPath()));
  const std::string kOtherFilename = "chrome-other_extension-Profile_1.desktop";
  ASSERT_TRUE(
      base::WriteFile(GetApplicationsPath().Append(GetTemplateFilename()), ""));
  ASSERT_TRUE(
      base::WriteFile(GetApplicationsPath().Append(kOtherFilename), ""));

  std::vector<std::string> uninstalled;
  LaunchXdgUtilityForTesting launch_xdg_utility = base::BindLambdaForTesting(
      [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
        EXPECT_EQ(argv[0], "xdg-desktop-menu");
        EXPECT_EQ(argv[1], "uninstall");
        uninstalled.push_back(argv.back());
        *exit_code = 0;
        // Fail the first deletion.
        bool success = uninstalled.size() > 1;
        if (uninstalled.size() < 2) {
          SetLaunchXdgUtilityForTesting(launch_xdg_utility);
        }
        return success;
      });
  SetLaunchXdgUtilityForTesting(launch_xdg_utility);

  EXPECT_FALSE(DeleteAllDesktopShortcutsForTest(GetProfilePath()));
  EXPECT_THAT(uninstalled, testing::UnorderedElementsAre(GetTemplateFilename(),
                                                         kOtherFilename));
}

TEST_P(WebAppShortcutLinuxTest, CreateDesktopShortcutUsesAbsoluteIconPath) {
  int invoke_count = 0;
  LaunchXdgUtilityForTesting launch_xdg_utility = base::BindLambdaForTesting(
      [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
        EXPECT_EQ(argv[0], "xdg-icon-resource");
        *exit_code = 0;
        ++invoke_count;
        if (invoke_count < 2) {
          SetLaunchXdgUtilityForTesting(launch_xdg_utility);
        }
        return true;
      });
  SetLaunchXdgUtilityForTesting(launch_xdg_utility);

  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  shortcut_info->favicon.Add(
      gfx::Image(CreateDefaultApplicationIcon(/*size=*/128)));
  ShortcutLocations locations;
  locations.on_desktop = true;

  ASSERT_TRUE(CreateDesktopShortcutForTest(*shortcut_info, locations));
  EXPECT_EQ(invoke_count, 2);

  std::string shortcut_contents;
  ASSERT_TRUE(base::ReadFileToString(
      GetDesktopPath().Append(GetTemplateFilename()), &shortcut_contents));
  EXPECT_THAT(shortcut_contents,
              testing::HasSubstr("Icon=" + GetExpectedIconPath() + "\n"));
}

TEST_P(WebAppShortcutLinuxTest, CreateDesktopShortcutOwnSubmenu) {
  UseBetaDesktopName();
  std::vector<std::vector<std::string>> calls;
  base::ScopedClosureRunner reset_xdg_hook = RecordXdgCalls(calls);

  ShortcutLocations locations;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;
  EXPECT_TRUE(CreateDesktopShortcutForTest(*GetShortcutInfo(), locations));

  // Remove the shortcut from the legacy submenu, then install the icon, the
  // shortcut and update the desktop database.
  ASSERT_EQ(calls.size(), 4u);
  EXPECT_THAT(calls[0], testing::ElementsAre(
                            "xdg-desktop-menu", "uninstall", "--mode", "user",
                            "chrome-apps.directory", GetTemplateFilename()));
  ASSERT_EQ(calls[2].size(), 6u);
  EXPECT_EQ(calls[2][1], "install");
  EXPECT_EQ(base::FilePath(calls[2][4]).BaseName().value(),
            "google-chrome-beta-apps.directory");
}

TEST(WebAppShortcutLinuxDirectoryTest, GetDirectoryFilenameForDesktopName) {
  auto get = [](std::string_view desktop_name) {
    return internals::GetDirectoryFilenameForDesktopNameForTesting(desktop_name)
        .value();
  };
  // Chrome Stable keeps the legacy submenu.
  EXPECT_EQ(get("google-chrome.desktop"), "chrome-apps.directory");
  // chrome.desktop maps to the legacy name on its own.
  EXPECT_EQ(get("chrome.desktop"), "chrome-apps.directory");
  EXPECT_EQ(get("google-chrome-beta.desktop"),
            "google-chrome-beta-apps.directory");
  EXPECT_EQ(get("chromium-browser.desktop"), "chromium-browser-apps.directory");
  // The .desktop suffix is optional.
  EXPECT_EQ(get("google-chrome"), "chrome-apps.directory");
  EXPECT_EQ(get("chromium"), "chromium-apps.directory");
  // Characters other than ASCII alphanumerics and '-' are replaced.
  EXPECT_EQ(get("org.chromium.Chromium.desktop"),
            "org_chromium_Chromium-apps.directory");
  EXPECT_EQ(get("my browser.desktop"), "my_browser-apps.directory");
  // Names that xdg-desktop-menu would reject fall back to the legacy submenu.
  EXPECT_EQ(get(""), "chrome-apps.directory");
  EXPECT_EQ(get(".desktop"), "chrome-apps.directory");
  EXPECT_EQ(get("-foo.desktop"), "chrome-apps.directory");
  EXPECT_EQ(get("1app.desktop"), "chrome-apps.directory");
  // Names too long for the .directory and .menu files fall back too.
  EXPECT_EQ(get(std::string(240, 'a') + ".desktop"),
            std::string(240, 'a') + "-apps.directory");
  EXPECT_EQ(get(std::string(241, 'a') + ".desktop"), "chrome-apps.directory");
}

TEST_P(WebAppShortcutLinuxTest, CreateDesktopShortcut) {
  int invoke_count = 0;
  LaunchXdgUtilityForTesting CreateDesktopShortcutLaunchXdgUtility =
      base::BindLambdaForTesting([&](const std::vector<std::string>& argv,
                                     int* exit_code) -> bool {
        ValidateCreateDesktopShortcutLaunchXdgUtility(
            argv, exit_code, GetApplicationsPath(), invoke_count);
        invoke_count++;

        if (invoke_count < 4) {
          SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);
        }
        return true;
      });

  SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);

  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  ShortcutLocations locations;
  locations.on_desktop = true;
  locations.in_startup = true;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;

  EXPECT_TRUE(CreateDesktopShortcutForTest(*shortcut_info, locations));
  EXPECT_EQ(invoke_count, 4);

  // At this point, we've already validated creation in the Application menu
  // because of the hook into XdgUtilityForTesting.
  // Validate the shortcut was created, and the contents are what we expect
  // them to be.

  {
    std::string expected_contents =
        shell_integration_linux::GetDesktopFileContents(
            shell_integration_linux::internal::GetChromeExePath(),
            GenerateApplicationNameFromInfo(*shortcut_info), shortcut_info->url,
            shortcut_info->app_id, shortcut_info->title, GetExpectedIconPath(),
            shortcut_info->profile_path, "", "", false, "",
            shortcut_info->actions);

    base::FilePath desktop_shortcut_path =
        GetDesktopPath().Append(GetTemplateFilename());
    ASSERT_TRUE(base::PathExists(desktop_shortcut_path));

    std::string actual_contents;
    ASSERT_TRUE(
        base::ReadFileToString(desktop_shortcut_path, &actual_contents));
    EXPECT_EQ(expected_contents, actual_contents);
  }

  {
    std::string expected_contents =
        shell_integration_linux::GetDesktopFileContents(
            shell_integration_linux::internal::GetChromeExePath(),
            GenerateApplicationNameFromInfo(*shortcut_info), shortcut_info->url,
            shortcut_info->app_id, shortcut_info->title, GetExpectedIconPath(),
            shortcut_info->profile_path, "", "", false,
            kRunOnOsLoginModeWindowed, shortcut_info->actions);
    base::FilePath autostart_shortcut_path =
        GetAutostartPath().Append(GetTemplateFilename());
    ASSERT_TRUE(base::PathExists(autostart_shortcut_path));

    std::string actual_contents;
    ASSERT_TRUE(
        base::ReadFileToString(autostart_shortcut_path, &actual_contents));
    EXPECT_EQ(expected_contents, actual_contents);
  }
}

// Validates protocols are only added to the applications folder
// .desktop file.
TEST_P(WebAppShortcutLinuxTest, CreateDesktopShortcutWithProtocols) {
  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  ShortcutLocations locations;
  locations.on_desktop = true;
  locations.in_startup = true;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;

  // Add protocol handlers
  shortcut_info->protocol_handlers.emplace("mailto");
  shortcut_info->protocol_handlers.emplace("web+testing");

  int invoke_count = 0;
  LaunchXdgUtilityForTesting CreateDesktopShortcutLaunchXdgUtility =
      base::BindLambdaForTesting([&](const std::vector<std::string>& argv,
                                     int* exit_code) -> bool {
        ValidateCreateDesktopShortcutLaunchXdgUtility(
            argv, exit_code, GetApplicationsPath(), invoke_count);

        // Validate protocols were added to contents correctly
        if (invoke_count == 2) {
          std::string expected_contents =
              shell_integration_linux::GetDesktopFileContents(
                  shell_integration_linux::internal::GetChromeExePath(),
                  GenerateApplicationNameFromInfo(*shortcut_info),
                  shortcut_info->url, shortcut_info->app_id,
                  shortcut_info->title, GetExpectedIconPath(),
                  shortcut_info->profile_path, "",
                  "x-scheme-handler/mailto;x-scheme-handler/web+testing", false,
                  "", shortcut_info->actions);

          base::FilePath application_shortcut_path(argv[5]);
          EXPECT_TRUE(base::PathExists(application_shortcut_path));

          std::string actual_contents;
          EXPECT_TRUE(base::ReadFileToString(application_shortcut_path,
                                             &actual_contents));
          EXPECT_EQ(expected_contents, actual_contents);
        }
        invoke_count++;

        if (invoke_count < 4) {
          SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);
        }
        return true;
      });

  SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);

  EXPECT_TRUE(CreateDesktopShortcutForTest(*shortcut_info, locations));
  EXPECT_EQ(invoke_count, 4);

  // At this point, we've already validated creation in the Application menu
  // because of the hook into XdgUtilityForTesting.
  // Validate the shortcut was created, and the contents are what we expect
  // them to be.

  {
    std::string expected_contents =
        shell_integration_linux::GetDesktopFileContents(
            shell_integration_linux::internal::GetChromeExePath(),
            GenerateApplicationNameFromInfo(*shortcut_info), shortcut_info->url,
            shortcut_info->app_id, shortcut_info->title, GetExpectedIconPath(),
            shortcut_info->profile_path, "", "", false, "",
            shortcut_info->actions);

    base::FilePath desktop_shortcut_path =
        GetDesktopPath().Append(GetTemplateFilename());
    ASSERT_TRUE(base::PathExists(desktop_shortcut_path));

    std::string actual_contents;
    ASSERT_TRUE(
        base::ReadFileToString(desktop_shortcut_path, &actual_contents));
    EXPECT_EQ(expected_contents, actual_contents);
  }

  {
    std::string expected_contents =
        shell_integration_linux::GetDesktopFileContents(
            shell_integration_linux::internal::GetChromeExePath(),
            GenerateApplicationNameFromInfo(*shortcut_info), shortcut_info->url,
            shortcut_info->app_id, shortcut_info->title, GetExpectedIconPath(),
            shortcut_info->profile_path, "", "", false,
            kRunOnOsLoginModeWindowed, shortcut_info->actions);
    base::FilePath autostart_shortcut_path =
        GetAutostartPath().Append(GetTemplateFilename());
    ASSERT_TRUE(base::PathExists(autostart_shortcut_path));

    std::string actual_contents;
    EXPECT_TRUE(
        base::ReadFileToString(autostart_shortcut_path, &actual_contents));
    EXPECT_EQ(expected_contents, actual_contents);
  }
}

TEST_P(WebAppShortcutLinuxTest,
       CreateDesktopShortcutWithFileHandlersAndProtocols) {
  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  ShortcutLocations locations;
  locations.on_desktop = true;
  locations.in_startup = true;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;

  // Add file handler MIME types, including unexpected FreeDesktop pseudo-MIME
  // and non-standard top-level MIME types.
  shortcut_info->file_handler_mime_types.emplace("image/png");
  shortcut_info->file_handler_mime_types.emplace("text/plain");
  shortcut_info->file_handler_mime_types.emplace("x-scheme-handler/mailto");
  shortcut_info->file_handler_mime_types.emplace("x-scheme-handler");
  shortcut_info->file_handler_mime_types.emplace("X-Scheme-Handler/custom");
  shortcut_info->file_handler_mime_types.emplace("X-Scheme-Handler");
  shortcut_info->file_handler_mime_types.emplace("x-content/image-dcf");
  shortcut_info->file_handler_mime_types.emplace("x-directory/normal");
  shortcut_info->file_handler_mime_types.emplace("X-Directory/normal");
  shortcut_info->file_handler_mime_types.emplace("x-special/socket");
  shortcut_info->file_handler_mime_types.emplace("x-custom/foo");
  shortcut_info->file_handler_mime_types.emplace("inode/directory");

  // Add protocol handlers.
  shortcut_info->protocol_handlers.emplace("web+testing");

  int invoke_count = 0;
  LaunchXdgUtilityForTesting CreateDesktopShortcutLaunchXdgUtility =
      base::BindLambdaForTesting([&](const std::vector<std::string>& argv,
                                     int* exit_code) -> bool {
        ValidateCreateDesktopShortcutLaunchXdgUtility(
            argv, exit_code, GetApplicationsPath(), invoke_count);

        // Validate MIME types were added to contents correctly:
        // - "image/png" and "text/plain" from file_handler_mime_types are kept.
        // - "x-scheme-handler/web+testing" is added from protocol_handlers.
        // - "x-scheme-handler/mailto" from file_handler_mime_types is filtered
        //   out and must NOT appear in the .desktop file.
        // Each of these expectations is explicitly asserted below.
        if (invoke_count == 2) {
          std::string expected_contents =
              shell_integration_linux::GetDesktopFileContents(
                  shell_integration_linux::internal::GetChromeExePath(),
                  GenerateApplicationNameFromInfo(*shortcut_info),
                  shortcut_info->url, shortcut_info->app_id,
                  shortcut_info->title, GetExpectedIconPath(),
                  shortcut_info->profile_path, "",
                  "image/png;text/plain;x-scheme-handler/web+testing", false,
                  "", shortcut_info->actions);

          base::FilePath application_shortcut_path(argv[5]);
          EXPECT_TRUE(base::PathExists(application_shortcut_path));

          std::string actual_contents;
          EXPECT_TRUE(base::ReadFileToString(application_shortcut_path,
                                             &actual_contents));
          EXPECT_EQ(expected_contents, actual_contents);

          // Explicitly verify protocol handler is present in .desktop file.
          EXPECT_THAT(actual_contents,
                      testing::HasSubstr("x-scheme-handler/web+testing"));

          // Explicitly verify valid file handler MIME types are present.
          EXPECT_THAT(actual_contents, testing::HasSubstr("image/png"));
          EXPECT_THAT(actual_contents, testing::HasSubstr("text/plain"));

          // Explicitly verify x-scheme-handler/mailto from file handlers was
          // filtered out and does not exist in the .desktop file.
          EXPECT_THAT(
              actual_contents,
              testing::Not(testing::HasSubstr("x-scheme-handler/mailto")));
        }
        invoke_count++;

        if (invoke_count < 4) {
          SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);
        }
        return true;
      });

  SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);

  EXPECT_TRUE(CreateDesktopShortcutForTest(*shortcut_info, locations));
  EXPECT_EQ(invoke_count, 4);
}

TEST_P(WebAppShortcutLinuxTest,
       CreateDesktopShortcutWithNonExistantUserDesktopDir) {
  auto CreateDesktopShortcutLaunchXdgUtility = base::BindLambdaForTesting(
      [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
        ValidateCreateDesktopShortcutLaunchXdgUtility(argv, exit_code,
                                                      GetApplicationsPath(), 1);
        return true;
      });

  SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);

  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  ShortcutLocations locations;
  locations.on_desktop = true;
  locations.in_startup = true;
  locations.applications_menu_location = APP_MENU_LOCATION_NONE;

  // Force a failure by deleting the |scoped_desktop_path| location.
  base::FilePath desktop_path = GetDesktopPath();
  EXPECT_TRUE(DeletePathRecursively(desktop_path));
  EXPECT_FALSE(CreateDesktopShortcutForTest(*shortcut_info, locations));

  // At this point, we've already validated creation in the Application menu
  // because of the hook into XdgUtilityForTesting.
  // Validate the shortcut was created, and the contents are what we expect
  // them to be.
  std::string expected_contents =
      shell_integration_linux::GetDesktopFileContents(
          shell_integration_linux::internal::GetChromeExePath(),
          GenerateApplicationNameFromInfo(*shortcut_info), shortcut_info->url,
          shortcut_info->app_id, shortcut_info->title, GetExpectedIconPath(),
          shortcut_info->profile_path, "", "", false, kRunOnOsLoginModeWindowed,
          shortcut_info->actions);

  // |scoped_desktop_path| was deleted earlier, confirm it wasn't recreated.
  EXPECT_FALSE(base::DirectoryExists(desktop_path));

  // However, despite the failure, the contents of the autostart file
  // should still be correct.
  {
    base::FilePath autostart_shortcut_path =
        GetAutostartPath().Append(GetTemplateFilename());
    ASSERT_TRUE(base::PathExists(autostart_shortcut_path));

    std::string actual_contents;
    ASSERT_TRUE(
        base::ReadFileToString(autostart_shortcut_path, &actual_contents));
    EXPECT_EQ(expected_contents, actual_contents);
  }
}

TEST_P(WebAppShortcutLinuxTest,
       CreateApplicationsMenuShortcutCreatesApplicationsDir) {
  ASSERT_TRUE(base::DeletePathRecursively(GetApplicationsPath()));

  bool applications_dir_existed_on_install = false;
  SetLaunchXdgUtilityForTesting(base::BindLambdaForTesting(
      [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
        if (argv[0] == "xdg-desktop-menu" && argv[1] == "install") {
          applications_dir_existed_on_install =
              base::DirectoryExists(GetApplicationsPath());
        }
        *exit_code = 0;
        return true;
      }));

  ShortcutLocations locations;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;
  EXPECT_TRUE(CreateDesktopShortcutForTest(*GetShortcutInfo(), locations));
  EXPECT_TRUE(applications_dir_existed_on_install);
  SetLaunchXdgUtilityForTesting(LaunchXdgUtilityForTesting());
}

TEST_P(WebAppShortcutLinuxTest, CreateDesktopShortcutEmptyExtension) {
  int invoke_count = 0;
  LaunchXdgUtilityForTesting CreateDesktopShortcutLaunchXdgUtility =
      base::BindLambdaForTesting([&](const std::vector<std::string>& argv,
                                     int* exit_code) -> bool {
        EXPECT_TRUE(exit_code);
        *exit_code = 0;

        // There are 3 calls to this function:
        //  case 0) install the icon for the new shortcut
        //  case 1) install the new shortcut
        //  case 2) update desktop database
        EXPECT_LE(invoke_count, 3);

        std::vector<std::string> expected_argv;
        switch (invoke_count) {
          case 0:
            // The icon is generated to a temporary path, but the file name
            // should be known Confirm the file name is what we expect, and use
            // the parameter passed in.
            EXPECT_EQ(argv.size(), 8u);
            EXPECT_TRUE(argv[6].find("chrome-https___example.com_.png") !=
                        std::string::npos);
            expected_argv.push_back("xdg-icon-resource");
            expected_argv.push_back("install");
            expected_argv.push_back("--mode");
            expected_argv.push_back("user");
            expected_argv.push_back("--size");
            expected_argv.push_back("512");
            expected_argv.push_back(argv[6]);
            expected_argv.push_back("chrome-https___example.com_");
            break;

          case 1:
            // The desktop file is generated to a temporary path, but the file
            // name should be known Confirm the file name is what we expect, and
            // use the parameter passed in.
            EXPECT_EQ(argv.size(), 6u);
            EXPECT_TRUE(argv[4].find("chrome-apps.directory") !=
                        std::string::npos);
            EXPECT_TRUE(argv[5].find("chrome-https___example.com_.desktop") !=
                        std::string::npos);

            expected_argv.push_back("xdg-desktop-menu");
            expected_argv.push_back("install");
            expected_argv.push_back("--mode");
            expected_argv.push_back("user");
            expected_argv.push_back(argv[4]);
            expected_argv.push_back(argv[5]);
            break;

          case 2:
            expected_argv.push_back("update-desktop-database");
            expected_argv.push_back(GetApplicationsPath().value());
            break;
        }

        invoke_count++;
        EXPECT_EQ(expected_argv, argv);
        if (invoke_count < 3) {
          SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);
        }
        return true;
      });

  SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);

  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  shortcut_info->app_id = "";
  shortcut_info->url = GURL("https://example.com");

  ShortcutLocations locations;
  locations.on_desktop = true;
  locations.in_startup = true;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;

  EXPECT_TRUE(CreateDesktopShortcutForTest(*shortcut_info, locations));
  EXPECT_EQ(invoke_count, 3);

  // At this point, we've already validated creation in the Application menu
  // because of the hook into XdgUtilityForTesting.
  // Validate the shortcut was created, and the contents are what we expect
  // them to be.

  {
    std::string expected_contents =
        shell_integration_linux::GetDesktopFileContents(
            shell_integration_linux::internal::GetChromeExePath(),
            GenerateApplicationNameFromInfo(*shortcut_info), shortcut_info->url,
            shortcut_info->app_id, shortcut_info->title,
            GetExpectedIconPath("chrome-https___example.com_"),
            shortcut_info->profile_path, "", "", false, "",
            shortcut_info->actions);

    base::FilePath desktop_shortcut_path =
        GetDesktopPath().Append("chrome-https___example.com_.desktop");
    ASSERT_TRUE(base::PathExists(desktop_shortcut_path));

    std::string actual_contents;
    ASSERT_TRUE(
        base::ReadFileToString(desktop_shortcut_path, &actual_contents));
    EXPECT_EQ(expected_contents, actual_contents);
  }

  {
    std::string expected_contents =
        shell_integration_linux::GetDesktopFileContents(
            shell_integration_linux::internal::GetChromeExePath(),
            GenerateApplicationNameFromInfo(*shortcut_info), shortcut_info->url,
            shortcut_info->app_id, shortcut_info->title,
            GetExpectedIconPath("chrome-https___example.com_"),
            shortcut_info->profile_path, "", "", false,
            kRunOnOsLoginModeWindowed, shortcut_info->actions);

    base::FilePath autostart_shortcut_path =
        GetAutostartPath().Append("chrome-https___example.com_.desktop");
    ASSERT_TRUE(base::PathExists(autostart_shortcut_path));

    std::string actual_contents;
    ASSERT_TRUE(
        base::ReadFileToString(autostart_shortcut_path, &actual_contents));
    EXPECT_EQ(expected_contents, actual_contents);
  }
}

TEST_P(WebAppShortcutLinuxTest, UpdateDesktopShortcuts) {
  CreateShortcutInPath(GetDesktopPath());
  CreateShortcutInPath(GetApplicationsPath());

  int invoke_count = 0;
  LaunchXdgUtilityForTesting CreateDesktopShortcutLaunchXdgUtility =
      base::BindLambdaForTesting([&](const std::vector<std::string>& argv,
                                     int* exit_code) -> bool {
        ValidateCreateDesktopShortcutLaunchXdgUtility(
            argv, exit_code, GetApplicationsPath(), invoke_count);
        invoke_count++;

        if (invoke_count < 4) {
          SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);
        }
        return true;
      });

  SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);

  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();

  UpdateDesktopShortcutsForTest(*shortcut_info,
                                /*user_specified_locations=*/std::nullopt);
  EXPECT_EQ(invoke_count, 4);

  // At this point, we've already validated creation in the Application menu
  // because of the hook into XdgUtilityForTesting.
  // Validate the shortcut was created, and the contents are what we expect
  // them to be.
  std::string expected_contents =
      shell_integration_linux::GetDesktopFileContents(
          shell_integration_linux::internal::GetChromeExePath(),
          GenerateApplicationNameFromInfo(*shortcut_info), shortcut_info->url,
          shortcut_info->app_id, shortcut_info->title, GetExpectedIconPath(),
          shortcut_info->profile_path, "", "", false, "",
          shortcut_info->actions);

  base::FilePath desktop_shortcut_path =
      GetDesktopPath().Append(GetTemplateFilename());
  ASSERT_TRUE(base::PathExists(desktop_shortcut_path));

  std::string actual_contents;
  ASSERT_TRUE(base::ReadFileToString(desktop_shortcut_path, &actual_contents));
  EXPECT_EQ(expected_contents, actual_contents);
}

TEST_P(WebAppShortcutLinuxTest, GetShortcutLocations) {
  // No existing shortcuts.
  {
    ShortcutLocations locations;
    std::vector<base::FilePath> result = GetShortcutLocations(
        /*env=*/nullptr, locations, GetProfilePath(), GetAppId());
    EXPECT_EQ(result.size(), 0u);
  }

  // Shortcut on desktop.
  {
    base::FilePath desktop_shortcut_path =
        CreateShortcutInPath(GetDesktopPath());

    ShortcutLocations locations;
    locations.on_desktop = true;

    EXPECT_TRUE(base::PathExists(desktop_shortcut_path));
    std::vector<base::FilePath> result = GetShortcutLocations(
        /*env=*/nullptr, locations, GetProfilePath(), GetAppId());
    EXPECT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0], desktop_shortcut_path);
  }

  // Shortcut in autostart directory.
  {
    base::FilePath autostart_shortcut_path =
        CreateShortcutInPath(GetAutostartPath());

    ShortcutLocations locations;
    locations.in_startup = true;

    EXPECT_TRUE(base::PathExists(autostart_shortcut_path));
    std::vector<base::FilePath> result = GetShortcutLocations(
        /*env=*/nullptr, locations, GetProfilePath(), GetAppId());
    EXPECT_EQ(result.size(), 1u);
    EXPECT_EQ(result[0], autostart_shortcut_path);
  }

  // Shortcut on desktop, and in autostart folder.
  {
    base::FilePath desktop_shortcut_path =
        CreateShortcutInPath(GetDesktopPath());
    base::FilePath autostart_shortcut_path =
        CreateShortcutInPath(GetAutostartPath());
    ShortcutLocations locations;
    locations.in_startup = true;
    locations.on_desktop = true;

    EXPECT_TRUE(base::PathExists(desktop_shortcut_path));
    EXPECT_TRUE(base::PathExists(autostart_shortcut_path));
    std::vector<base::FilePath> result = GetShortcutLocations(
        /*env=*/nullptr, locations, GetProfilePath(), GetAppId());
    EXPECT_EQ(result.size(), 2u);
    EXPECT_EQ(result[0], desktop_shortcut_path);
    EXPECT_EQ(result[1], autostart_shortcut_path);
  }
}

// Validates Shortcut Menu actions are only added to the applications folder
// .desktop file.
TEST_P(WebAppShortcutLinuxTest, CreateDesktopShortcutWithShortcutMenuActions) {
  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  ShortcutLocations locations;
  locations.on_desktop = true;
  locations.in_startup = true;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;

  // Add actions
  shortcut_info->actions.emplace("action1", "Action 1",
                                 GURL("https://example.com/action1"));
  shortcut_info->actions.emplace("action2", "Action 2",
                                 GURL("https://example.com/action2"));
  shortcut_info->actions.emplace("action3", "Action 3",
                                 GURL("https://example.com/action3"));
  shortcut_info->actions.emplace("action4", "Action 4",
                                 GURL("https://example.com/action4"));

  int invoke_count = 0;
  LaunchXdgUtilityForTesting CreateDesktopShortcutLaunchXdgUtility =
      base::BindLambdaForTesting([&](const std::vector<std::string>& argv,
                                     int* exit_code) -> bool {
        ValidateCreateDesktopShortcutLaunchXdgUtility(
            argv, exit_code, GetApplicationsPath(), invoke_count);

        // Validate actions were added to contents correctly
        if (invoke_count == 2) {
          std::string expected_contents =
              shell_integration_linux::GetDesktopFileContents(
                  shell_integration_linux::internal::GetChromeExePath(),
                  GenerateApplicationNameFromInfo(*shortcut_info),
                  shortcut_info->url, shortcut_info->app_id,
                  shortcut_info->title, GetExpectedIconPath(),
                  shortcut_info->profile_path, "", "", false, "",
                  shortcut_info->actions);

          base::FilePath application_shortcut_path(argv[5]);
          EXPECT_TRUE(base::PathExists(application_shortcut_path));

          std::string actual_contents;
          EXPECT_TRUE(base::ReadFileToString(application_shortcut_path,
                                             &actual_contents));
          EXPECT_EQ(expected_contents, actual_contents);
        }
        invoke_count++;

        if (invoke_count < 4) {
          SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);
        }
        return true;
      });

  SetLaunchXdgUtilityForTesting(CreateDesktopShortcutLaunchXdgUtility);

  EXPECT_TRUE(CreateDesktopShortcutForTest(*shortcut_info, locations));
  EXPECT_EQ(invoke_count, 4);

  // At this point, we've already validated creation in the Application menu
  // because of the hook into XdgUtilityForTesting.
  // Validate the shortcut was created, and the contents are what we expect
  // them to be.

  {
    std::string expected_contents =
        shell_integration_linux::GetDesktopFileContents(
            shell_integration_linux::internal::GetChromeExePath(),
            GenerateApplicationNameFromInfo(*shortcut_info), shortcut_info->url,
            shortcut_info->app_id, shortcut_info->title, GetExpectedIconPath(),
            shortcut_info->profile_path, "", "", false, "",
            shortcut_info->actions);

    base::FilePath desktop_shortcut_path =
        GetDesktopPath().Append(GetTemplateFilename());
    ASSERT_TRUE(base::PathExists(desktop_shortcut_path));

    std::string actual_contents;
    ASSERT_TRUE(
        base::ReadFileToString(desktop_shortcut_path, &actual_contents));
    EXPECT_EQ(expected_contents, actual_contents);
  }

  {
    std::string expected_contents =
        shell_integration_linux::GetDesktopFileContents(
            shell_integration_linux::internal::GetChromeExePath(),
            GenerateApplicationNameFromInfo(*shortcut_info), shortcut_info->url,
            shortcut_info->app_id, shortcut_info->title, GetExpectedIconPath(),
            shortcut_info->profile_path, "", "", false,
            kRunOnOsLoginModeWindowed, shortcut_info->actions);
    base::FilePath autostart_shortcut_path =
        GetAutostartPath().Append(GetTemplateFilename());
    ASSERT_TRUE(base::PathExists(autostart_shortcut_path));

    std::string actual_contents;
    ASSERT_TRUE(
        base::ReadFileToString(autostart_shortcut_path, &actual_contents));
    EXPECT_EQ(expected_contents, actual_contents);
  }
}

TEST_P(WebAppShortcutLinuxTest,
       StripNameAndIconFromDesktopFileStripsExtraGroupsAndActions) {
  constexpr std::string_view kSampleDesktopFile =
      "[Desktop Entry]\n"
      "Version=1.0\n"
      "Name=My App\n"
      "Icon=app_icon\n"
      "Exec=chrome --app=https://example.com\n"
      "Actions=action1;\n"
      "\n"
      "[Desktop Action action1]\n"
      "Name=Open Action 1\n"
      "Exec=chrome --app=https://example.com/1\n";

  std::string stripped =
      internals::StripNameAndIconFromDesktopFile(kSampleDesktopFile);

  EXPECT_TRUE(stripped.find("Name=My App") == std::string::npos);
  EXPECT_TRUE(stripped.find("Icon=app_icon") == std::string::npos);
  EXPECT_TRUE(stripped.find("Actions=action1;") == std::string::npos);
  EXPECT_TRUE(stripped.find("[Desktop Action action1]") == std::string::npos);
  EXPECT_TRUE(stripped.find("Name=Open Action 1") == std::string::npos);
  EXPECT_TRUE(stripped.find("[Desktop Entry]") != std::string::npos);
  EXPECT_TRUE(stripped.find("Exec=chrome --app=https://example.com") !=
              std::string::npos);
}

TEST_P(WebAppShortcutLinuxTest, GetPortalDesktopFileIdAvoidsDoublePrefixing) {
  std::unique_ptr<base::Environment> env = base::Environment::Create();
  base::FilePath raw_filename("chrome-app_id-Profile_1.desktop");
  std::string portal_id =
      internals::GetPortalDesktopFileId(env.get(), raw_filename);
  EXPECT_TRUE(portal_id.find("chrome-app_id-Profile_1.desktop") !=
              std::string::npos);

  // Calling it again on the already-prefixed ID should return the exact same
  // string
  std::string double_portal_id =
      internals::GetPortalDesktopFileId(env.get(), base::FilePath(portal_id));
  EXPECT_EQ(portal_id, double_portal_id);
}

TEST(WebAppShortcutLinuxPortalIdTest, GetPortalDesktopFileIdPrefersFlatpakId) {
  const base::FilePath kShortcutFilename("chrome-app_id-Default.desktop");
  FakeEnvironment env;
  const std::string fallback_app_name = version_info::nix::GetAppName(env);
  ASSERT_FALSE(fallback_app_name.empty());
  const std::string expected_fallback =
      base::StrCat({fallback_app_name, ".", kShortcutFilename.value()});

  // Unset or empty $FLATPAK_ID falls back to GetAppName().
  EXPECT_EQ(internals::GetPortalDesktopFileId(&env, kShortcutFilename),
            expected_fallback);
  env.Set("FLATPAK_ID", "");
  EXPECT_EQ(internals::GetPortalDesktopFileId(&env, kShortcutFilename),
            expected_fallback);

  // Valid $FLATPAK_ID is preferred and avoids double-prefixing.
  env.Set("FLATPAK_ID", "com.google.ChromeDev");
  const std::string prefixed =
      internals::GetPortalDesktopFileId(&env, kShortcutFilename);
  EXPECT_EQ(prefixed, "com.google.ChromeDev.chrome-app_id-Default.desktop");
  EXPECT_EQ(internals::GetPortalDesktopFileId(&env, base::FilePath(prefixed)),
            prefixed);

  // Valid characters including underscores, hyphens, and digits are accepted.
  env.Set("FLATPAK_ID", "org.app_1.my-app");
  EXPECT_EQ(internals::GetPortalDesktopFileId(&env, kShortcutFilename),
            "org.app_1.my-app.chrome-app_id-Default.desktop");

  // Malformed $FLATPAK_ID values fall back to GetAppName().
  const std::string too_long = base::StrCat({"a.", std::string(254, 'b')});
  for (const std::string& invalid_id :
       {std::string("/etc/passwd"), std::string("../escape"),
        std::string("-flag.app"), std::string("com.-bad"),
        std::string("com..bad"), std::string(".com.bad"),
        std::string("com.bad."), std::string("single"),
        std::string("com.bad\xFF"), std::string("com.bad app"), too_long}) {
    env.Set("FLATPAK_ID", invalid_id);
    EXPECT_EQ(internals::GetPortalDesktopFileId(&env, kShortcutFilename),
              expected_fallback)
        << "FLATPAK_ID=" << invalid_id;
  }
}

// Without a portal token (e.g. for silent manifest updates), an existing
// portal-installed launcher must be kept when the portal is enabled, and
// replaced with a legacy launcher when it is disabled.
TEST_P(WebAppShortcutLinuxTest,
       CreateDesktopShortcutWithoutTokenHandlesExistingPortalLauncher) {
  base::Environment* env = OsIntegrationTestOverrideImpl::Get()->environment();
  std::string portal_id = internals::GetPortalDesktopFileId(
      env, base::FilePath(GetTemplateFilename()));
  ASSERT_NE(portal_id, GetTemplateFilename());
  ASSERT_TRUE(base::CreateDirectory(GetApplicationsPath()));
  base::FilePath portal_launcher_path = GetApplicationsPath().Append(portal_id);
  ASSERT_TRUE(base::WriteFile(portal_launcher_path, "[Desktop Entry]\n"));

  std::vector<std::vector<std::string>> xdg_calls;
  LaunchXdgUtilityForTesting launch_xdg_utility = base::BindLambdaForTesting(
      [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
        xdg_calls.push_back(argv);
        *exit_code = 0;
        return true;
      });
  SetLaunchXdgUtilityForTesting(launch_xdg_utility);

  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  ASSERT_TRUE(shortcut_info->portal_token.empty());
  ShortcutLocations locations;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;
  EXPECT_TRUE(CreateDesktopShortcutForTest(*shortcut_info, locations));

  auto has_menu_call = [&](std::string_view action, std::string_view file) {
    return std::ranges::any_of(
        xdg_calls, [&](const std::vector<std::string>& argv) {
          return argv.size() >= 2 && argv[0] == "xdg-desktop-menu" &&
                 argv[1] == action && argv.back().ends_with(file);
        });
  };

  EXPECT_TRUE(base::PathExists(portal_launcher_path));
  if (IsParamFeatureEnabled()) {
    EXPECT_FALSE(has_menu_call("uninstall", portal_id));
    EXPECT_FALSE(has_menu_call("install", GetTemplateFilename()));
  } else {
    EXPECT_TRUE(has_menu_call("uninstall", portal_id));
    EXPECT_TRUE(has_menu_call("install", GetTemplateFilename()));
  }
}

// Outside of an app sandbox the portal is never used, so a portal launcher
// left behind is replaced with a legacy one regardless of the feature state.
TEST_P(WebAppShortcutLinuxTest,
       CreateDesktopShortcutWithoutSandboxReplacesPortalLauncher) {
  base::nix::ScopedAppSandboxOverrideForTesting no_sandbox(
      base::nix::AppSandbox::kNone);
  EXPECT_FALSE(ShouldUseDynamicLauncherPortal());

  base::Environment* env = OsIntegrationTestOverrideImpl::Get()->environment();
  std::string portal_id = internals::GetPortalDesktopFileId(
      env, base::FilePath(GetTemplateFilename()));
  ASSERT_TRUE(base::CreateDirectory(GetApplicationsPath()));
  ASSERT_TRUE(base::WriteFile(GetApplicationsPath().Append(portal_id),
                              "[Desktop Entry]\n"));

  std::vector<std::vector<std::string>> xdg_calls;
  LaunchXdgUtilityForTesting launch_xdg_utility = base::BindLambdaForTesting(
      [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
        xdg_calls.push_back(argv);
        *exit_code = 0;
        return true;
      });
  SetLaunchXdgUtilityForTesting(launch_xdg_utility);

  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  ShortcutLocations locations;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;
  EXPECT_TRUE(CreateDesktopShortcutForTest(*shortcut_info, locations));

  auto has_menu_call = [&](std::string_view action, std::string_view file) {
    return std::ranges::any_of(
        xdg_calls, [&](const std::vector<std::string>& argv) {
          return argv.size() >= 2 && argv[0] == "xdg-desktop-menu" &&
                 argv[1] == action && argv.back().ends_with(file);
        });
  };
  EXPECT_TRUE(has_menu_call("uninstall", portal_id));
  EXPECT_TRUE(has_menu_call("install", GetTemplateFilename()));
}

// Uninstalling falls back to the legacy path when the portal can't be used
// (here because of the testing hook), which must also remove a launcher that
// was installed through the portal.
TEST_P(WebAppShortcutLinuxTest, DeleteDesktopShortcutsRemovesPortalLauncher) {
  base::Environment* env = OsIntegrationTestOverrideImpl::Get()->environment();
  std::string portal_id = internals::GetPortalDesktopFileId(
      env, base::FilePath(GetTemplateFilename()));
  ASSERT_NE(portal_id, GetTemplateFilename());
  ASSERT_TRUE(base::CreateDirectory(GetApplicationsPath()));
  ASSERT_TRUE(base::WriteFile(GetApplicationsPath().Append(portal_id),
                              "[Desktop Entry]\n"));

  std::vector<std::string> uninstalled;
  LaunchXdgUtilityForTesting launch_xdg_utility = base::BindLambdaForTesting(
      [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
        if (argv.size() >= 2 && argv[0] == "xdg-desktop-menu" &&
            argv[1] == "uninstall") {
          uninstalled.push_back(argv.back());
        }
        *exit_code = 0;
        return true;
      });
  SetLaunchXdgUtilityForTesting(launch_xdg_utility);

  EXPECT_TRUE(DeleteDesktopShortcutsForTest(GetProfilePath(), GetAppId()));
  EXPECT_THAT(uninstalled, testing::Contains(portal_id));
}

TEST_P(WebAppShortcutLinuxTest, GetInstalledAppDesktopEntryId) {
  base::Environment* env = OsIntegrationTestOverrideImpl::Get()->environment();
  ASSERT_TRUE(base::CreateDirectory(GetApplicationsPath()));

  // Empty profile path or empty/prefix-only app ID.
  EXPECT_EQ("",
            GetInstalledAppDesktopEntryId(env, base::FilePath(), GetAppId()));
  EXPECT_EQ("", GetInstalledAppDesktopEntryId(env, GetProfilePath(), ""));
  EXPECT_EQ(
      "", GetInstalledAppDesktopEntryId(env, GetProfilePath(), kCrxAppPrefix));

  // No file exists.
  EXPECT_EQ("",
            GetInstalledAppDesktopEntryId(env, GetProfilePath(), GetAppId()));

  // A file for another profile basename does not match.
  const base::FilePath other_profile_file =
      GetAppDesktopShortcutFilename(base::FilePath("Profile 2"), GetAppId());
  ASSERT_TRUE(base::WriteFile(GetApplicationsPath().Append(other_profile_file),
                              "[Desktop Entry]\n"));
  EXPECT_EQ("",
            GetInstalledAppDesktopEntryId(env, GetProfilePath(), GetAppId()));

  // Only the portal file exists.
  const base::FilePath shortcut_file(GetTemplateFilename());
  const base::FilePath portal_file(
      internals::GetPortalDesktopFileId(env, shortcut_file));
  ASSERT_NE(portal_file, shortcut_file);
  ASSERT_TRUE(base::WriteFile(GetApplicationsPath().Append(portal_file),
                              "[Desktop Entry]\n"));
  EXPECT_EQ(portal_file.RemoveFinalExtension().value(),
            GetInstalledAppDesktopEntryId(env, GetProfilePath(), GetAppId()));

  // CHROME_WEB_APP_DESKTOP_ID_PREFIX is set and only the unprefixed file
  // exists.
  ASSERT_TRUE(base::DeleteFile(GetApplicationsPath().Append(portal_file)));
  base::ScopedEnvironmentVariableOverride prefix_override(
      "CHROME_WEB_APP_DESKTOP_ID_PREFIX", "org.example.");
  ASSERT_TRUE(base::WriteFile(GetApplicationsPath().Append(shortcut_file),
                              "[Desktop Entry]\n"));
  EXPECT_EQ(shortcut_file.RemoveFinalExtension().value(),
            GetInstalledAppDesktopEntryId(env, GetProfilePath(), GetAppId()));
}

// The portal is only used in Flatpak. It doesn't support snaps, and isn't
// needed outside of an app sandbox.
TEST_P(WebAppShortcutLinuxTest, ShouldUseDynamicLauncherPortalOnlyInFlatpak) {
  {
    base::nix::ScopedAppSandboxOverrideForTesting flatpak(
        base::nix::AppSandbox::kFlatpak);
    EXPECT_EQ(ShouldUseDynamicLauncherPortal(), IsParamFeatureEnabled());
  }
  {
    base::nix::ScopedAppSandboxOverrideForTesting snap(
        base::nix::AppSandbox::kSnap);
    EXPECT_FALSE(ShouldUseDynamicLauncherPortal());
  }
  {
    base::nix::ScopedAppSandboxOverrideForTesting none(
        base::nix::AppSandbox::kNone);
    EXPECT_FALSE(ShouldUseDynamicLauncherPortal());
  }
}

// When the portal's Install call fails, the legacy install runs instead and the
// failure is recorded separately from legacy install failures.
TEST_P(WebAppShortcutLinuxTest, FinishPortalInstallFallsBackToLegacyOnFailure) {
  for (bool legacy_result : {true, false}) {
    SCOPED_TRACE(legacy_result);
    base::HistogramTester histograms;
    std::vector<std::vector<std::string>> xdg_calls;
    LaunchXdgUtilityForTesting launch_xdg_utility = base::BindLambdaForTesting(
        [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
          xdg_calls.push_back(argv);
          *exit_code = 0;
          return true;
        });
    SetLaunchXdgUtilityForTesting(launch_xdg_utility);

    int legacy_install_calls = 0;
    base::test::TestFuture<bool> future;
    internals::FinishPortalInstall(GetApplicationsPath(),
                                   base::BindLambdaForTesting([&] {
                                     ++legacy_install_calls;
                                     return legacy_result;
                                   }),
                                   future.GetCallback(),
                                   /*portal_success=*/false);

    EXPECT_EQ(future.Get(), legacy_result);
    EXPECT_EQ(legacy_install_calls, 1);
    EXPECT_TRUE(xdg_calls.empty());
    histograms.ExpectUniqueSample("Apps.CreateShortcuts.Linux.Result",
                                  /*kPortalInstallFailed*/ 11, 1);
  }
}

TEST_P(WebAppShortcutLinuxTest, FinishPortalInstallSuccessSkipsLegacy) {
  base::HistogramTester histograms;
  std::vector<std::vector<std::string>> xdg_calls;
  LaunchXdgUtilityForTesting launch_xdg_utility = base::BindLambdaForTesting(
      [&](const std::vector<std::string>& argv, int* exit_code) -> bool {
        xdg_calls.push_back(argv);
        *exit_code = 0;
        return true;
      });
  SetLaunchXdgUtilityForTesting(launch_xdg_utility);

  base::test::TestFuture<bool> future;
  internals::FinishPortalInstall(
      GetApplicationsPath(), base::BindOnce([]() -> bool {
        ADD_FAILURE() << "Legacy install must not run";
        return false;
      }),
      future.GetCallback(), /*portal_success=*/true);

  EXPECT_TRUE(future.Get());
  EXPECT_THAT(xdg_calls,
              testing::ElementsAre(testing::ElementsAre(
                  "update-desktop-database", GetApplicationsPath().value())));
  histograms.ExpectTotalCount("Apps.CreateShortcuts.Linux.Result", 0);
}

TEST_P(WebAppShortcutLinuxTest, GetShortcutIconBytesPrefersDownscaling) {
  gfx::ImageFamily family;
  family.Add(gfx::Image(CreateDefaultApplicationIcon(32)));
  family.Add(gfx::Image(CreateDefaultApplicationIcon(1024)));
  std::vector<uint8_t> png = GetShortcutIconBytes(family);
  gfx::Image image = gfx::Image::CreateFrom1xPNGBytes(png);
  EXPECT_EQ(image.Width(), 512);
  EXPECT_EQ(image.Height(), 512);
}

TEST_P(WebAppShortcutLinuxTest, GetShortcutIconBytesDoesNotUpscale) {
  gfx::ImageFamily family;
  family.Add(gfx::Image(CreateDefaultApplicationIcon(32)));
  family.Add(gfx::Image(CreateDefaultApplicationIcon(128)));
  std::vector<uint8_t> png = GetShortcutIconBytes(family);
  gfx::Image image = gfx::Image::CreateFrom1xPNGBytes(png);
  EXPECT_EQ(image.Width(), 128);
  EXPECT_EQ(image.Height(), 128);
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(WebAppShortcutLinuxTest);

// Verifies the default state of kWebAppsUseDynamicLauncherPortal without
// WithFeatureOverride: enabled in Flatpak, disabled in Snap and on the host.
TEST(WebAppShortcutLinuxDefaultFeatureTest,
     ShouldUseDynamicLauncherPortalEnabledByDefaultInFlatpak) {
  {
    base::nix::ScopedAppSandboxOverrideForTesting flatpak(
        base::nix::AppSandbox::kFlatpak);
    EXPECT_TRUE(ShouldUseDynamicLauncherPortal());
  }
  {
    base::nix::ScopedAppSandboxOverrideForTesting snap(
        base::nix::AppSandbox::kSnap);
    EXPECT_FALSE(ShouldUseDynamicLauncherPortal());
  }
  {
    base::nix::ScopedAppSandboxOverrideForTesting none(
        base::nix::AppSandbox::kNone);
    EXPECT_FALSE(ShouldUseDynamicLauncherPortal());
  }
}

// Runs in a snap with a fake $SNAP_REAL_HOME.
class WebAppShortcutLinuxSnapTest : public WebAppShortcutLinuxTest {
 public:
  void SetUp() override {
    WebAppShortcutLinuxTest::SetUp();
    ASSERT_TRUE(real_home_dir_.CreateUniqueTempDir());
    env()->Set("SNAP_REAL_HOME", real_home().value());
    ASSERT_TRUE(base::CreateDirectory(real_desktop()));
    SetLaunchXdgUtilityForTesting(base::BindLambdaForTesting(
        [this](const std::vector<std::string>& argv, int* exit_code) {
          xdg_calls_.push_back(argv);
          *exit_code = 0;
          return true;
        }));
  }

  void TearDown() override {
    SetLaunchXdgUtilityForTesting(LaunchXdgUtilityForTesting());
    WebAppShortcutLinuxTest::TearDown();
  }

  FakeEnvironment* env() {
    return OsIntegrationTestOverrideImpl::Get()->environment();
  }
  base::FilePath real_home() { return real_home_dir_.GetPath(); }
  base::FilePath real_data_dir() {
    return real_home().Append(".local").Append("share");
  }
  base::FilePath real_applications() {
    return real_data_dir().Append("applications");
  }
  base::FilePath real_desktop() { return real_home().Append("Desktop"); }
  base::FilePath real_icon_path() {
    return real_data_dir()
        .Append("icons")
        .Append("hicolor")
        .Append("512x512")
        .Append("apps")
        .Append("chrome-test_extension-Profile_1.png");
  }

  const std::vector<std::vector<std::string>>& xdg_calls() {
    return xdg_calls_;
  }

 private:
  base::nix::ScopedAppSandboxOverrideForTesting snap_{
      base::nix::AppSandbox::kSnap};
  base::ScopedTempDir real_home_dir_;
  std::vector<std::vector<std::string>> xdg_calls_;
};

// Launchers and icons are written directly into the real home, without
// xdg-utils (which the snap doesn't ship), and found there again.
TEST_P(WebAppShortcutLinuxSnapTest, CreateUpdateAndDeleteShortcuts) {
  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  ShortcutLocations locations;
  locations.on_desktop = true;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;
  ASSERT_TRUE(CreateDesktopShortcutForTest(*shortcut_info, locations));

  EXPECT_THAT(xdg_calls(),
              testing::ElementsAre(testing::ElementsAre(
                  "update-desktop-database", real_applications().value())));
  EXPECT_TRUE(base::PathExists(real_icon_path()));
  std::string expected_contents =
      shell_integration_linux::GetDesktopFileContents(
          shell_integration_linux::internal::GetChromeExePath(),
          GenerateApplicationNameFromInfo(*shortcut_info), shortcut_info->url,
          shortcut_info->app_id, shortcut_info->title, real_icon_path().value(),
          shortcut_info->profile_path, "", "", false, "",
          shortcut_info->actions);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(
      real_applications().Append(GetTemplateFilename()), &contents));
  EXPECT_EQ(expected_contents, contents);
  ASSERT_TRUE(base::ReadFileToString(
      real_desktop().Append(GetTemplateFilename()), &contents));
  EXPECT_EQ(expected_contents, contents);
  // Nothing is written to the snap's private directories.
  EXPECT_FALSE(
      base::PathExists(GetApplicationsPath().Append(GetTemplateFilename())));
  EXPECT_FALSE(
      base::PathExists(GetDesktopPath().Append(GetTemplateFilename())));

  ShortcutLocations existing = GetExistingShortcutLocations(
      /*env=*/nullptr, GetProfilePath(), GetAppId());
  EXPECT_TRUE(existing.on_desktop);
  EXPECT_EQ(APP_MENU_LOCATION_SUBDIR_CHROMEAPPS,
            existing.applications_menu_location);

  // Updates replace the launchers, which stay visible.
  ASSERT_TRUE(base::WriteFile(real_applications().Append(GetTemplateFilename()),
                              "[Desktop Entry]\n"));
  EXPECT_TRUE(UpdateDesktopShortcutsForTest(*shortcut_info, std::nullopt));
  ASSERT_TRUE(base::ReadFileToString(
      real_applications().Append(GetTemplateFilename()), &contents));
  EXPECT_EQ(expected_contents, contents);

  // Deleting the launcher updates mimeinfo.cache again.
  size_t xdg_calls_before_delete = xdg_calls().size();
  EXPECT_TRUE(DeleteDesktopShortcutsForTest(GetProfilePath(), GetAppId()));
  EXPECT_FALSE(
      base::PathExists(real_applications().Append(GetTemplateFilename())));
  EXPECT_FALSE(base::PathExists(real_desktop().Append(GetTemplateFilename())));
  EXPECT_FALSE(base::PathExists(real_icon_path()));
  EXPECT_EQ(xdg_calls_before_delete + 1, xdg_calls().size());
  EXPECT_THAT(xdg_calls(),
              testing::Each(testing::ElementsAre("update-desktop-database",
                                                 real_applications().value())));
}

// Without write access to the real home (e.g. with the personal-files plugs
// disconnected), creation fails.
TEST_P(WebAppShortcutLinuxSnapTest, CreateShortcutFailsWithoutWriteAccess) {
  ASSERT_TRUE(base::CreateDirectory(real_applications()));
  ASSERT_TRUE(base::SetPosixFilePermissions(real_applications(), 0500));

  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  ShortcutLocations locations;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;
  EXPECT_FALSE(CreateDesktopShortcutForTest(*shortcut_info, locations));
  EXPECT_FALSE(
      base::PathExists(real_applications().Append(GetTemplateFilename())));
  EXPECT_THAT(xdg_calls(), testing::IsEmpty());
}

// A relative $SNAP_REAL_HOME is ignored, and xdg-utils are used as before.
TEST_P(WebAppShortcutLinuxSnapTest, RelativeRealHomeUsesXdgUtils) {
  env()->Set("SNAP_REAL_HOME", "relative/home");

  std::unique_ptr<ShortcutInfo> shortcut_info = GetShortcutInfo();
  ShortcutLocations locations;
  locations.applications_menu_location = APP_MENU_LOCATION_SUBDIR_CHROMEAPPS;
  EXPECT_TRUE(CreateDesktopShortcutForTest(*shortcut_info, locations));
  EXPECT_TRUE(std::ranges::any_of(
      xdg_calls(), [](const std::vector<std::string>& argv) {
        return argv.size() >= 2 && argv[0] == "xdg-desktop-menu" &&
               argv[1] == "install";
      }));
  EXPECT_FALSE(base::PathExists(real_data_dir()));
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(WebAppShortcutLinuxSnapTest);

#if BUILDFLAG(USE_DBUS)
TEST(WebAppShortcutLinuxDesktopIconsTest, HasActiveDesktopIconsExtension) {
  auto list_extensions = [](const std::string& uuid, double state) {
    std::map<std::string, std::map<std::string, dbus_utils::Variant>>
        extensions;
    extensions["status-icons@gnome-shell-extensions.gcampax.github.com"]
              ["state"] = dbus_utils::Variant::Wrap<"d">(1.0);
    extensions[uuid]["state"] = dbus_utils::Variant::Wrap<"d">(state);
    return extensions;
  };
  // GNOME Shell's ExtensionState is 1 for active and 2 for inactive.
  EXPECT_TRUE(internals::HasActiveDesktopIconsExtension(
      list_extensions("ding@rastersoft.com", 1)));
  EXPECT_FALSE(internals::HasActiveDesktopIconsExtension(
      list_extensions("ding@rastersoft.com", 2)));
  EXPECT_FALSE(internals::HasActiveDesktopIconsExtension(
      list_extensions("other@example.com", 1)));
}
#endif  // BUILDFLAG(USE_DBUS)

}  // namespace web_app
