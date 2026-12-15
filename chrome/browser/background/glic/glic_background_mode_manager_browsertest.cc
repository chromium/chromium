// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/background/glic/glic_background_mode_manager.h"

#include <memory>
#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/status_icons/status_tray.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/pref_names.h"
#include "chrome/installer/util/auto_launch_util.h"
#include "chrome/test/base/platform_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/user_data_factory.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/wm/window_pin_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "chrome/browser/glic/common/local_hotkey_manager.h"
#include "chrome/browser/platform_util.h"
#include "chrome/common/chrome_switches.h"
#include "ui/aura/window.h"
#include "ui/base/accelerators/command.h"
#include "ui/views/widget/widget.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/startup/startup_launch_manager.h"
#endif

namespace {
#if BUILDFLAG(IS_WIN)
using auto_launch_util::StartupLaunchMode;

class TestStartupLaunchManager : public StartupLaunchManager {
 public:
  explicit TestStartupLaunchManager(BrowserProcess* browser_process)
      : StartupLaunchManager(browser_process) {
    // Release lock acquired during launch manager construction.
    CommitLaunchOnStartupState();
  }

  MOCK_METHOD1(UpdateLaunchOnStartup,
               void(std::optional<StartupLaunchMode> startup_mode));
};
#endif
}  // namespace

namespace glic {

class GlicBackgroundModeManagerBrowserTest : public GlicBrowserTest {
 public:
  void TearDownOnMainThread() override {
    GlicProfileManager::ForceProfileForLaunchForTesting(std::nullopt);
    g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                                 false);
    GlicBrowserTest::TearDownOnMainThread();
  }
};

IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerBrowserTest,
                       KeepAliveStateFollowsLauncherPref) {
  auto* keep_alive_registry = KeepAliveRegistry::GetInstance();
  auto* profile_manager = g_browser_process->profile_manager();
  Profile* profile = GetProfile();

  // Ensure global hotkey scope is disabled for this test so state is tied
  // directly to the launcher pref.
  g_browser_process->local_state()->SetBoolean(
      prefs::kGlicHotkeyGlobalScopeEnabled, false);
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               false);

  ASSERT_FALSE(
      keep_alive_registry->IsOriginRegistered(KeepAliveOrigin::GLIC_LAUNCHER));
  EXPECT_FALSE(profile_manager->HasKeepAliveForTesting(
      profile, ProfileKeepAliveOrigin::kGlicView));

  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);
  EXPECT_TRUE(
      keep_alive_registry->IsOriginRegistered(KeepAliveOrigin::GLIC_LAUNCHER));
  EXPECT_TRUE(profile_manager->HasKeepAliveForTesting(
      profile, ProfileKeepAliveOrigin::kGlicView));

  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               false);
  EXPECT_FALSE(
      keep_alive_registry->IsOriginRegistered(KeepAliveOrigin::GLIC_LAUNCHER));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !profile_manager->HasKeepAliveForTesting(
        profile, ProfileKeepAliveOrigin::kGlicView);
  }));
}

IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerBrowserTest,
                       DoesNotEnterBackgroundModeWhenTryingToQuit) {
  auto* keep_alive_registry = KeepAliveRegistry::GetInstance();
  auto* profile_manager = g_browser_process->profile_manager();
  auto* background_manager =
      g_browser_process->GetFeatures()->glic_background_mode_manager();
  ASSERT_TRUE(background_manager);
  Profile* profile = GetProfile();

  g_browser_process->local_state()->SetBoolean(
      prefs::kGlicHotkeyGlobalScopeEnabled, false);
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               false);
  ASSERT_FALSE(
      keep_alive_registry->IsOriginRegistered(KeepAliveOrigin::GLIC_LAUNCHER));
  ASSERT_FALSE(profile_manager->HasKeepAliveForTesting(
      profile, ProfileKeepAliveOrigin::kGlicView));

  // Simulate an asynchronous callback (such as OAuth authentication completing)
  // arriving after browser shutdown has started.
  browser_shutdown::SetTryingToQuit(true);
  base::ScopedClosureRunner reset_trying_to_quit(
      base::BindOnce([]() { browser_shutdown::SetTryingToQuit(false); }));

  g_browser_process->local_state()->SetBoolean(
      prefs::kGlicHotkeyGlobalScopeEnabled, true);
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);
  background_manager->EnterBackgroundMode(/*show_status_icon=*/true);

  EXPECT_FALSE(
      keep_alive_registry->IsOriginRegistered(KeepAliveOrigin::GLIC_LAUNCHER));
  EXPECT_FALSE(profile_manager->HasKeepAliveForTesting(
      profile, ProfileKeepAliveOrigin::kGlicView));
  EXPECT_EQ(background_manager->GetStatusIconForTesting(), nullptr);
  EXPECT_TRUE(background_manager->RegisteredHotkeyForTesting().empty());

  g_browser_process->local_state()->SetBoolean(
      prefs::kGlicHotkeyGlobalScopeEnabled, false);
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               false);
}

// ChromeOS does not support creating multiple profiles without user session
// setup.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerBrowserTest,
                       KeepAliveTransfersWhenLaunchProfileChanges) {
  auto* profile_manager = g_browser_process->profile_manager();
  Profile* profile0 = GetProfile();

  // Create a second profile.
  base::FilePath path1 = profile_manager->GenerateNextProfileDirectoryPath();
  Profile& profile1 =
      profiles::testing::CreateProfileSync(profile_manager, path1);

  g_browser_process->local_state()->SetBoolean(
      prefs::kGlicHotkeyGlobalScopeEnabled, false);

  // Force launch profile to profile0.
  GlicProfileManager::ForceProfileForLaunchForTesting(profile0);
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);

  EXPECT_TRUE(profile_manager->HasKeepAliveForTesting(
      profile0, ProfileKeepAliveOrigin::kGlicView));
  EXPECT_FALSE(profile_manager->HasKeepAliveForTesting(
      &profile1, ProfileKeepAliveOrigin::kGlicView));

  // Change launch profile to profile1 and re-enter background mode.
  GlicProfileManager::ForceProfileForLaunchForTesting(&profile1);
  auto* background_manager =
      g_browser_process->GetFeatures()->glic_background_mode_manager();
  ASSERT_TRUE(background_manager);
  background_manager->EnterBackgroundMode(/*show_status_icon=*/false);

  // Keepalive should have transferred to profile1.
  EXPECT_TRUE(profile_manager->HasKeepAliveForTesting(
      &profile1, ProfileKeepAliveOrigin::kGlicView));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !profile_manager->HasKeepAliveForTesting(
        profile0, ProfileKeepAliveOrigin::kGlicView);
  }));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Latches every profile to Gemini Enterprise, which doesn't support the OS
// launcher or the global hotkey.
class GlicBackgroundModeManagerGeminiEnterpriseBrowserTest
    : public GlicBackgroundModeManagerBrowserTest {
 private:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
};

IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerGeminiEnterpriseBrowserTest,
                       DoesNotEnterBackgroundMode) {
  auto* keep_alive_registry = KeepAliveRegistry::GetInstance();
  auto* profile_manager = g_browser_process->profile_manager();
  Profile* profile = GetProfile();
  ASSERT_TRUE(GlicEnabling::IsEnabledAndConsentForProfile(profile));

  // Neither the launcher pref nor the global hotkey scope enables the OS
  // launcher or the global hotkey.
  g_browser_process->local_state()->SetBoolean(
      prefs::kGlicHotkeyGlobalScopeEnabled, true);
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);

  EXPECT_FALSE(
      keep_alive_registry->IsOriginRegistered(KeepAliveOrigin::GLIC_LAUNCHER));
  EXPECT_FALSE(profile_manager->HasKeepAliveForTesting(
      profile, ProfileKeepAliveOrigin::kGlicView));
}

#if BUILDFLAG(IS_CHROMEOS)
class GlicBackgroundModeManagerLockedFullscreenBrowserTest
    : public GlicBackgroundModeManagerBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicBackgroundModeManagerBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kGlicDev);
  }

  void TearDownOnMainThread() override {
    g_browser_process->local_state()->SetBoolean(
        prefs::kGlicHotkeyGlobalScopeEnabled, false);
    g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                                 false);
    GlicBackgroundModeManagerBrowserTest::TearDownOnMainThread();
  }
};

IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerLockedFullscreenBrowserTest,
                       HandleHotkeyIgnoredWhenLockedFullscreen) {
  base::HistogramTester histogram_tester;

  g_browser_process->local_state()->SetBoolean(
      prefs::kGlicHotkeyGlobalScopeEnabled, true);
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);

  aura::Window* browser_window = GetBrowser()->GetWindow()->GetNativeWindow();
  views::Widget* browser_widget =
      views::Widget::GetWidgetForNativeWindow(browser_window);
  ASSERT_TRUE(browser_widget);

  ui::Accelerator default_hotkey = LocalHotkeyManager::GetDefaultAccelerator(
      LocalHotkeyManager::Command::kPanelToggle);

  // Enter trusted-pinned locked fullscreen (what lockWindowFullscreenPrivate /
  // Boca-OnTask do).
  ash::PinWindow(browser_window, /*trusted=*/true);
  ASSERT_TRUE(platform_util::IsBrowserLockedFullscreen(GetBrowser()));
  ASSERT_FALSE(coordinator().IsAnyPanelShowing());

  GlicBackgroundModeManager* const manager =
      g_browser_process->GetFeatures()->glic_background_mode_manager();
  ASSERT_TRUE(manager);

  // Trigger global hotkey while locked fullscreen.
  manager->HandleHotkey(default_hotkey);
  WaitForDuration(base::Milliseconds(300));

  EXPECT_FALSE(coordinator().IsAnyPanelShowing());
  EXPECT_TRUE(platform_util::IsBrowserLockedFullscreen(GetBrowser()));
  EXPECT_TRUE(browser_widget->IsActive());
  histogram_tester.ExpectTotalCount("Glic.Usage.Hotkey", 0);

  // Unpin the window for clean teardown.
  ash::UnpinWindow(browser_window);
  EXPECT_FALSE(platform_util::IsBrowserLockedFullscreen(GetBrowser()));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

class GlicBackgroundModeManagerLauncherBrowserTest : public GlicBrowserTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    GlicBrowserTest::SetUpInProcessBrowserTestFixture();
#if BUILDFLAG(IS_WIN)
    scoped_override_ =
        GlobalFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
            base::BindRepeating([](BrowserProcess& browser_process) {
              return std::make_unique<TestStartupLaunchManager>(
                  &browser_process);
            }));
#endif
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();
    // Keep OS-global hotkey registration disabled in parallel browser_tests.
    g_browser_process->local_state()->SetBoolean(
        prefs::kGlicHotkeyGlobalScopeEnabled, false);
  }

  void TearDownOnMainThread() override {
    // Disable glic so that the glic_background_mode_manager won't prevent the
    // browser process from closing which causes the test to hang.
    g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                                 false);
    g_browser_process->local_state()->SetBoolean(
        prefs::kGlicHotkeyGlobalScopeEnabled, false);
    GlicBrowserTest::TearDownOnMainThread();
  }

 private:
  ui::UserDataFactory::ScopedOverride scoped_override_;
};

// Checks that the status icon exists when the pref is enabled.
IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerLauncherBrowserTest,
                       StatusIcon) {
  ASSERT_FALSE(g_browser_process->status_tray()->HasStatusIconOfTypeForTesting(
      StatusTray::StatusIconType::GLIC_ICON));

  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);
  EXPECT_TRUE(g_browser_process->status_tray()->HasStatusIconOfTypeForTesting(
      StatusTray::StatusIconType::GLIC_ICON));

  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               false);
  EXPECT_FALSE(g_browser_process->status_tray()->HasStatusIconOfTypeForTesting(
      StatusTray::StatusIconType::GLIC_ICON));
}

#if BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerLauncherBrowserTest,
                       LaunchOnStartup) {
  auto* launch_manager = static_cast<TestStartupLaunchManager*>(
      StartupLaunchManager::From(g_browser_process));

  // Disable foreground launch explicitly so launch on startup follows
  // kGlicLauncherEnabled.
  g_browser_process->local_state()->SetBoolean(
      ::prefs::kForegroundLaunchOnLogin, false);

  EXPECT_CALL(*launch_manager,
              UpdateLaunchOnStartup({StartupLaunchMode::kBackground}))
      .Times(testing::Exactly(1));
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);
  testing::Mock::VerifyAndClearExpectations(launch_manager);
  EXPECT_CALL(*launch_manager, UpdateLaunchOnStartup({std::nullopt}))
      .Times(testing::Exactly(1));
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               false);
  testing::Mock::VerifyAndClearExpectations(launch_manager);
}
#endif

// In ChromeOS, we do not expect removing a user Profile during the user
// session.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(GlicBackgroundModeManagerLauncherBrowserTest,
                       DeleteEligibleProfile) {
  GlicBackgroundModeManager* const background_mode_manager =
      g_browser_process->GetFeatures()->glic_background_mode_manager();
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);
  EXPECT_TRUE(background_mode_manager->IsInBackgroundModeForTesting());

  // Create a second browser with a different profile that didn't complete Glic
  // fre yet.
  glic_test_environment().SetFreStatusForNewProfiles(std::nullopt);
  ProfileManager* const profile_manager = g_browser_process->profile_manager();
  Profile& second_profile = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  BrowserWindowInterface* const second_browser =
      PlatformBrowserTest::CreateBrowser(&second_profile);

  // Delete the first profile and the glic launcher should not be in the
  // background since there are no profiles that are eligible to use glic.
  ui_test_utils::BrowserDestroyedObserver observer(GetBrowser());
  profile_manager->GetDeleteProfileHelper().MaybeScheduleProfileForDeletion(
      GetProfile()->GetPath(), base::DoNothing(),
      ProfileMetrics::DELETE_PROFILE_USER_MANAGER);
  observer.Wait();
  EXPECT_FALSE(background_mode_manager->IsInBackgroundModeForTesting());
  EXPECT_TRUE(g_browser_process->local_state()->GetBoolean(
      prefs::kGlicLauncherEnabled));

  // The GlicBackgroundModeManager should go into background mode after
  // completing the fre in the second profile since the glic launcher local pref
  // has already been set to enabled.
  GlicKeyedService* const second_keyed_service =
      GlicKeyedServiceFactory::GetGlicKeyedService(
          second_browser->GetProfile());
  EXPECT_FALSE(second_keyed_service->enabling().HasConsented());
  ::glic::SetFRECompletion(second_browser->GetProfile(),
                           prefs::FreStatus::kCompleted);
  EXPECT_TRUE(second_keyed_service->enabling().HasConsented());
  EXPECT_TRUE(background_mode_manager->IsInBackgroundModeForTesting());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)
}  // namespace glic
