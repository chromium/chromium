// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/shell_integration_linux.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/ptr_util.h"
#include "base/nix/xdg_util.h"
#include "base/path_service.h"
#include "base/scoped_environment_variable_override.h"
#include "base/strings/cstring_view.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/external_protocol/features.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/chrome_paths_internal.h"
#include "components/services/app_service/public/cpp/file_handler.h"
#include "components/version_info/channel.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/ozone/public/ozone_platform.h"
#include "url/gurl.h"

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/test/base/scoped_channel_override.h"
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

using ::testing::ElementsAre;

namespace shell_integration_linux {

namespace {

// Provides mock environment variables values based on a stored map.
class MockEnvironment : public base::Environment {
 public:
  MockEnvironment() = default;

  MockEnvironment(const MockEnvironment&) = delete;
  MockEnvironment& operator=(const MockEnvironment&) = delete;

  void Set(base::cstring_view name, const std::string& value) {
    variables_[std::string(name)] = value;
  }

  std::optional<std::string> GetVar(base::cstring_view variable_name) override {
    if (!variables_.contains(std::string(variable_name))) {
      return std::nullopt;
    }
    return variables_[std::string(variable_name)];
  }

  bool SetVar(base::cstring_view variable_name,
              const std::string& new_value) override {
    ADD_FAILURE();
    return false;
  }

  bool UnSetVar(base::cstring_view variable_name) override {
    ADD_FAILURE();
    return false;
  }

 private:
  std::map<std::string, std::string> variables_;
};

// Expects that "MimeType=" appears in `contents` only as the key at the start
// of a line.
void ExpectMimeTypeOnlyAsKey(const std::string& contents) {
  constexpr std::string_view kKey = "MimeType=";
  for (std::string_view line : base::SplitStringPiece(
           contents, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL)) {
    size_t offset = line.starts_with(kKey) ? kKey.size() : 0;
    EXPECT_EQ(line.find(kKey, offset), std::string_view::npos)
        << "Line: " << line;
  }
}

}  // namespace

TEST(ShellIntegrationTest, GetExistingShortcutContents) {
  const char kTemplateFilename[] = "shortcut-test.desktop";
  base::FilePath kTemplateFilepath(kTemplateFilename);
  const char kTestData1[] = "a magical testing string";
  const char kTestData2[] = "a different testing string";

  content::BrowserTaskEnvironment task_environment;

  // Test that it searches $XDG_DATA_HOME/applications.
  {
    base::ScopedTempDir temp_dir;
    ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

    MockEnvironment env;
    env.Set("XDG_DATA_HOME", temp_dir.GetPath().value());
    // Create a file in a non-applications directory. This should be ignored.
    ASSERT_TRUE(base::WriteFile(temp_dir.GetPath().Append(kTemplateFilename),
                                kTestData2));
    ASSERT_TRUE(
        base::CreateDirectory(temp_dir.GetPath().Append("applications")));
    ASSERT_TRUE(base::WriteFile(
        temp_dir.GetPath().Append("applications").Append(kTemplateFilename),
        kTestData1));
    std::string contents;
    ASSERT_TRUE(
        GetExistingShortcutContents(&env, kTemplateFilepath, &contents));
    EXPECT_EQ(kTestData1, contents);
  }

  // Test that it falls back to $HOME/.local/share/applications.
  {
    base::ScopedTempDir temp_dir;
    ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

    MockEnvironment env;
    base::ScopedPathOverride home_override(base::DIR_HOME, temp_dir.GetPath(),
                                           true /* absolute? */,
                                           false /* create? */);
    ASSERT_TRUE(base::CreateDirectory(
        temp_dir.GetPath().Append(".local/share/applications")));
    ASSERT_TRUE(base::WriteFile(temp_dir.GetPath()
                                    .Append(".local/share/applications")
                                    .Append(kTemplateFilename),
                                kTestData1));
    std::string contents;
    ASSERT_TRUE(
        GetExistingShortcutContents(&env, kTemplateFilepath, &contents));
    EXPECT_EQ(kTestData1, contents);
  }

  // Test that it searches $XDG_DATA_DIRS/applications.
  {
    base::ScopedTempDir temp_dir;
    ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

    MockEnvironment env;
    env.Set("XDG_DATA_DIRS", temp_dir.GetPath().value());
    ASSERT_TRUE(
        base::CreateDirectory(temp_dir.GetPath().Append("applications")));
    ASSERT_TRUE(base::WriteFile(
        temp_dir.GetPath().Append("applications").Append(kTemplateFilename),
        kTestData2));
    std::string contents;
    ASSERT_TRUE(
        GetExistingShortcutContents(&env, kTemplateFilepath, &contents));
    EXPECT_EQ(kTestData2, contents);
  }

  // Test that it searches $X/applications for each X in $XDG_DATA_DIRS.
  {
    base::ScopedTempDir temp_dir1;
    ASSERT_TRUE(temp_dir1.CreateUniqueTempDir());
    base::ScopedTempDir temp_dir2;
    ASSERT_TRUE(temp_dir2.CreateUniqueTempDir());

    MockEnvironment env;
    env.Set("XDG_DATA_DIRS",
            temp_dir1.GetPath().value() + ":" + temp_dir2.GetPath().value());
    // Create a file in a non-applications directory. This should be ignored.
    ASSERT_TRUE(base::WriteFile(temp_dir1.GetPath().Append(kTemplateFilename),
                                kTestData1));
    // Only create a findable desktop file in the second path.
    ASSERT_TRUE(
        base::CreateDirectory(temp_dir2.GetPath().Append("applications")));
    ASSERT_TRUE(base::WriteFile(
        temp_dir2.GetPath().Append("applications").Append(kTemplateFilename),
        kTestData2));
    std::string contents;
    ASSERT_TRUE(
        GetExistingShortcutContents(&env, kTemplateFilepath, &contents));
    EXPECT_EQ(kTestData2, contents);
  }
}

// In a snap, launchers are installed into the real home, which isn't one of the
// XDG data directories, so it's searched first.
TEST(ShellIntegrationTest, GetExistingShortcutContentsInSnap) {
  const base::FilePath kFilename("shortcut-test.desktop");
  content::BrowserTaskEnvironment task_environment;
  base::nix::ScopedAppSandboxOverrideForTesting snap(
      base::nix::AppSandbox::kSnap);
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath real_home = temp_dir.GetPath().Append("real-home");
  base::FilePath snap_data_home = temp_dir.GetPath().Append("snap-data-home");

  MockEnvironment env;
  env.Set("XDG_DATA_HOME", snap_data_home.value());
  env.Set("SNAP_REAL_HOME", real_home.value());
  base::FilePath applications_dir =
      real_home.Append(".local").Append("share").Append("applications");
  ASSERT_TRUE(base::CreateDirectory(applications_dir));
  ASSERT_TRUE(base::WriteFile(applications_dir.Append(kFilename), "real"));
  ASSERT_TRUE(base::CreateDirectory(snap_data_home.Append("applications")));
  ASSERT_TRUE(base::WriteFile(
      snap_data_home.Append("applications").Append(kFilename), "snap"));

  std::string contents;
  ASSERT_TRUE(GetExistingShortcutContents(&env, kFilename, &contents));
  EXPECT_EQ("real", contents);
}

TEST(ShellIntegrationTest, GetHostXDGDataWriteLocation) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath real_home = temp_dir.GetPath().Append("real-home");
  base::FilePath data_home = temp_dir.GetPath().Append("data-home");

  MockEnvironment env;
  env.Set("XDG_DATA_HOME", data_home.value());
  env.Set("SNAP_REAL_HOME", real_home.value());

  {
    base::nix::ScopedAppSandboxOverrideForTesting none(
        base::nix::AppSandbox::kNone);
    EXPECT_TRUE(GetSnapRealHome(&env).empty());
    EXPECT_EQ(data_home, GetHostXDGDataWriteLocation(&env));
  }
  {
    base::nix::ScopedAppSandboxOverrideForTesting flatpak(
        base::nix::AppSandbox::kFlatpak);
    EXPECT_TRUE(GetSnapRealHome(&env).empty());
    EXPECT_EQ(data_home, GetHostXDGDataWriteLocation(&env));
  }
  {
    base::nix::ScopedAppSandboxOverrideForTesting snap(
        base::nix::AppSandbox::kSnap);
    EXPECT_EQ(real_home, GetSnapRealHome(&env));
    EXPECT_EQ(real_home.Append(".local").Append("share"),
              GetHostXDGDataWriteLocation(&env));
  }
}

// An unset, empty or relative SNAP_REAL_HOME falls back to XDG_DATA_HOME.
TEST(ShellIntegrationTest, GetHostXDGDataWriteLocationInvalidSnapRealHome) {
  base::nix::ScopedAppSandboxOverrideForTesting snap(
      base::nix::AppSandbox::kSnap);
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath data_home = temp_dir.GetPath().Append("data-home");

  {
    MockEnvironment env;
    env.Set("XDG_DATA_HOME", data_home.value());
    EXPECT_TRUE(GetSnapRealHome(&env).empty());
    EXPECT_EQ(data_home, GetHostXDGDataWriteLocation(&env));
  }
  for (const char* real_home : {"", "relative/home"}) {
    SCOPED_TRACE(real_home);
    MockEnvironment env;
    env.Set("XDG_DATA_HOME", data_home.value());
    env.Set("SNAP_REAL_HOME", real_home);
    EXPECT_TRUE(GetSnapRealHome(&env).empty());
    EXPECT_EQ(data_home, GetHostXDGDataWriteLocation(&env));
  }
}

TEST(ShellIntegrationTest, GetHostDesktopDirectory) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath real_home = temp_dir.GetPath().Append("real-home");
  base::FilePath desktop = temp_dir.GetPath().Append("desktop");
  base::ScopedPathOverride desktop_override(base::DIR_USER_DESKTOP, desktop);

  MockEnvironment env;
  env.Set("SNAP_REAL_HOME", real_home.value());

  {
    base::nix::ScopedAppSandboxOverrideForTesting none(
        base::nix::AppSandbox::kNone);
    EXPECT_EQ(desktop, GetHostDesktopDirectory(&env));
  }

  base::nix::ScopedAppSandboxOverrideForTesting snap(
      base::nix::AppSandbox::kSnap);
  // Without user-dirs.dirs, the desktop is $SNAP_REAL_HOME/Desktop.
  EXPECT_EQ(real_home.Append("Desktop"), GetHostDesktopDirectory(&env));

  base::FilePath user_dirs =
      real_home.Append(".config").Append("user-dirs.dirs");
  ASSERT_TRUE(base::CreateDirectory(user_dirs.DirName()));
  const struct {
    std::string_view contents;
    base::FilePath expected;
  } kTestCases[] = {
      {"# XDG_DESKTOP_DIR=\"$HOME/Commented\"\n"
       "XDG_DOWNLOAD_DIR=\"$HOME/Downloads\"\n"
       "XDG_DESKTOP_DIR=\"$HOME/Schreibtisch\"\n",
       real_home.Append("Schreibtisch")},
      {"XDG_DESKTOP_DIR=\"$HOME/a/b\"", real_home.Append("a").Append("b")},
      {"XDG_DESKTOP_DIR=\"/absolute/desktop\"",
       base::FilePath("/absolute/desktop")},
      {"XDG_DESKTOP_DIR=\"$HOME/\"", real_home},
      {"XDG_DESKTOP_DIR=\"$HOMEDIR/x\"", real_home.Append("Desktop")},
      {"XDG_DESKTOP_DIR=\"relative\"", real_home.Append("Desktop")},
      {"XDG_DESKTOP_DIR=\"$HOME/unterminated", real_home.Append("Desktop")},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.contents);
    ASSERT_TRUE(base::WriteFile(user_dirs, test_case.contents));
    EXPECT_EQ(test_case.expected, GetHostDesktopDirectory(&env));
  }
}

TEST(ShellIntegrationTest, GetExistingProfileShortcutFilenames) {
  base::FilePath kProfilePath("a/b/c/Profile Name?");
  const char kApp1Filename[] = "chrome-extension1-Profile_Name_.desktop";
  const char kApp2Filename[] = "chrome-extension2-Profile_Name_.desktop";
  const char kUnrelatedAppFilename[] = "chrome-extension-Other_Profile.desktop";

  content::BrowserTaskEnvironment task_environment;

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  ASSERT_TRUE(base::WriteFile(temp_dir.GetPath().Append(kApp1Filename), ""));
  ASSERT_TRUE(base::WriteFile(temp_dir.GetPath().Append(kApp2Filename), ""));
  // This file should not be returned in the results.
  ASSERT_TRUE(
      base::WriteFile(temp_dir.GetPath().Append(kUnrelatedAppFilename), ""));
  std::vector<base::FilePath> paths =
      GetExistingProfileShortcutFilenames(kProfilePath, temp_dir.GetPath());
  // Path order is arbitrary. Sort the output for consistency.
  std::sort(paths.begin(), paths.end());
  EXPECT_THAT(paths,
              ElementsAre(base::FilePath(kApp1Filename),
                          base::FilePath(kApp2Filename)));
}

TEST(ShellIntegrationTest, GetUniqueWebShortcutFilenameFromUrl) {
  base::ScopedTempDir desktop_dir;
  ASSERT_TRUE(desktop_dir.CreateUniqueTempDir());
  std::vector<std::pair<std::string, GURL>> test_cases = {
      {"http___foo_.desktop", GURL("http://foo")},
      {"http___foo_bar_.desktop", GURL("http://foo/bar/")},
      {"http___foo_bar_a=b&c=d.desktop", GURL("http://foo/bar?a=b&c=d")},

      // Now we're starting to be more evil...
      {"http___foo_.desktop", GURL("http://foo/bar/baz/../../../../../")},
      {"http___foo_.desktop", GURL("http://foo/bar/././../baz/././../")},
      {"http___.._.desktop", GURL("http://../../../../")},
  };
  for (const auto& [expected, gurl_input] : test_cases) {
    std::optional<base::SafeBaseName> file_base_name =
        GetUniqueWebShortcutFilename(gurl_input.spec(), desktop_dir.GetPath());
    ASSERT_TRUE(file_base_name);
    EXPECT_EQ(
        base::StrCat({chrome::kBrowserProcessExecutableName, "-", expected}),
        file_base_name->path().value())
        << " while testing " << gurl_input.spec();
  }
}

TEST(ShellIntegrationTest, GetUniqueWebShortcutFilename) {
  base::ScopedTempDir desktop_dir;
  ASSERT_TRUE(desktop_dir.CreateUniqueTempDir());
  std::vector<std::pair<std::string, std::string>> test_cases = {
      {"Test_test.desktop", "Test test"},
      {"What_about__newlines.desktop", "What\nabout\n\rnewlines"},
      {"______.desktop", "\\//\\//"},
  };
  for (const auto& [expected, input] : test_cases) {
    std::optional<base::SafeBaseName> file_base_name =
        GetUniqueWebShortcutFilename(input, desktop_dir.GetPath());
    ASSERT_TRUE(file_base_name);
    EXPECT_EQ(
        base::StrCat({chrome::kBrowserProcessExecutableName, "-", expected}),
        file_base_name->path().value())
        << " while testing " << input;
  }
}

TEST(ShellIntegrationTest, GetUniqueWebShortcutFilenameEmptyDesktopPath) {
  EXPECT_FALSE(GetUniqueWebShortcutFilename("Test test", base::FilePath()));
}

TEST(ShellIntegrationTest, GetUniqueWebShortcutUnique) {
  const std::string kTestName = "Test test";

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath& desktop_dir = temp_dir.GetPath();

  // Create the first file option.
  std::optional<base::SafeBaseName> file_base_name =
      GetUniqueWebShortcutFilename(kTestName, desktop_dir);
  ASSERT_TRUE(file_base_name);
  std::string expected_name = base::StrCat(
      {chrome::kBrowserProcessExecutableName, "-Test_test.desktop"});
  EXPECT_EQ(expected_name, file_base_name->path().value());
  ASSERT_TRUE(
      base::WriteFile(desktop_dir.Append(file_base_name->path()), "test data"));

  // The second call should guarantee uniqueness, and change the name without a
  // whitespace.
  std::optional<base::SafeBaseName> second_file_base_name =
      GetUniqueWebShortcutFilename(kTestName, desktop_dir);
  ASSERT_TRUE(second_file_base_name);
  std::string expected_second_name = base::StrCat(
      {chrome::kBrowserProcessExecutableName, "-Test_test_1.desktop"});
  EXPECT_EQ(expected_second_name, second_file_base_name->path().value());
}

// Uniqueness is checked only in the given directory, e.g. in a snap, a file on
// the host desktop doesn't affect a name chosen for the snap's own desktop.
TEST(ShellIntegrationTest, GetUniqueWebShortcutUniqueInGivenDirectory) {
  base::ScopedTempDir host_desktop_dir;
  ASSERT_TRUE(host_desktop_dir.CreateUniqueTempDir());
  base::ScopedTempDir snap_desktop_dir;
  ASSERT_TRUE(snap_desktop_dir.CreateUniqueTempDir());
  const std::string expected_name = base::StrCat(
      {chrome::kBrowserProcessExecutableName, "-Test_test.desktop"});
  ASSERT_TRUE(
      base::WriteFile(host_desktop_dir.GetPath().Append(expected_name), ""));

  std::optional<base::SafeBaseName> file_base_name =
      GetUniqueWebShortcutFilename("Test test", snap_desktop_dir.GetPath());
  ASSERT_TRUE(file_base_name);
  EXPECT_EQ(expected_name, file_base_name->path().value());
  ASSERT_TRUE(base::WriteFile(
      snap_desktop_dir.GetPath().Append(file_base_name->path()), ""));

  file_base_name =
      GetUniqueWebShortcutFilename("Test test", snap_desktop_dir.GetPath());
  ASSERT_TRUE(file_base_name);
  EXPECT_EQ(base::StrCat({chrome::kBrowserProcessExecutableName,
                          "-Test_test_1.desktop"}),
            file_base_name->path().value());
}

TEST(ShellIntegrationTest, GetDesktopFileContents) {
  const base::FilePath kChromeExePath("/opt/google/chrome/google-chrome");
  struct TestCases {
    const char* const url;
    const char* const title;
    const char* const icon_name;
    const char* const categories;
    const char* const mime_type;
    bool nodisplay;
    std::string expected_output;
  };
  const auto test_cases = std::to_array<TestCases>({
      // Real-world case.
      {"http://gmail.com", "GMail", "chrome-http__gmail.com", "", "", false,

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Terminal=false\n"
       "Type=Application\n"
       "Name=GMail\n"
       "Exec=/opt/google/chrome/google-chrome --app=http://gmail.com/\n"
       "Icon=chrome-http__gmail.com\n"
       "StartupWMClass=gmail.com\n"},

      // Make sure that empty icons are replaced by the chrome icon.
      {"http://gmail.com", "GMail", "", "", "", false,

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Terminal=false\n"
       "Type=Application\n"
       "Name=GMail\n"
       "Exec=/opt/google/chrome/google-chrome --app=http://gmail.com/\n"
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
       "Icon=google-chrome\n"
#else
       "Icon=chromium-browser\n"
#endif
       "StartupWMClass=gmail.com\n"},

      // Test adding categories and NoDisplay=true.
      {"http://gmail.com", "GMail", "chrome-http__gmail.com",
       "Graphics;Education;", "", true,

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Terminal=false\n"
       "Type=Application\n"
       "Name=GMail\n"
       "Exec=/opt/google/chrome/google-chrome --app=http://gmail.com/\n"
       "Icon=chrome-http__gmail.com\n"
       "Categories=Graphics;Education;\n"
       "NoDisplay=true\n"
       "StartupWMClass=gmail.com\n"},

      // Now we're starting to be more evil...
      {"http://evil.com/evil --join-the-b0tnet", "Ownz0red\nExec=rm -rf /",
       "chrome-http__evil.com_evil", "", "", false,

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Terminal=false\n"
       "Type=Application\n"
       "Name=http://evil.com/evil%20--join-the-b0tnet\n"
       "Exec=/opt/google/chrome/google-chrome "
       "--app=http://evil.com/evil%%20--join-the-b0tnet\n"
       "Icon=chrome-http__evil.com_evil\n"
       "StartupWMClass=evil.com__evil%20--join-the-b0tnet\n"},
      {"http://evil.com/evil; rm -rf /; \"; rm -rf $HOME >ownz0red",
       "Innocent Title", "chrome-http__evil.com_evil", "", "", false,

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Terminal=false\n"
       "Type=Application\n"
       "Name=Innocent Title\n"
       "Exec=/opt/google/chrome/google-chrome "
       "\"--app=http://evil.com/evil;%%20rm%%20-rf%%20/;%%20%%22;%%20rm%%20"
       // Note: $ is escaped as \$ within an arg to Exec, and then
       // the \ is escaped as \\ as all strings in a Desktop file should
       // be; finally, \\ becomes \\\\ when represented in a C++ string!
       "-rf%%20\\\\$HOME%%20%%3Eownz0red\"\n"
       "Icon=chrome-http__evil.com_evil\n"
       "StartupWMClass=evil.com__evil;%20rm%20-rf%20_;%20%22;%20"
       "rm%20-rf%20$HOME%20%3Eownz0red\n"},
      {"http://evil.com/evil | cat `echo ownz0red` >/dev/null",
       "Innocent Title", "chrome-http__evil.com_evil", "", "", false,

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Terminal=false\n"
       "Type=Application\n"
       "Name=Innocent Title\n"
       "Exec=/opt/google/chrome/google-chrome "
       "--app=http://evil.com/evil%%20%%7C%%20cat%%20%%60echo%%20ownz0red"
       "%%60%%20%%3E/dev/null\n"
       "Icon=chrome-http__evil.com_evil\n"
       "StartupWMClass=evil.com__evil%20%7C%20cat%20%60echo%20ownz0red"
       "%60%20%3E_dev_null\n"},
      // Test setting mime type
      {"https://paint.app", "Paint", "chrome-https__paint.app", "Image",
       "image/png;image/jpg", false,

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Terminal=false\n"
       "Type=Application\n"
       "Name=Paint\n"
       "MimeType=image/png;image/jpg;" +
           shell_integration_linux::GetDirectLaunchMimeTypeHandler() +
           "\n"
           "Exec=/opt/google/chrome/google-chrome --app=https://paint.app/ %U\n"
           "Icon=chrome-https__paint.app\n"
           "Categories=Image\n"
           "StartupWMClass=paint.app\n"},

      // Test evil mime type.
      {"https://paint.app", "Evil Paint", "chrome-https__paint.app", "Image",
       "image/png\nExec=rm -rf /", false,

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Terminal=false\n"
       "Type=Application\n"
       "Name=Evil Paint\n"
       "Exec=/opt/google/chrome/google-chrome --app=https://paint.app/\n"
       "Icon=chrome-https__paint.app\n"
       "Categories=Image\n"
       "StartupWMClass=paint.app\n"},

      // Test setting mime type with static scheme handlers.
      {"https://test.app", "Test App", "chrome-https__test.app", "App",
       "image/png;image/jpeg", false,

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Terminal=false\n"
       "Type=Application\n"
       "Name=Test App\n"
       "MimeType=image/png;image/jpeg;" +
           shell_integration_linux::GetDirectLaunchMimeTypeHandler() +
           "\n"
           "Exec=/opt/google/chrome/google-chrome --app=https://test.app/ %U\n"
           "Icon=chrome-https__test.app\n"
           "Categories=App\n"
           "StartupWMClass=test.app\n"},
  });

  for (size_t i = 0; i < std::size(test_cases); i++) {
    SCOPED_TRACE(i);
    EXPECT_EQ(
        test_cases[i].expected_output,
        GetDesktopFileContents(
            kChromeExePath,
            web_app::GenerateApplicationNameFromURL(GURL(test_cases[i].url)),
            GURL(test_cases[i].url), std::string(),
            base::ASCIIToUTF16(test_cases[i].title), test_cases[i].icon_name,
            base::FilePath(), test_cases[i].categories, test_cases[i].mime_type,
            test_cases[i].nodisplay, "", {}));
  }
}

TEST(ShellIntegrationTest, GetDesktopFileContentsForApps) {
  base::ScopedEnvironmentVariableOverride scoped_override(
      "CHROME_WEB_APP_DESKTOP_ID_PREFIX");
  const base::FilePath kChromeExePath("/opt/google/chrome/google-chrome");
  struct TestCases {
    const char* const url;
    const char* const title;
    const char* const icon_name;
    bool nodisplay;
    std::set<web_app::DesktopActionInfo> action_info;
    const char* const expected_output;
  };
  const auto test_cases = std::to_array<TestCases>({
      // Test Shortcut Menu actions.
      {"https://example.app",
       "Lawful example",
       "IconName",
       false,
       {
           web_app::DesktopActionInfo("action1", "Action 1",
                                      GURL("https://example.com/action1")),
           web_app::DesktopActionInfo("action2", "Action 2",
                                      GURL("https://example.com/action2")),
           web_app::DesktopActionInfo("action3", "Action 3",
                                      GURL("https://example.com/action3")),
           web_app::DesktopActionInfo("action4", "Action 4",
                                      GURL("https://example.com/action4")),
           web_app::DesktopActionInfo("action5", "Action 5",
                                      GURL("https://example.com/action%205")),
       },

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Terminal=false\n"
       "Type=Application\n"
       "Name=Lawful example\n"
       "Exec=/opt/google/chrome/google-chrome --profile-directory=Default "
       "--app-id=TestAppId\n"
       "Icon=IconName\n"
       "StartupWMClass=chrome-TestAppId-Default\n"
       "Actions=action1;action2;action3;action4;action5\n\n"
       "[Desktop Action action1]\n"
       "Name=Action 1\n"
       "Exec=/opt/google/chrome/google-chrome --profile-directory=Default "
       "--app-id=TestAppId "
       "--app-launch-url-for-shortcuts-menu-item=https://example.com/"
       "action1\n\n"
       "[Desktop Action action2]\n"
       "Name=Action 2\n"
       "Exec=/opt/google/chrome/google-chrome --profile-directory=Default "
       "--app-id=TestAppId "
       "--app-launch-url-for-shortcuts-menu-item=https://example.com/"
       "action2\n\n"
       "[Desktop Action action3]\n"
       "Name=Action 3\n"
       "Exec=/opt/google/chrome/google-chrome --profile-directory=Default "
       "--app-id=TestAppId "
       "--app-launch-url-for-shortcuts-menu-item=https://example.com/"
       "action3\n\n"
       "[Desktop Action action4]\n"
       "Name=Action 4\n"
       "Exec=/opt/google/chrome/google-chrome --profile-directory=Default "
       "--app-id=TestAppId "
       "--app-launch-url-for-shortcuts-menu-item=https://example.com/"
       "action4\n\n"
       "[Desktop Action action5]\n"
       "Name=Action 5\n"
       "Exec=/opt/google/chrome/google-chrome --profile-directory=Default "
       "--app-id=TestAppId "
       "--app-launch-url-for-shortcuts-menu-item=https://example.com/"
       "action%%205\n"},
  });

  for (size_t i = 0; i < std::size(test_cases); i++) {
    SCOPED_TRACE(i);
    EXPECT_EQ(test_cases[i].expected_output,
              GetDesktopFileContents(
                  kChromeExePath,
                  web_app::GenerateApplicationNameFromAppId("TestAppId"),
                  GURL(test_cases[i].url), "TestAppId",
                  base::ASCIIToUTF16(test_cases[i].title),
                  test_cases[i].icon_name, base::FilePath("Default"), "", "",
                  test_cases[i].nodisplay, "", test_cases[i].action_info));
  }
}

TEST(ShellIntegrationTest, GetDirectoryFileContents) {
  struct TestCases {
    const char* const title;
    const char* const icon_name;
    const char* const expected_output;
  };
  const auto test_cases = std::to_array<TestCases>({
      // Real-world case.
      {"Chrome Apps", "chrome-apps",

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Type=Directory\n"
       "Name=Chrome Apps\n"
       "Icon=chrome-apps\n"},

      // Make sure that empty icons are replaced by the chrome icon.
      {"Chrome Apps", "",

       "[Desktop Entry]\n"
       "Version=1.0\n"
       "Type=Directory\n"
       "Name=Chrome Apps\n"
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
       "Icon=google-chrome\n"
#else
       "Icon=chromium-browser\n"
#endif
      },
  });

  for (size_t i = 0; i < std::size(test_cases); i++) {
    SCOPED_TRACE(i);
    EXPECT_EQ(test_cases[i].expected_output,
              GetDirectoryFileContents(base::ASCIIToUTF16(test_cases[i].title),
                                       test_cases[i].icon_name));
  }
}

TEST(ShellIntegrationTest, GetMimeTypesRegistrationFilename) {
  const struct {
    const char* const profile_path;
    const char* const app_id;
    const char* const expected_filename;
  } test_cases[] = {
      {"Default", "app-id", "-app-id-Default.xml"},
      {"Default Profile", "app-id", "-app-id-Default_Profile.xml"},
      {"foo/Default", "app-id", "-app-id-Default.xml"},
      {"Default*Profile", "app-id", "-app-id-Default_Profile.xml"}};
  std::string browser_name(chrome::kBrowserProcessExecutableName);

  for (const auto& test_case : test_cases) {
    const base::FilePath filename =
        GetMimeTypesRegistrationFilename(base::FilePath(test_case.profile_path),
                                         webapps::AppId(test_case.app_id));
    EXPECT_EQ(browser_name + test_case.expected_filename, filename.value());
  }
}

TEST(ShellIntegrationTest, GetMimeTypesRegistrationFileContents) {
  apps::FileHandlers file_handlers;
  {
    apps::FileHandler file_handler;
    {
      apps::FileHandler::AcceptEntry accept_entry;
      accept_entry.mime_type = "application/foo";
      accept_entry.file_extensions.insert(".foo");
      file_handler.accept.push_back(accept_entry);
    }
    file_handler.display_name = u"FoO";
    file_handlers.push_back(file_handler);
  }
  {
    apps::FileHandler file_handler;
    {
      apps::FileHandler::AcceptEntry accept_entry;
      accept_entry.mime_type = "application/foobar";
      accept_entry.file_extensions.insert(".foobar");
      file_handler.accept.push_back(accept_entry);
    }
    file_handlers.push_back(file_handler);
  }
  {
    apps::FileHandler file_handler;
    {
      apps::FileHandler::AcceptEntry accept_entry;
      accept_entry.mime_type = "application/bar";
      // A name that has a reserved XML character.
      file_handler.display_name = u"ba<r";
      accept_entry.file_extensions.insert(".bar");
      accept_entry.file_extensions.insert(".baz");
      file_handler.accept.push_back(accept_entry);
    }
    file_handlers.push_back(file_handler);
  }

  const std::string file_contents =
      GetMimeTypesRegistrationFileContents(file_handlers);
  const std::string expected_file_contents =
      "<?xml version=\"1.0\"?>\n"
      "<mime-info "
      "xmlns=\"http://www.freedesktop.org/standards/shared-mime-info\">\n"
      " <mime-type type=\"application/foo\">\n"
      "  <comment>FoO</comment>\n"
      "  <glob pattern=\"*.foo\"/>\n"
      " </mime-type>\n"
      " <mime-type type=\"application/foobar\">\n"
      "  <glob pattern=\"*.foobar\"/>\n"
      " </mime-type>\n"
      " <mime-type type=\"application/bar\">\n"
      "  <comment>ba&lt;r</comment>\n"
      "  <glob pattern=\"*.bar\"/>\n"
      "  <glob pattern=\"*.baz\"/>\n"
      " </mime-type>\n"
      "</mime-info>\n";

  EXPECT_EQ(file_contents, expected_file_contents);
}

TEST(ShellIntegrationTest,
     GetMimeTypesRegistrationFileContentsFiltersSchemeHandlers) {
  apps::FileHandlers file_handlers;
  {
    apps::FileHandler file_handler;
    {
      apps::FileHandler::AcceptEntry accept_entry;
      // "x-scheme-handler/*" is a FreeDesktop pseudo-MIME type for URL scheme
      // handling, not a valid media type for file associations. It should be
      // ignored during shared MIME-info file registration.
      accept_entry.mime_type = "x-scheme-handler/mailto";
      accept_entry.file_extensions.insert(".eml");
      file_handler.accept.push_back(accept_entry);
    }
    {
      apps::FileHandler::AcceptEntry accept_entry;
      // Bare "x-scheme-handler" without trailing slash must also be ignored.
      accept_entry.mime_type = "x-scheme-handler";
      accept_entry.file_extensions.insert(".bad");
      file_handler.accept.push_back(accept_entry);
    }
    {
      apps::FileHandler::AcceptEntry accept_entry;
      // Uppercase pseudo-types must also be ignored case-insensitively.
      accept_entry.mime_type = "X-Scheme-Handler/custom";
      accept_entry.file_extensions.insert(".cust");
      file_handler.accept.push_back(accept_entry);
    }
    {
      apps::FileHandler::AcceptEntry accept_entry;
      // Uppercase bare "X-Scheme-Handler" must also be ignored.
      accept_entry.mime_type = "X-Scheme-Handler";
      accept_entry.file_extensions.insert(".bad2");
      file_handler.accept.push_back(accept_entry);
    }
    {
      apps::FileHandler::AcceptEntry accept_entry;
      // FreeDesktop pseudo-MIME types ("x-content/*", "x-directory/*",
      // "x-special/*") and other "x-*" or non-IANA top-level MIME types must
      // also be ignored.
      accept_entry.mime_type = "x-content/image-dcf";
      accept_entry.file_extensions.insert(".dcf");
      file_handler.accept.push_back(accept_entry);
    }
    {
      apps::FileHandler::AcceptEntry accept_entry;
      accept_entry.mime_type = "x-directory/normal";
      accept_entry.file_extensions.insert(".dir");
      file_handler.accept.push_back(accept_entry);
    }
    {
      apps::FileHandler::AcceptEntry accept_entry;
      accept_entry.mime_type = "X-Directory/normal";
      accept_entry.file_extensions.insert(".dir2");
      file_handler.accept.push_back(accept_entry);
    }
    {
      apps::FileHandler::AcceptEntry accept_entry;
      accept_entry.mime_type = "x-special/socket";
      accept_entry.file_extensions.insert(".sock");
      file_handler.accept.push_back(accept_entry);
    }
    {
      apps::FileHandler::AcceptEntry accept_entry;
      accept_entry.mime_type = "x-custom/foo";
      accept_entry.file_extensions.insert(".custom");
      file_handler.accept.push_back(accept_entry);
    }
    {
      apps::FileHandler::AcceptEntry accept_entry;
      accept_entry.mime_type = "inode/directory";
      accept_entry.file_extensions.insert(".inode");
      file_handler.accept.push_back(accept_entry);
    }
    {
      apps::FileHandler::AcceptEntry accept_entry;
      accept_entry.mime_type = "text/plain";
      accept_entry.file_extensions.insert(".txt");
      file_handler.accept.push_back(accept_entry);
    }
    file_handlers.push_back(file_handler);
  }

  const std::string file_contents =
      GetMimeTypesRegistrationFileContents(file_handlers);
  const std::string expected_file_contents =
      "<?xml version=\"1.0\"?>\n"
      "<mime-info "
      "xmlns=\"http://www.freedesktop.org/standards/shared-mime-info\">\n"
      " <mime-type type=\"text/plain\">\n"
      "  <glob pattern=\"*.txt\"/>\n"
      " </mime-type>\n"
      "</mime-info>\n";

  EXPECT_EQ(file_contents, expected_file_contents);
}

// The WM class name may be either capitalised or not, depending on the
// platform.
void CheckProgramClassClass(const std::string& class_name) {
  if (ui::OzonePlatform::GetPlatformNameForTest() == "x11") {
    EXPECT_EQ("Foo", class_name);
  } else {
    EXPECT_EQ("foo", class_name);
  }
}

TEST(ShellIntegrationTest, WmClass) {
  base::CommandLine command_line((base::FilePath()));
  EXPECT_EQ("foo", internal::GetProgramClassName(command_line, "foo.desktop"));
  CheckProgramClassClass(
      internal::GetProgramClassClass(command_line, "foo.desktop"));

  command_line.AppendSwitchASCII("class", "baR");
  EXPECT_EQ("foo", internal::GetProgramClassName(command_line, "foo.desktop"));
  EXPECT_EQ("baR", internal::GetProgramClassClass(command_line, "foo.desktop"));

  command_line = base::CommandLine(base::FilePath());
  command_line.AppendSwitchASCII("user-data-dir", "/tmp/baz");
  EXPECT_EQ("foo (/tmp/baz)",
            internal::GetProgramClassName(command_line, "foo.desktop"));
  CheckProgramClassClass(
      internal::GetProgramClassClass(command_line, "foo.desktop"));
}

TEST(ShellIntegrationTest, WmClassForDesktopId) {
  base::CommandLine command_line((base::FilePath()));
  EXPECT_EQ("chrome-abc-Default", internal::GetProgramClassClassForDesktopId(
                                      command_line, "chrome-abc-Default"));

  // An explicit --class takes precedence for all windows.
  command_line.AppendSwitchASCII("class", "baR");
  EXPECT_EQ("baR", internal::GetProgramClassClassForDesktopId(
                       command_line, "chrome-abc-Default"));
}

TEST(ShellIntegrationTest, GetDesktopEntryStringValueFromFromDesktopFile) {
  const char* const kDesktopFileContents =
      "[Desktop Entry]\n"
      "Version=1.0\n"
      "Terminal=false\n"
      "Type=Application\n"
      "Name=Lawful example\n"
      "Exec=/opt/google/chrome/google-chrome --app-id=TestAppId\n"
      "Icon=IconName\n"
      "StartupWMClass=example.app\n"
      "Actions=action1\n\n"
      "[Desktop Action action1]\n"
      "Name=Action 1\n"
      "Exec=/opt/google/chrome/google-chrome --app-id=TestAppId --Test"
      "Action1=Value";

  // Verify basic strings return the right value.
  EXPECT_EQ("Lawful example",
            shell_integration_linux::internal::
                GetDesktopEntryStringValueFromFromDesktopFileForTest(
                    "Name", kDesktopFileContents));
  EXPECT_EQ("example.app",
            shell_integration_linux::internal::
                GetDesktopEntryStringValueFromFromDesktopFileForTest(
                    "StartupWMClass", kDesktopFileContents));
  // Verify that booleans are returned correctly.
  EXPECT_EQ("false", shell_integration_linux::internal::
                         GetDesktopEntryStringValueFromFromDesktopFileForTest(
                             "Terminal", kDesktopFileContents));
  // Verify that numbers are returned correctly.
  EXPECT_EQ("1.0", shell_integration_linux::internal::
                       GetDesktopEntryStringValueFromFromDesktopFileForTest(
                           "Version", kDesktopFileContents));
  // Verify that a non-existent key returns an empty string.
  EXPECT_EQ("", shell_integration_linux::internal::
                    GetDesktopEntryStringValueFromFromDesktopFileForTest(
                        "DoesNotExistKey", kDesktopFileContents));
  // Verify that a non-existent key in [Desktop Entry] section returns an empty
  // string.
  EXPECT_EQ("", shell_integration_linux::internal::
                    GetDesktopEntryStringValueFromFromDesktopFileForTest(
                        "Action1", kDesktopFileContents));
}

TEST(ShellIntegrationTest, GetXdgAppIdForWebApp) {
  base::ScopedEnvironmentVariableOverride scoped_override(
      "CHROME_WEB_APP_DESKTOP_ID_PREFIX");

  EXPECT_EQ("chrome-extensionid-Profile_1",
            GetXdgAppIdForWebApp("_crx_extensionid",
                                 base::FilePath("/tmp/Profile 1")));
}

TEST(ShellIntegrationTest, GetXdgAppIdForWebAppWithDesktopIdPrefix) {
  base::ScopedEnvironmentVariableOverride scoped_override(
      "CHROME_WEB_APP_DESKTOP_ID_PREFIX", "org.example.Browser.");

  EXPECT_EQ("org.example.Browser.chrome-extensionid-Profile_1",
            GetXdgAppIdForWebApp("_crx_extensionid",
                                 base::FilePath("/tmp/Profile 1")));
}

TEST(ShellIntegrationTest, UrlShortcutKeepsLegacyStartupWMClass) {
  const std::string contents = GetDesktopFileContents(
      base::FilePath("/opt/google/chrome/google-chrome"), "example.com_",
      GURL("https://example.com"), "", u"Example", "",
      base::FilePath("/tmp/Profile 1"), "", "", false, "", {});
  EXPECT_EQ("example.com",
            internal::GetDesktopEntryStringValueFromFromDesktopFileForTest(
                "StartupWMClass", contents));
}

TEST(ShellIntegrationTest, WebAppDesktopFileMatchesWindowAppId) {
  const base::FilePath profile_path("/tmp/Profile 1");
  const std::string app_name = "_crx_extensionid";
  const base::FilePath chrome_exe_path("/opt/google/chrome/google-chrome");

  for (const char* prefix : {"", "org.example.Browser."}) {
    base::ScopedEnvironmentVariableOverride scoped_override(
        "CHROME_WEB_APP_DESKTOP_ID_PREFIX", prefix);
    const std::string contents = GetDesktopFileContents(
        chrome_exe_path, app_name, GURL("https://example.com"), "extensionid",
        u"Example App", "chrome-extensionid-Profile_1", profile_path,
        "Network;", "", false, "", {});
    EXPECT_EQ(GetXdgAppIdForWebApp(app_name, profile_path),
              internal::GetDesktopEntryStringValueFromFromDesktopFileForTest(
                  "StartupWMClass", contents));
  }
}

TEST(ShellIntegrationTest, GetPerProfileDesktopId) {
  const base::FilePath kUserDataDir("/home/user/.config/google-chrome");

  // The default profile keeps the browser's main identity.
  EXPECT_EQ("", internal::GetPerProfileDesktopId(
                    kUserDataDir.Append(chrome::kInitialProfile), kUserDataDir,
                    "google-chrome.desktop"));

  // Other profiles get a per-profile ID based on the desktop base name and
  // the profile directory, with spaces replaced.
  EXPECT_EQ(
      "google-chrome-Profile_1",
      internal::GetPerProfileDesktopId(kUserDataDir.Append("Profile 1"),
                                       kUserDataDir, "google-chrome.desktop"));
  EXPECT_EQ("google-chrome-beta-Profile_2",
            internal::GetPerProfileDesktopId(kUserDataDir.Append("Profile 2"),
                                             kUserDataDir,
                                             "google-chrome-beta.desktop"));
  EXPECT_EQ("com.google.Chrome-Profile_1",
            internal::GetPerProfileDesktopId(kUserDataDir.Append("Profile 1"),
                                             kUserDataDir,
                                             "com.google.Chrome.desktop"));

  // Profiles outside of the default user data directory, e.g. when
  // --user-data-dir is used, keep the browser's main identity.
  EXPECT_EQ("", internal::GetPerProfileDesktopId(
                    base::FilePath("/tmp/udd/Profile 1"), kUserDataDir,
                    "google-chrome.desktop"));
  EXPECT_EQ("", internal::GetPerProfileDesktopId(base::FilePath(), kUserDataDir,
                                                 "google-chrome.desktop"));

  // Characters that aren't valid in D-Bus names are replaced, including each
  // byte of non-ASCII UTF-8 characters.
  EXPECT_EQ("google-chrome-Pr__file_1-x_y",
            internal::GetPerProfileDesktopId(
                kUserDataDir.Append("Pr\u00f6file 1-x.y"), kUserDataDir,
                "google-chrome.desktop"));
}

TEST(ShellIntegrationTest, InstalledPerProfileDesktopId) {
  content::BrowserTaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list(features::kLinuxPerProfileAppId);
  base::ScopedTempDir data_home;
  ASSERT_TRUE(data_home.CreateUniqueTempDir());
  base::ScopedEnvironmentVariableOverride data_home_override(
      "XDG_DATA_HOME", data_home.GetPath().value());
  base::ScopedEnvironmentVariableOverride data_dirs_override(
      "XDG_DATA_DIRS", data_home.GetPath().Append("nonexistent").value());

  base::FilePath user_data_dir;
  ASSERT_TRUE(chrome::GetDefaultUserDataDirectory(&user_data_dir));
  const base::FilePath default_profile =
      user_data_dir.Append(chrome::kInitialProfile);
  const base::FilePath profile_1 = user_data_dir.Append("Profile 1");
  const base::FilePath profile_2 = user_data_dir.Append("Profile 2");
  const std::string profile_1_id = GetPerProfileDesktopId(profile_1);
  ASSERT_FALSE(profile_1_id.empty());

  // Only Profile 1 has a desktop entry.
  const base::FilePath applications =
      data_home.GetPath().Append("applications");
  ASSERT_TRUE(base::CreateDirectory(applications));
  ASSERT_TRUE(base::WriteFile(applications.Append(profile_1_id + ".desktop"),
                              "[Desktop Entry]\n"));

  DetectInstalledPerProfileDesktopEntries(
      {default_profile, profile_1, profile_2});
  EXPECT_EQ("", GetInstalledPerProfileDesktopId(default_profile));
  EXPECT_EQ(profile_1_id, GetInstalledPerProfileDesktopId(profile_1));
  EXPECT_EQ("", GetInstalledPerProfileDesktopId(profile_2));

  // Desktop entries can also be registered and unregistered directly.
  SetPerProfileDesktopEntryInstalled(profile_2, true);
  EXPECT_EQ(GetPerProfileDesktopId(profile_2),
            GetInstalledPerProfileDesktopId(profile_2));
  SetPerProfileDesktopEntryInstalled(profile_1, false);
  EXPECT_EQ("", GetInstalledPerProfileDesktopId(profile_1));

  // Removing the file is noticed on the next detection.
  SetPerProfileDesktopEntryInstalled(profile_1, true);
  ASSERT_TRUE(base::DeleteFile(applications.Append(profile_1_id + ".desktop")));
  DetectInstalledPerProfileDesktopEntries({profile_1});
  EXPECT_EQ("", GetInstalledPerProfileDesktopId(profile_1));

  SetPerProfileDesktopEntryInstalled(profile_2, false);
}

TEST(ShellIntegrationTest, InstalledPerProfileDesktopIdFeatureDisabled) {
  content::BrowserTaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kLinuxPerProfileAppId);

  base::FilePath user_data_dir;
  ASSERT_TRUE(chrome::GetDefaultUserDataDirectory(&user_data_dir));
  const base::FilePath profile_1 = user_data_dir.Append("Profile 1");

  SetPerProfileDesktopEntryInstalled(profile_1, true);
  EXPECT_EQ("", GetInstalledPerProfileDesktopId(profile_1));
  SetPerProfileDesktopEntryInstalled(profile_1, false);
}

TEST(ShellIntegrationTest, PerProfileDesktopEntryChangedCallback) {
  content::BrowserTaskEnvironment task_environment;
  const base::FilePath profile_path("/tmp/udd/Profile 1");
  std::vector<base::FilePath> notified;
  base::CallbackListSubscription subscription =
      RegisterPerProfileDesktopEntryChangedCallback(base::BindRepeating(
          [](std::vector<base::FilePath>* notified,
             const base::FilePath& path) { notified->push_back(path); },
          &notified));

  // Only actual changes are notified.
  SetPerProfileDesktopEntryInstalled(profile_path, true);
  EXPECT_THAT(notified, ElementsAre(profile_path));
  SetPerProfileDesktopEntryInstalled(profile_path, true);
  EXPECT_THAT(notified, ElementsAre(profile_path));
  SetPerProfileDesktopEntryInstalled(profile_path, false);
  EXPECT_THAT(notified, ElementsAre(profile_path, profile_path));
  SetPerProfileDesktopEntryInstalled(profile_path, false);
  EXPECT_THAT(notified, ElementsAre(profile_path, profile_path));
}

TEST(ShellIntegrationLinuxTest,
     GetDesktopFileContentsForUrlShortcutEscapesPercent) {
  std::string title = "A\" --gpu-launcher=\"xcalc\" \"B";
  GURL url("https://evil.example/?q=%c");
  base::FilePath icon_path("/tmp/icon.png");
  base::FilePath profile_path("/tmp/profile");

  std::string contents =
      GetDesktopFileContentsForUrlShortcut(title, url, icon_path, profile_path);

  // The URL in Exec should have % escaped as %%.
  EXPECT_TRUE(contents.find("Exec=") != std::string::npos);
  EXPECT_TRUE(contents.find("https://evil.example/?q=%%c") != std::string::npos)
      << "Contents: " << contents;
}

TEST(ShellIntegrationLinuxTest, GetDesktopFileContentsEscapesPercent) {
  const base::FilePath kChromeExePath("/opt/google/chrome/google-chrome");
  GURL url("https://evil.example/?q=%c");
  std::u16string title = u"Evil App";
  std::string icon_name = "icon";

  std::string contents = GetDesktopFileContents(
      kChromeExePath, "evil-app", url, std::string(), title, icon_name,
      base::FilePath(), "", "", false, "", {});

  EXPECT_TRUE(contents.find("Exec=") != std::string::npos);
  EXPECT_TRUE(contents.find("https://evil.example/?q=%%c") != std::string::npos)
      << "Contents: " << contents;
}

TEST(ShellIntegrationLinuxTest, GetDesktopFileContentsNeutralizesMimeType) {
  base::ScopedEnvironmentVariableOverride scoped_override(
      "CHROME_WEB_APP_DESKTOP_ID_PREFIX");
  const base::FilePath kChromeExePath("/opt/google/chrome/google-chrome");
  std::set<web_app::DesktopActionInfo> action_info = {
      web_app::DesktopActionInfo("action1", "Name MimeType=text/html;",
                                 GURL("https://example.com/a")),
      web_app::DesktopActionInfo(
          "action2", "Action 2",
          GURL("https://example.com/MimeType=a/b?MimeType=x-scheme-handler/"
               "https;inode/directory")),
  };

  std::string contents = GetDesktopFileContents(
      kChromeExePath, web_app::GenerateApplicationNameFromAppId("TestAppId"),
      GURL("https://example.com"), "TestAppId", u"App MimeType=text/plain;",
      "IconName", base::FilePath("Default"), "", "image/png", false, "",
      action_info);

  ExpectMimeTypeOnlyAsKey(contents);
  EXPECT_THAT(contents, testing::HasSubstr("\nMimeType=image/png;"));
  EXPECT_THAT(contents,
              testing::HasSubstr("\nName=App MimeType\u200B=text/plain;\n"));
  EXPECT_THAT(contents,
              testing::HasSubstr("\nName=Name MimeType\u200B=text/html;\n"));
  // The launch URL is percent-encoded, which keeps it equivalent.
  EXPECT_THAT(contents,
              testing::HasSubstr("--app-launch-url-for-shortcuts-menu-item="
                                 "https://example.com/%%4DimeType=a/"
                                 "b?%%4DimeType=x-scheme-handler/"
                                 "https;inode/directory\"\n"));
}

TEST(ShellIntegrationLinuxTest, GetDesktopFileContentsKeepsValuesVerbatim) {
  base::ScopedEnvironmentVariableOverride scoped_override(
      "CHROME_WEB_APP_DESKTOP_ID_PREFIX");
  const base::FilePath kChromeExePath("/opt/google/chrome/google-chrome");
  std::set<web_app::DesktopActionInfo> action_info = {
      web_app::DesktopActionInfo("action1", "Action @@URI_SCHEME@@",
                                 GURL("https://example.com/a")),
  };

  std::string contents = GetDesktopFileContents(
      kChromeExePath, web_app::GenerateApplicationNameFromAppId("TestAppId"),
      GURL("https://example.com"), "TestAppId", u"App @@URI_SCHEME@@",
      "IconName", base::FilePath("Default"), "", "image/png", false, "",
      action_info);

  EXPECT_THAT(contents, testing::HasSubstr("\nName=App @@URI_SCHEME@@\n"));
  EXPECT_THAT(contents, testing::HasSubstr("\nName=Action @@URI_SCHEME@@\n"));
}

TEST(ShellIntegrationLinuxTest,
     GetDesktopFileContentsForUrlShortcutNeutralizesMimeType) {
  std::string contents = GetDesktopFileContentsForUrlShortcut(
      "Title MimeType=text/html;",
      GURL("https://evil.example/?MimeType=x-scheme-handler/https;"),
      base::FilePath("/tmp/icon.png"), base::FilePath("/tmp/profile"));

  ExpectMimeTypeOnlyAsKey(contents);
  EXPECT_THAT(contents,
              testing::HasSubstr("\nName=Title MimeType\u200B=text/html;\n"));
  EXPECT_THAT(contents,
              testing::HasSubstr(
                  "https://evil.example/?%%4DimeType=x-scheme-handler/https;"));
}

}  // namespace shell_integration_linux

namespace shell_integration {

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST(ShellIntegrationLinuxTest, GetDirectLaunchUrlScheme) {
  // Test each channel on Linux.
  {
    chrome::ScopedChannelOverride channel_override(
        chrome::ScopedChannelOverride::Channel::kStable);
    EXPECT_EQ("google-chrome", GetDirectLaunchUrlScheme());
  }
  {
    chrome::ScopedChannelOverride channel_override(
        chrome::ScopedChannelOverride::Channel::kBeta);
    EXPECT_EQ("", GetDirectLaunchUrlScheme());
  }
  {
    chrome::ScopedChannelOverride channel_override(
        chrome::ScopedChannelOverride::Channel::kDev);
    EXPECT_EQ("", GetDirectLaunchUrlScheme());
  }
  {
    chrome::ScopedChannelOverride channel_override(
        chrome::ScopedChannelOverride::Channel::kCanary);
    EXPECT_EQ("", GetDirectLaunchUrlScheme());
  }
}
#else   // !BUILDFLAG(GOOGLE_CHROME_BRANDING)
TEST(ShellIntegrationLinuxTest, GetDirectLaunchUrlSchemeUnbranded) {
  EXPECT_EQ("chromium", GetDirectLaunchUrlScheme());
}
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

TEST(ShellIntegrationLinuxTest, DefaultWebClientIgnoresBrowserEnvVar) {
  base::nix::ScopedAppSandboxOverrideForTesting no_sandbox(
      base::nix::AppSandbox::kNone);
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const base::FilePath applications_dir =
      temp_dir.GetPath().Append("applications");
  ASSERT_TRUE(base::CreateDirectory(applications_dir));
  ASSERT_TRUE(base::WriteFile(applications_dir.Append("firefox.desktop"),
                              "[Desktop Entry]\nName=Firefox\n"));

  // Fake xdg-settings that fails like xdg-utils's generic backend whenever
  // BROWSER is present in its environment.
  const base::FilePath xdg_settings = temp_dir.GetPath().Append("xdg-settings");
  ASSERT_TRUE(base::WriteFile(xdg_settings, R"sh(#!/bin/sh
if [ -n "${BROWSER+x}" ]; then
  exit 4
fi
case "$1" in
  set) exit 0 ;;
  check) echo yes ;;
  get) echo firefox.desktop ;;
  *) exit 1 ;;
esac
)sh"));
  ASSERT_TRUE(base::SetPosixFilePermissions(xdg_settings, 0700));

  std::unique_ptr<base::Environment> env = base::Environment::Create();
  base::ScopedEnvironmentVariableOverride path_override(
      "PATH", base::StrCat({temp_dir.GetPath().value(), ":",
                            env->GetVar("PATH").value_or("")}));
  base::ScopedEnvironmentVariableOverride data_home_override(
      "XDG_DATA_HOME", temp_dir.GetPath().value());
  base::ScopedEnvironmentVariableOverride data_dirs_override(
      "XDG_DATA_DIRS", temp_dir.GetPath().Append("nonexistent").value());
  base::ScopedEnvironmentVariableOverride browser_override("BROWSER",
                                                           "firefox");

  EXPECT_TRUE(SetAsDefaultBrowser());
  EXPECT_TRUE(SetAsDefaultClientForScheme("https"));
  EXPECT_EQ(IS_DEFAULT, GetDefaultBrowser());
  EXPECT_EQ(IS_DEFAULT, IsDefaultClientForScheme("https"));
  EXPECT_TRUE(IsFirefoxDefaultBrowser());
  EXPECT_EQ(u"Firefox",
            GetApplicationNameForScheme(GURL("https://example.com")));
  EXPECT_EQ("firefox", env->GetVar("BROWSER"));
}

TEST(ShellIntegrationLinuxTest, GetApplicationNameForScheme) {
  base::nix::ScopedAppSandboxOverrideForTesting no_sandbox(
      base::nix::AppSandbox::kNone);
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  const base::FilePath data_home = temp_dir.GetPath().Append("data");
  const base::FilePath applications_dir = data_home.Append("applications");
  const base::FilePath bin_dir = temp_dir.GetPath().Append("bin");
  ASSERT_TRUE(base::CreateDirectory(applications_dir));
  ASSERT_TRUE(base::CreateDirectory(bin_dir));

  ASSERT_TRUE(base::WriteFile(applications_dir.Append("pan.desktop"),
                              "[Desktop Entry]\nName=Pan\n"));

  const base::FilePath xdg_settings = bin_dir.Append("xdg-settings");
  constexpr std::string_view kFakeXdgSettings = R"sh(#!/bin/sh
if [ -n "$FAKE_XDG_SETTINGS_EXIT" ]; then
  exit "$FAKE_XDG_SETTINGS_EXIT"
fi
if [ "$1" = "get" ] && [ "$2" = "default-url-scheme-handler" ]; then
  [ -f "$XDG_DATA_HOME/handler-$3" ] && cat "$XDG_DATA_HOME/handler-$3"
  exit 0
fi
exit 1
)sh";
  ASSERT_TRUE(base::WriteFile(xdg_settings, kFakeXdgSettings));
  ASSERT_TRUE(base::SetPosixFilePermissions(xdg_settings, 0700));

  const base::FilePath xdg_mime = bin_dir.Append("xdg-mime");
  constexpr std::string_view kFakeXdgMime = R"sh(#!/bin/sh
if [ -n "$FAKE_XDG_MIME_EXIT" ]; then
  exit "$FAKE_XDG_MIME_EXIT"
fi
if [ "$1" = "query" ] && [ "$2" = "default" ]; then
  scheme="${3#x-scheme-handler/}"
  [ -f "$XDG_DATA_HOME/mime-handler-$scheme" ] && \
      cat "$XDG_DATA_HOME/mime-handler-$scheme"
  exit 0
fi
exit 1
)sh";
  ASSERT_TRUE(base::WriteFile(xdg_mime, kFakeXdgMime));
  ASSERT_TRUE(base::SetPosixFilePermissions(xdg_mime, 0700));

  std::unique_ptr<base::Environment> env = base::Environment::Create();
  const std::string orig_path = env->GetVar("PATH").value_or("");
  base::ScopedEnvironmentVariableOverride path_override(
      "PATH", base::StrCat({bin_dir.value(), ":", orig_path}));
  base::ScopedEnvironmentVariableOverride data_home_override("XDG_DATA_HOME",
                                                             data_home.value());
  base::ScopedEnvironmentVariableOverride data_dirs_override(
      "XDG_DATA_DIRS", temp_dir.GetPath().Append("nonexistent").value());

  const GURL news_url("news:///comp.risks");

  // Unregistered scheme returns empty so ExternalProtocolHandler does not
  // prompt for or launch xdg-open.
  EXPECT_EQ(u"", GetApplicationNameForScheme(news_url));
  EXPECT_EQ(u"", GetApplicationNameForScheme(GURL()));

  // Unless the kill switch is off.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kXdgRequireSchemeHandler);
    EXPECT_EQ(u"xdg-open", GetApplicationNameForScheme(news_url));
  }

  // Sandboxed installs delegate to the OpenURI portal and cannot inspect host
  // registrations, so keep the xdg-open fallback.
  {
    base::nix::ScopedAppSandboxOverrideForTesting flatpak(
        base::nix::AppSandbox::kFlatpak);
    EXPECT_EQ(u"xdg-open", GetApplicationNameForScheme(news_url));
  }

  // Registered schemes return the desktop entry's Name, or xdg-open when the
  // entry is missing or has no Name.
  ASSERT_TRUE(base::WriteFile(applications_dir.Append("nameless.desktop"),
                              "[Desktop Entry]\nExec=nameless %u\n"));
  constexpr struct {
    const char* handler_output;
    const char16_t* expected;
  } kCases[] = {
      {"pan.desktop\n", u"Pan"},
      {"/usr/share/applications/pan.desktop\n", u"Pan"},
      {"warning: something\npan.desktop\n", u"Pan"},
      {"../pan.desktop\n", u""},
      {"missing.desktop\n", u"xdg-open"},
      {"nameless.desktop\n", u"xdg-open"},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.handler_output);
    ASSERT_TRUE(base::WriteFile(data_home.Append("handler-news"),
                                test_case.handler_output));
    EXPECT_EQ(test_case.expected, GetApplicationNameForScheme(news_url));
  }
  ASSERT_TRUE(base::DeleteFile(data_home.Append("handler-news")));

  // When xdg-settings does not implement default-url-scheme-handler (e.g. exit
  // code 3 on XFCE), fall back to xdg-mime.
  {
    base::ScopedEnvironmentVariableOverride settings_fail(
        "FAKE_XDG_SETTINGS_EXIT", "3");
    EXPECT_EQ(u"", GetApplicationNameForScheme(news_url));

    ASSERT_TRUE(base::WriteFile(data_home.Append("mime-handler-news"),
                                "pan.desktop\n"));
    EXPECT_EQ(u"Pan", GetApplicationNameForScheme(news_url));
    ASSERT_TRUE(base::DeleteFile(data_home.Append("mime-handler-news")));

    // If neither tool can query the desktop (exit code 3), fall back to
    // xdg-open rather than breaking external protocol launches.
    base::ScopedEnvironmentVariableOverride mime_fail("FAKE_XDG_MIME_EXIT",
                                                      "3");
    EXPECT_EQ(u"xdg-open", GetApplicationNameForScheme(news_url));
  }

  // Same when neither tool is installed.
  base::ScopedEnvironmentVariableOverride empty_path(
      "PATH", temp_dir.GetPath().Append("nonexistent").value());
  EXPECT_EQ(u"xdg-open", GetApplicationNameForScheme(news_url));
}

}  // namespace shell_integration
