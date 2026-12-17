// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/webui/print_management/backend/print_management_handler.h"

#include <string>

#include "ash/constants/ash_switches.h"
#include "base/command_line.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/ash/system_web_apps/test_support/system_web_app_integration_test.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/web_applications/test/profile_test_helper.h"
#include "chromeos/ash/components/browser_context_helper/annotated_account_id.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "chromeos/ash/components/system_web_apps/system_web_app_type.h"
#include "chromeos/components/print_management/mojom/printing_manager.mojom.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/test_helper.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace ash::print_management {

namespace {

constexpr char kOsPrinterSettingsUrl[] = "chrome://os-settings/cupsPrinters";

using chromeos::printing::printing_manager::mojom::LaunchSource;

constexpr auto kSecondaryAccountId = AccountId::Literal::FromUserEmailGaiaId(
    "secondary@test.com",
    GaiaId::Literal("secondary-gaia-id"));

const GURL& GetActiveUrl(BrowserDelegate* browser) {
  return browser->GetActiveWebContents()->GetLastCommittedURL();
}

}  // namespace

class PrintManagementHandlerBrowserTest : public SystemWebAppIntegrationTest {
 public:
  PrintManagementHandlerBrowserTest() = default;
  ~PrintManagementHandlerBrowserTest() override = default;

  // SystemWebAppIntegrationTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    SystemWebAppIntegrationTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kProfileRequiresPolicy, "false");
  }

  void SetUpLocalStatePrefService(PrefService* local_state) override {
    SystemWebAppIntegrationTest::SetUpLocalStatePrefService(local_state);
    user_manager::TestHelper::RegisterPersistedUser(*local_state,
                                                    kSecondaryAccountId);
  }
};

// Verify OS Settings is opened to the expected page when Launch Printer
// settings function called.
IN_PROC_BROWSER_TEST_P(PrintManagementHandlerBrowserTest,
                       LaunchPrinterSettings) {
  // Ensure System apps installed.
  WaitForTestSystemAppInstall();

  // Setup navigation observer.
  const GURL os_settings_printer(kOsPrinterSettingsUrl);
  content::TestNavigationObserver navigation_observer(os_settings_printer);
  navigation_observer.StartWatchingNewWebContents();

  // Attempt to launch Printer settings from handler.
  printing::printing_manager::PrintManagementHandler handler(
      BrowserContextHelper::Get()->GetUserByBrowserContext(profile()));
  handler.LaunchPrinterSettings(LaunchSource::kEmptyStateButton);

  // Wait for OS Settings to open.
  navigation_observer.Wait();

  // Verify correct OS Settings page is opened.
  BrowserDelegate* settings_browser = FindSystemWebAppBrowser(
      profile(), SystemWebAppType::SETTINGS, BrowserType::kApp);
  ASSERT_NE(nullptr, settings_browser);
  ASSERT_EQ(os_settings_printer, GetActiveUrl(settings_browser));
}

// Verify OS Settings is opened for the user associated with the handler even
// when another user is the active user (both secondary user on primary user's
// session and vice versa).
IN_PROC_BROWSER_TEST_P(PrintManagementHandlerBrowserTest,
                       LaunchPrinterSettingsMultiUser) {
  WaitForTestSystemAppInstall();

  const AccountId* primary_account_id_ptr =
      AnnotatedAccountId::Get(profile()->GetOriginalProfile());
  ASSERT_TRUE(primary_account_id_ptr);
  const AccountId primary_account_id = *primary_account_id_ptr;
  const AccountId secondary_account_id = kSecondaryAccountId;
  const std::string secondary_hash =
      user_manager::TestHelper::GetFakeUsernameHash(secondary_account_id);
  auto* session_manager = session_manager::SessionManager::Get();
  auto* browser_context_helper = BrowserContextHelper::Get();
  auto* user_manager = user_manager::UserManager::Get();
  session_manager->CreateSession(secondary_account_id, secondary_hash,
                                 /*new_user=*/false,
                                 /*has_active_session=*/false);
  Profile& secondary_profile = profiles::testing::CreateProfileSync(
      g_browser_process->profile_manager(),
      browser_context_helper->GetBrowserContextPathByUserIdHash(
          secondary_hash));
  session_manager->NotifyUserProfileLoaded(secondary_account_id);
  SystemWebAppManager::GetForTest(&secondary_profile)
      ->InstallSystemAppsForTesting();

  const GURL os_settings_printer(kOsPrinterSettingsUrl);

  // Switch active user back to the primary user and launch Printer settings for
  // the secondary user (simulating the secondary user's Print Management window
  // moved to the primary user's desktop).
  session_manager->SwitchActiveSession(primary_account_id);
  ASSERT_EQ(primary_account_id, user_manager->GetActiveUser()->GetAccountId());
  {
    content::TestNavigationObserver navigation_observer(os_settings_printer);
    navigation_observer.StartWatchingNewWebContents();

    printing::printing_manager::PrintManagementHandler secondary_handler(
        browser_context_helper->GetUserByBrowserContext(&secondary_profile));
    secondary_handler.LaunchPrinterSettings(LaunchSource::kEmptyStateButton);
    navigation_observer.Wait();

    // Verify OS Settings opened for the secondary user and not the primary
    // user.
    EXPECT_EQ(nullptr,
              FindSystemWebAppBrowser(profile(), SystemWebAppType::SETTINGS,
                                      BrowserType::kApp));
    BrowserDelegate* secondary_settings_browser = FindSystemWebAppBrowser(
        &secondary_profile, SystemWebAppType::SETTINGS, BrowserType::kApp);
    ASSERT_NE(nullptr, secondary_settings_browser);
    EXPECT_EQ(os_settings_printer, GetActiveUrl(secondary_settings_browser));
  }

  // Switch active user to the secondary user and launch Printer settings for
  // the primary user (simulating the primary user's Print Management window
  // moved to the secondary user's desktop).
  session_manager->SwitchActiveSession(secondary_account_id);
  ASSERT_EQ(secondary_account_id,
            user_manager->GetActiveUser()->GetAccountId());
  {
    content::TestNavigationObserver navigation_observer(os_settings_printer);
    navigation_observer.StartWatchingNewWebContents();

    printing::printing_manager::PrintManagementHandler primary_handler(
        browser_context_helper->GetUserByBrowserContext(profile()));
    primary_handler.LaunchPrinterSettings(LaunchSource::kEmptyStateButton);
    navigation_observer.Wait();

    BrowserDelegate* primary_settings_browser = FindSystemWebAppBrowser(
        profile(), SystemWebAppType::SETTINGS, BrowserType::kApp);
    ASSERT_NE(nullptr, primary_settings_browser);
    EXPECT_EQ(os_settings_printer, GetActiveUrl(primary_settings_browser));
  }
}

INSTANTIATE_SYSTEM_WEB_APP_MANAGER_TEST_SUITE_REGULAR_PROFILE_P(
    PrintManagementHandlerBrowserTest);

}  // namespace ash::print_management
