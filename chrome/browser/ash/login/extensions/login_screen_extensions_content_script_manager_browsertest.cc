// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/extensions/login_screen_extensions_content_script_manager.h"

#include <string>
#include <string_view>
#include <vector>

#include "ash/constants/ash_switches.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/browser/ash/extensions/authentication_screen_extensions_external_loader.h"
#include "chrome/browser/ash/login/lock/screen_locker_tester.h"
#include "chrome/browser/ash/login/test/device_state_mixin.h"
#include "chrome/browser/ash/login/test/login_manager_mixin.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/policy/extension_force_install_mixin.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "content/public/test/browser_test.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/common/switches.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {
namespace {

// Extensions with a correct content script.
constexpr char kGoodExtensionId[] = "jpbinmmnncmfffhfpeonjmcgnapcholg";
constexpr char kGoodExtensionPath[] =
    "extensions/signin_screen_content_script_extension/good_extension/"
    "extension/";
constexpr char kGoodExtensionPemPath[] =
    "extensions/signin_screen_content_script_extension/good_extension/"
    "extension.pem";

// Extensions with an incorrect content script.
constexpr char kBadExtensionId[] = "edehlkcoilmenhomhdakcpolbbimkhlg";
constexpr char kBadExtensionPath[] =
    "extensions/signin_screen_content_script_extension/bad_extension/"
    "extension/";
constexpr char kBadExtensionPemPath[] =
    "extensions/signin_screen_content_script_extension/bad_extension/"
    "extension.pem";

// Returns the profile into which login-screen extensions are force-installed.
Profile* GetOriginalSigninProfile() {
  return Profile::FromBrowserContext(
             ash::BrowserContextHelper::Get()->GetSigninBrowserContext())
      ->GetOriginalProfile();
}

// Returns the profile into which lock-screen extensions are force-installed.
Profile* GetOriginalLockScreenProfile() {
  return Profile::FromBrowserContext(
             ash::BrowserContextHelper::Get()->GetLockScreenBrowserContext())
      ->GetOriginalProfile();
}

// Writes a minimal MV3 login-screen extension with the given content script
// `match_patterns` into `temp_dir`.
void WriteExtensionWithContentScriptMatches(
    base::ScopedTempDir* temp_dir,
    const std::vector<std::string_view>& match_patterns) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  ASSERT_TRUE(temp_dir->CreateUniqueTempDir());

  base::ListValue matches;
  for (std::string_view pattern : match_patterns) {
    matches.Append(pattern);
  }

  base::ListValue js;
  js.Append("background.js");

  base::DictValue content_script;
  content_script.Set("matches", std::move(matches));
  content_script.Set("js", std::move(js));

  base::ListValue content_scripts;
  content_scripts.Append(std::move(content_script));

  base::DictValue background;
  background.Set("service_worker", "background.js");

  base::DictValue manifest;
  manifest.Set("name", "Test Login Screen Content Script Extension");
  manifest.Set("version", "0.2");
  manifest.Set("manifest_version", 3);
  manifest.Set("background", std::move(background));
  manifest.Set("content_scripts", std::move(content_scripts));

  std::string manifest_json;
  ASSERT_TRUE(base::JSONWriter::Write(manifest, &manifest_json));
  ASSERT_TRUE(base::WriteFile(temp_dir->GetPath().AppendASCII("manifest.json"),
                              manifest_json));
  ASSERT_TRUE(
      base::WriteFile(temp_dir->GetPath().AppendASCII("background.js"), ""));
}

}  // namespace

// Tests that the LoginScreenExtensionsContentScriptManager allows the use of
// login screen extensions with content scripts if they match the allowlisted
// URL pattern. The test cases are split in two classes because we can only set
// one extension ID in the command line flag kAllowlistedExtensionID.
class LoginScreenExtensionsGoodContentScriptTest
    : public MixinBasedInProcessBrowserTest {
 protected:
  LoginScreenExtensionsGoodContentScriptTest() {
    set_exit_when_last_browser_closes(false);
  }

  void TearDownOnMainThread() override {
    chromeos::AuthenticationScreenExtensionsExternalLoader::
        SetTestBadgeAuthExtensionIdForTesting(nullptr);
    MixinBasedInProcessBrowserTest::TearDownOnMainThread();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Skip showing post-login screens, as advancing through them isn't faked in
    // the test.
    command_line->AppendSwitch(switches::kOobeSkipPostLogin);
    command_line->AppendSwitchASCII(
        extensions::switches::kAllowlistedExtensionID, kGoodExtensionId);

    MixinBasedInProcessBrowserTest::SetUpCommandLine(command_line);
  }

  void SetUpOnMainThread() override {
    MixinBasedInProcessBrowserTest::SetUpOnMainThread();
    extension_force_install_mixin_.InitWithDeviceStateMixin(
        GetOriginalSigninProfile(), &device_state_mixin_);
  }

  void LogIn() {
    login_manager_mixin_.LoginAsNewRegularUser();
    login_manager_mixin_.WaitForActiveSession();
  }

  void CreateLockScreenProfile() {
    base::test::TestFuture<Profile*> profile_future;
    g_browser_process->profile_manager()->CreateProfileAsync(
        ash::BrowserContextHelper::Get()->GetLockScreenBrowserContextPath(),
        profile_future.GetCallback());
    ASSERT_TRUE(profile_future.Get()) << "Lock profile wasn't created";
  }

  void LockSession() { ScreenLockerTester().Lock(); }

  ExtensionForceInstallMixin* extension_force_install_mixin() {
    return &extension_force_install_mixin_;
  }

  bool IsExtensionInstalled(const std::string& extension_id) const {
    return extension_force_install_mixin_.GetInstalledExtension(extension_id) !=
           nullptr;
  }

  bool IsExtensionEnabled(const std::string& extension_id) const {
    return extension_force_install_mixin_.GetEnabledExtension(extension_id) !=
           nullptr;
  }

  bool IsExtensionInstalledOnLockScreen(const std::string& extension_id) const {
    const auto* const registry =
        extensions::ExtensionRegistry::Get(GetOriginalLockScreenProfile());
    CHECK(registry);
    return registry->GetInstalledExtension(extension_id) != nullptr;
  }

  bool IsExtensionEnabledOnLockScreen(const std::string& extension_id) const {
    const auto* const registry =
        extensions::ExtensionRegistry::Get(GetOriginalLockScreenProfile());
    CHECK(registry);
    return registry->enabled_extensions().GetByID(extension_id) != nullptr;
  }

 private:
  DeviceStateMixin device_state_mixin_{
      &mixin_host_, DeviceStateMixin::State::OOBE_COMPLETED_CLOUD_ENROLLED};
  LoginManagerMixin login_manager_mixin_{&mixin_host_};
  ExtensionForceInstallMixin extension_force_install_mixin_{&mixin_host_};
};

// Tests that a force-installed extension with an allowed content script is
// enabled on the login/lock screen.
IN_PROC_BROWSER_TEST_F(LoginScreenExtensionsGoodContentScriptTest,
                       GoodExtensionEnabled) {
  extensions::TestExtensionRegistryObserver login_screen_observer(
      extensions::ExtensionRegistry::Get(GetOriginalSigninProfile()),
      kGoodExtensionId);
  EXPECT_TRUE(extension_force_install_mixin()->ForceInstallFromSourceDir(
      base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
          .AppendASCII(kGoodExtensionPath),
      base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
          .AppendASCII(kGoodExtensionPemPath),
      ExtensionForceInstallMixin::WaitMode::kLoad));
  login_screen_observer.WaitForExtensionReady();
  EXPECT_TRUE(IsExtensionInstalled(kGoodExtensionId));
  ASSERT_TRUE(IsExtensionEnabled(kGoodExtensionId));

  // The user logs in. The app extension disabled, although still installed.
  LogIn();
  EXPECT_TRUE(IsExtensionInstalled(kGoodExtensionId));
  EXPECT_FALSE(IsExtensionEnabled(kGoodExtensionId));

  // The user locks the session. The extension gets enabled.
  extensions::TestExtensionRegistryObserver lock_screen_observer(
      extensions::ExtensionRegistry::Get(GetOriginalSigninProfile()),
      kGoodExtensionId);
  LockSession();
  lock_screen_observer.WaitForExtensionReady();
  ASSERT_TRUE(IsExtensionEnabled(kGoodExtensionId));
}

// Tests that a force-installed extension with an allowed content script is
// enabled on the lock-screen profile.
IN_PROC_BROWSER_TEST_F(LoginScreenExtensionsGoodContentScriptTest,
                       GoodExtensionEnabledOnLockScreenProfile) {
  chromeos::AuthenticationScreenExtensionsExternalLoader::
      SetTestBadgeAuthExtensionIdForTesting(kGoodExtensionId);

  LogIn();
  CreateLockScreenProfile();

  extensions::TestExtensionRegistryObserver lock_screen_observer(
      extensions::ExtensionRegistry::Get(GetOriginalLockScreenProfile()),
      kGoodExtensionId);
  LockSession();

  // Force-install while locked: badge auth routes the extension to the
  // lock-screen profile instead of the sign-in profile, so wait via observer.
  EXPECT_TRUE(extension_force_install_mixin()->ForceInstallFromSourceDir(
      base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
          .AppendASCII(kGoodExtensionPath),
      base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
          .AppendASCII(kGoodExtensionPemPath),
      ExtensionForceInstallMixin::WaitMode::kNone));
  lock_screen_observer.WaitForExtensionReady();

  EXPECT_TRUE(IsExtensionInstalledOnLockScreen(kGoodExtensionId));
  EXPECT_TRUE(IsExtensionEnabledOnLockScreen(kGoodExtensionId));
}

// Tests that the LoginScreenExtensionsContentScriptManager disables a login
// screen extension with content scripts that do not match the allowlisted
// URL pattern.
class LoginScreenExtensionsBadContentScriptTest
    : public LoginScreenExtensionsGoodContentScriptTest {
 public:
  LoginScreenExtensionsBadContentScriptTest() {
    set_exit_when_last_browser_closes(false);
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    LoginScreenExtensionsGoodContentScriptTest::SetUpCommandLine(command_line);

    command_line->AppendSwitchASCII(
        extensions::switches::kAllowlistedExtensionID, kBadExtensionId);
  }

  void ExpectDisallowedMatchesDisabledOnSigninProfile(
      const std::vector<std::string_view>& match_patterns) {
    base::ScopedTempDir temp_dir;
    WriteExtensionWithContentScriptMatches(&temp_dir, match_patterns);

    extensions::TestExtensionRegistryObserver login_screen_observer(
        extensions::ExtensionRegistry::Get(GetOriginalSigninProfile()),
        kBadExtensionId);
    EXPECT_TRUE(extension_force_install_mixin()->ForceInstallFromSourceDir(
        temp_dir.GetPath(),
        base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
            .AppendASCII(kBadExtensionPemPath),
        ExtensionForceInstallMixin::WaitMode::kLoad));
    login_screen_observer.WaitForExtensionUnloaded();
    EXPECT_TRUE(IsExtensionInstalled(kBadExtensionId));
    EXPECT_FALSE(IsExtensionEnabled(kBadExtensionId));

    base::ScopedAllowBlockingForTesting allow_blocking;
    EXPECT_TRUE(temp_dir.Delete());
  }
};

// Tests that a force-installed extension with a disallowed content script is
// disabled on the login/lock screen.
IN_PROC_BROWSER_TEST_F(LoginScreenExtensionsBadContentScriptTest,
                       BadExtensionDisabled) {
  extensions::TestExtensionRegistryObserver login_screen_observer(
      extensions::ExtensionRegistry::Get(GetOriginalSigninProfile()),
      kBadExtensionId);
  EXPECT_TRUE(extension_force_install_mixin()->ForceInstallFromSourceDir(
      base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
          .AppendASCII(kBadExtensionPath),
      base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
          .AppendASCII(kBadExtensionPemPath),
      ExtensionForceInstallMixin::WaitMode::kLoad));
  login_screen_observer.WaitForExtensionUnloaded();
  EXPECT_TRUE(IsExtensionInstalled(kBadExtensionId));
  EXPECT_FALSE(IsExtensionEnabled(kBadExtensionId));

  // The user logs in. The extension is still disabled.
  LogIn();
  EXPECT_TRUE(IsExtensionInstalled(kBadExtensionId));
  EXPECT_FALSE(IsExtensionEnabled(kBadExtensionId));

  // The user locks the session. The extension is still disabled.
  extensions::TestExtensionRegistryObserver lock_screen_observer(
      extensions::ExtensionRegistry::Get(GetOriginalSigninProfile()),
      kBadExtensionId);
  LockSession();
  lock_screen_observer.WaitForExtensionUnloaded();
  EXPECT_TRUE(IsExtensionInstalled(kBadExtensionId));
  EXPECT_FALSE(IsExtensionEnabled(kBadExtensionId));
}

// Tests that a force-installed extension with a disallowed content script is
// disabled on the lock-screen profile.
IN_PROC_BROWSER_TEST_F(LoginScreenExtensionsBadContentScriptTest,
                       BadExtensionDisabledOnLockScreenProfile) {
  chromeos::AuthenticationScreenExtensionsExternalLoader::
      SetTestBadgeAuthExtensionIdForTesting(kBadExtensionId);

  LogIn();
  CreateLockScreenProfile();

  extensions::TestExtensionRegistryObserver lock_screen_observer(
      extensions::ExtensionRegistry::Get(GetOriginalLockScreenProfile()),
      kBadExtensionId);
  LockSession();

  EXPECT_TRUE(extension_force_install_mixin()->ForceInstallFromSourceDir(
      base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
          .AppendASCII(kBadExtensionPath),
      base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
          .AppendASCII(kBadExtensionPemPath),
      ExtensionForceInstallMixin::WaitMode::kNone));
  lock_screen_observer.WaitForExtensionUnloaded();

  EXPECT_TRUE(IsExtensionInstalledOnLockScreen(kBadExtensionId));
  EXPECT_FALSE(IsExtensionEnabledOnLockScreen(kBadExtensionId));
}

// Tests that `<all_urls>` is disabled instead of bypassing the allowlist.
IN_PROC_BROWSER_TEST_F(LoginScreenExtensionsBadContentScriptTest,
                       AllUrlsBypassDisabled) {
  ExpectDisallowedMatchesDisabledOnSigninProfile({"<all_urls>"});
}

// Tests that `https://*/*` is disabled instead of bypassing the allowlist.
IN_PROC_BROWSER_TEST_F(LoginScreenExtensionsBadContentScriptTest,
                       HttpsWildcardBypassDisabled) {
  ExpectDisallowedMatchesDisabledOnSigninProfile({"https://*/*"});
}

// Tests that `*://*.cloud.imprivata.com/*` (which matches plaintext HTTP) is
// disabled instead of bypassing the allowlist.
IN_PROC_BROWSER_TEST_F(LoginScreenExtensionsBadContentScriptTest,
                       WildcardSchemeBypassDisabled) {
  ExpectDisallowedMatchesDisabledOnSigninProfile(
      {"*://*.cloud.imprivata.com/*"});
}

// Tests that combining an allowed pattern with a disallowed pattern is disabled
// on both the sign-in and lock-screen profiles.
IN_PROC_BROWSER_TEST_F(LoginScreenExtensionsBadContentScriptTest,
                       MultiPatternBypassDisabled) {
  ExpectDisallowedMatchesDisabledOnSigninProfile(
      {"https://*.cloud.imprivata.com/*", "https://www.example.com/*"});
}

// Tests that a multi-pattern bypass is also disabled on the lock-screen
// profile.
IN_PROC_BROWSER_TEST_F(LoginScreenExtensionsBadContentScriptTest,
                       MultiPatternBypassDisabledOnLockScreenProfile) {
  chromeos::AuthenticationScreenExtensionsExternalLoader::
      SetTestBadgeAuthExtensionIdForTesting(kBadExtensionId);

  base::ScopedTempDir temp_dir;
  WriteExtensionWithContentScriptMatches(
      &temp_dir,
      {"https://*.cloud.imprivata.com/*", "https://www.example.com/*"});

  LogIn();
  CreateLockScreenProfile();

  extensions::TestExtensionRegistryObserver lock_screen_observer(
      extensions::ExtensionRegistry::Get(GetOriginalLockScreenProfile()),
      kBadExtensionId);
  LockSession();

  EXPECT_TRUE(extension_force_install_mixin()->ForceInstallFromSourceDir(
      temp_dir.GetPath(),
      base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
          .AppendASCII(kBadExtensionPemPath),
      ExtensionForceInstallMixin::WaitMode::kNone));
  lock_screen_observer.WaitForExtensionUnloaded();

  EXPECT_TRUE(IsExtensionInstalledOnLockScreen(kBadExtensionId));
  EXPECT_FALSE(IsExtensionEnabledOnLockScreen(kBadExtensionId));

  base::ScopedAllowBlockingForTesting allow_blocking;
  EXPECT_TRUE(temp_dir.Delete());
}

}  // namespace ash
