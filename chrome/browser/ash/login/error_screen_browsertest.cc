// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/screens/error_screen.h"

#include <string_view>

#include "ash/constants/ash_switches.h"
#include "ash/constants/chrome_webui_url_constants.h"
#include "ash/login/resources/grit/ash_login_strings.h"
#include "ash/public/cpp/login_screen_test_api.h"
#include "ash/webui/file_manager/url_constants.h"
#include "base/check_deref.h"
#include "base/files/file_path.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "chrome/browser/ash/app_mode/test/kiosk_mixin.h"
#include "chrome/browser/ash/app_mode/test/kiosk_test_utils.h"
#include "chrome/browser/ash/app_mode/test/network_state_mixin.h"
#include "chrome/browser/ash/login/login_wizard.h"
#include "chrome/browser/ash/login/startup_utils.h"
#include "chrome/browser/ash/login/test/device_state_mixin.h"
#include "chrome/browser/ash/login/test/dialog_window_waiter.h"
#include "chrome/browser/ash/login/test/embedded_test_server_setup_mixin.h"
#include "chrome/browser/ash/login/test/js_checker.h"
#include "chrome/browser/ash/login/test/login_manager_mixin.h"
#include "chrome/browser/ash/login/test/oobe_screen_waiter.h"
#include "chrome/browser/ash/login/test/oobe_screens_utils.h"
#include "chrome/browser/ash/login/test/scoped_policy_update.h"
#include "chrome/browser/ash/login/wizard_context.h"
#include "chrome/browser/ash/login/wizard_controller.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browser_process_platform_part.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/ash/login/app_launch_splash_screen_handler.h"
#include "chrome/browser/ui/webui/ash/login/error_screen_handler.h"
#include "chrome/browser/ui/webui/ash/login/welcome_screen_handler.h"
#include "chrome/test/base/fake_gaia_mixin.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "chromeos/ash/components/dbus/session_manager/fake_session_manager_client.h"
#include "chromeos/ash/components/dbus/session_manager/session_manager_client.h"
#include "chromeos/ash/components/dbus/shill/shill_profile_client.h"
#include "chromeos/ash/components/network/network_state_handler.h"
#include "chromeos/ash/components/network/network_state_test_helper.h"
#include "components/policy/proto/chrome_device_policy.pb.h"
#include "components/user_manager/user_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/cros_system_api/dbus/shill/dbus-constants.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "ui/views/widget/widget.h"
#include "ui/wm/core/window_util.h"
#include "url/gurl.h"

namespace ash {

using kiosk::test::BlockKioskLaunch;
using kiosk::test::LaunchAppManually;
using kiosk::test::TheKioskApp;

namespace {

constexpr char kWifiServiceName[] = "stub_wifi";
constexpr char kWifiNetworkName[] = "wifi-test-network";

const test::UIPath kNetworkBackButton = {"error-message", "backButton"};
const test::UIPath kNetworkConfigureScreenContinueButton = {"error-message",
                                                            "continueButton"};
const test::UIPath kNetworkConfigureScreenCertsButton = {
    "error-message", "configureCertsButton"};
const test::UIPath kErrorMessageGuestSigninLink = {"error-message",
                                                   "error-guest-signin-link"};
const test::UIPath kErrorMessageOfflineLoginLink = {"error-message",
                                                    "error-offline-login-link"};

ErrorScreen* GetScreen() {
  return static_cast<ErrorScreen*>(
      WizardController::default_controller()->GetScreen(
          ErrorScreenView::kScreenId));
}

std::vector<KioskMixin::Config> KioskErrorScreenTestConfigs() {
  // TODO(crbug.com/379633748): Add IWA.
  return {KioskMixin::Config{/*name=*/"WebApp",
                             /*auto_launch_account_id=*/{},
                             {KioskMixin::SimpleWebAppOption()}},
          KioskMixin::Config{/*name=*/"ChromeApp",
                             /*auto_launch_account_id=*/{},
                             {KioskMixin::SimpleChromeAppOption()}}};
}

// Returns the WebContents showing a page from `host`, if any.
content::WebContents* FindWebContentsForHost(std::string_view host) {
  for (content::WebContents* web_contents : content::GetAllWebContents()) {
    if (web_contents->GetVisibleURL().host() == host) {
      return web_contents;
    }
  }
  return nullptr;
}

class TestSelectFileDialogListener : public ui::SelectFileDialog::Listener {
 public:
  TestSelectFileDialogListener() = default;
  TestSelectFileDialogListener(const TestSelectFileDialogListener&) = delete;
  TestSelectFileDialogListener& operator=(const TestSelectFileDialogListener&) =
      delete;
  ~TestSelectFileDialogListener() override = default;

  bool canceled() const { return canceled_; }

  // ui::SelectFileDialog::Listener:
  void FileSelected(const ui::SelectedFileInfo& file, int index) override {}
  void FileSelectionCanceled() override { canceled_ = true; }

 private:
  bool canceled_ = false;
};

}  // namespace

class NetworkErrorScreenTest : public InProcessBrowserTest {
 public:
  NetworkErrorScreenTest() = default;

  NetworkErrorScreenTest(const NetworkErrorScreenTest&) = delete;
  NetworkErrorScreenTest& operator=(const NetworkErrorScreenTest&) = delete;

  ~NetworkErrorScreenTest() override = default;

  void SetUpOnMainThread() override {
    wizard_context_ = std::make_unique<WizardContext>();
    network_helper_ = std::make_unique<NetworkStateTestHelper>(
        /*use_default_devices_and_services=*/false);
    InProcessBrowserTest::SetUpOnMainThread();

    ShowLoginWizard(
        g_browser_process->local_state(), g_browser_process->metrics_service(),
        g_browser_process->GetFeatures()->application_locale_storage(),
        g_browser_process->shared_url_loader_factory(),
        g_browser_process->platform_part()->browser_policy_connector_ash(),
        g_browser_process->platform_part()->component_manager_ash(),
        g_browser_process->platform_part()
            ->device_restriction_schedule_controller(),
        g_browser_process->platform_part()
            ->multi_user_sign_in_policy_controller(),
        g_browser_process->platform_part()->GetSystemClock(),
        g_browser_process->platform_part()->GetTimezoneResolverManager(),
        WelcomeView::kScreenId);
    test::WaitForWelcomeScreen();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(
        switches::kDisableOOBEChromeVoxHintTimerForTesting);
    command_line->AppendSwitch(switches::kLoginManager);
  }

  void ShowErrorScreenWithNetworkList() {
    // The only reason we set UI state to UI_STATE_UPDATE is to show a list
    // of networks on the error screen. There are other UI states that show
    // the network list, picked one arbitrarily.
    GetScreen()->SetUIState(NetworkError::UI_STATE_UPDATE);

    GetScreen()->Show(wizard_context_.get());

    // Wait until network list adds the wifi test network.
    OobeScreenWaiter(ErrorScreenView::kScreenId).Wait();

    EXPECT_TRUE(test::IsScanningRequestedOnErrorScreen());

    test::OobeJS()
        .CreateWaiter(WifiElementSelector(kWifiNetworkName) + " != null")
        ->Wait();
  }

  void TearDownOnMainThread() override {
    network_helper_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  std::string WifiElementSelector(const std::string& wifi_network_name) {
    return test::GetOobeElementPath(
               {"error-message", "offline-network-control", "networkSelect"}) +
           ".getNetworkListItemByNameForTest('" + wifi_network_name + "')";
  }

  void ClickOnWifiNetwork(const std::string& wifi_network_name) {
    test::OobeJS().Evaluate(WifiElementSelector(wifi_network_name) +
                            ".click()");
  }

  void SetUpDisconnectedWifiNetwork() {
    network_helper_->device_test()->ClearDevices();
    network_helper_->service_test()->ClearServices();

    network_helper_->device_test()->AddDevice(
        "/device/stub_wifi_device", shill::kTypeWifi, "stub_wifi_device");
    network_helper_->service_test()->AddService(
        kWifiServiceName, "wifi_guid", kWifiNetworkName, shill::kTypeWifi,
        shill::kStateIdle, true);
    network_helper_->service_test()->SetServiceProperty(
        kWifiServiceName, shill::kConnectableProperty, base::Value(true));
    network_helper_->profile_test()->AddService(
        ShillProfileClient::GetSharedProfilePath(), kWifiServiceName);

    ASSERT_TRUE(base::test::RunUntil([&] {
      return network_helper_->network_state_handler()
                 ->GetNetworkStateFromServicePath(
                     kWifiServiceName, /*configured_only=*/false) != nullptr;
    }));
  }

  std::unique_ptr<WizardContext> wizard_context_;

 private:
  std::unique_ptr<NetworkStateTestHelper> network_helper_;
};

// Test that the network list contains the fake wifi network.
IN_PROC_BROWSER_TEST_F(NetworkErrorScreenTest, ShowsNetwork) {
  SetUpDisconnectedWifiNetwork();
  ShowErrorScreenWithNetworkList();

  test::OobeJS()
      .CreateWaiter(WifiElementSelector(kWifiNetworkName) + ".hidden == false")
      ->Wait();
}

// Test that error screen hides when a network is connected and that showing and
//  hiding the error screen does not modify WizardController's current_screen.
#if !defined(NDEBUG)
// Flaky timeout in debug build crbug.com/1132417.
#define MAYBE_SelectNetwork DISABLED_SelectNetwork
#else
#define MAYBE_SelectNetwork SelectNetwork
#endif
IN_PROC_BROWSER_TEST_F(NetworkErrorScreenTest, MAYBE_SelectNetwork) {
  SetUpDisconnectedWifiNetwork();
  EXPECT_EQ(
      WizardController::default_controller()->current_screen()->screen_id(),
      WelcomeView::kScreenId);

  ShowErrorScreenWithNetworkList();
  EXPECT_EQ(
      WizardController::default_controller()->current_screen()->screen_id(),
      WelcomeView::kScreenId);

  // Go back to welcome screen after hiding the error screen.
  GetScreen()->SetParentScreen(WelcomeView::kScreenId);
  ClickOnWifiNetwork(kWifiNetworkName);

  OobeScreenWaiter welecome_screen_waiter(WelcomeView::kScreenId);
  welecome_screen_waiter.set_assert_next_screen();
  welecome_screen_waiter.Wait();

  EXPECT_EQ(
      WizardController::default_controller()->current_screen()->screen_id(),
      WelcomeView::kScreenId);
}

// Test ConnectRequestCallback is called when connecting to a network.
IN_PROC_BROWSER_TEST_F(NetworkErrorScreenTest, ConnectRequestCallback) {
  SetUpDisconnectedWifiNetwork();

  bool callback_called = false;
  auto subscription = GetScreen()->RegisterConnectRequestCallback(
      base::BindLambdaForTesting([&]() { callback_called = true; }));

  ShowErrorScreenWithNetworkList();
  ClickOnWifiNetwork(kWifiNetworkName);

  EXPECT_TRUE(callback_called);
}

// Test HideCallback is called after screen hides.
IN_PROC_BROWSER_TEST_F(NetworkErrorScreenTest, HideCallback) {
  bool callback_called = false;
  GetScreen()->SetHideCallback(
      base::BindLambdaForTesting([&]() { callback_called = true; }));

  GetScreen()->Show(wizard_context_.get());
  OobeScreenWaiter(ErrorScreenView::kScreenId).Wait();
  GetScreen()->Hide();

  EXPECT_TRUE(callback_called);
}

class GuestErrorScreenTest
    : public MixinBasedInProcessBrowserTest,
      public testing::WithParamInterface<DeviceStateMixin::State> {
 public:
  GuestErrorScreenTest() {
    login_manager_.set_session_restore_enabled();
    SetAllowFeaturesSwitches(/*allow=*/true);
  }

  GuestErrorScreenTest(const GuestErrorScreenTest&) = delete;
  GuestErrorScreenTest& operator=(const GuestErrorScreenTest&) = delete;

  ~GuestErrorScreenTest() override = default;

  void SetUpInProcessBrowserTestFixture() override {
    MixinBasedInProcessBrowserTest::SetUpInProcessBrowserTestFixture();
    SessionManagerClient::InitializeFakeInMemory();
    FakeSessionManagerClient::Get()->set_supports_browser_restart(true);
    wizard_context_ = std::make_unique<WizardContext>();
  }

  void ShowErrorScreenWithGuestSignin() {
    GetScreen()->AllowGuestSignin(true);
    GetScreen()->SetUIState(NetworkError::UI_STATE_UPDATE);
    GetScreen()->Show(wizard_context_.get());
  }

 protected:
  std::unique_ptr<WizardContext> wizard_context_;
  LoginManagerMixin login_manager_{&mixin_host_};
  DeviceStateMixin device_state_{&mixin_host_, GetParam()};
};

// Test that guest signin option is shown when enabled and that clicking on it
// shows the guest tos screen if EULA was not accepted.
IN_PROC_BROWSER_TEST_P(GuestErrorScreenTest, PRE_GuestLogin) {
  ShowErrorScreenWithGuestSignin();
  OobeScreenWaiter(ErrorScreenView::kScreenId).Wait();
  test::OobeJS().ExpectVisiblePath(kErrorMessageGuestSigninLink);

  base::RunLoop restart_job_waiter;
  FakeSessionManagerClient::Get()->set_restart_job_callback(
      restart_job_waiter.QuitClosure());

  test::OobeJS().ClickOnPath(kErrorMessageGuestSigninLink);
  test::WaitForGuestTosScreen();
  test::TapGuestTosAccept();

  restart_job_waiter.Run();
}

IN_PROC_BROWSER_TEST_P(GuestErrorScreenTest, GuestLogin) {
  login_manager_.WaitForActiveSession();
  user_manager::UserManager* user_manager = user_manager::UserManager::Get();
  EXPECT_TRUE(user_manager->IsLoggedInAsGuest());
}

// Test that guest signin option is shown when enabled and that clicking on it
// directly starts a guest session if EULA was already accepted.
IN_PROC_BROWSER_TEST_P(GuestErrorScreenTest, PRE_GuestLoginWithEulaAccepted) {
  StartupUtils::MarkEulaAccepted(CHECK_DEREF(g_browser_process->local_state()));
  ShowErrorScreenWithGuestSignin();
  OobeScreenWaiter(ErrorScreenView::kScreenId).Wait();
  test::OobeJS().ExpectVisiblePath(kErrorMessageGuestSigninLink);

  base::RunLoop restart_job_waiter;
  FakeSessionManagerClient::Get()->set_restart_job_callback(
      restart_job_waiter.QuitClosure());

  test::OobeJS().ClickOnPath(kErrorMessageGuestSigninLink);
  restart_job_waiter.Run();
}

IN_PROC_BROWSER_TEST_P(GuestErrorScreenTest, GuestLoginWithEulaAccepted) {
  login_manager_.WaitForActiveSession();
  user_manager::UserManager* user_manager = user_manager::UserManager::Get();
  EXPECT_TRUE(user_manager->IsLoggedInAsGuest());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    GuestErrorScreenTest,
    testing::Values(DeviceStateMixin::State::BEFORE_OOBE,
                    // We use OOBE completed and cloud enrolled to trigger the
                    // Gaia dialog right away.
                    DeviceStateMixin::State::OOBE_COMPLETED_CLOUD_ENROLLED));

class KioskErrorScreenTest
    : public MixinBasedInProcessBrowserTest,
      public testing::WithParamInterface<KioskMixin::Config> {
 public:
  KioskErrorScreenTest() {
    // Force allow Chrome Apps in Kiosk, since they are default disabled since
    // M138.
    scoped_feature_list_.InitFromCommandLine("AllowChromeAppsInKioskSessions",
                                             "");
  }

  KioskErrorScreenTest(const KioskErrorScreenTest&) = delete;
  KioskErrorScreenTest& operator=(const KioskErrorScreenTest&) = delete;

  ~KioskErrorScreenTest() override = default;

  const KioskMixin::Config& config() { return GetParam(); }

  NetworkStateMixin network_state_{&mixin_host_};
  KioskMixin kiosk_{&mixin_host_, /*cached_configuration=*/config()};
  FakeGaiaMixin fake_gaia_{&mixin_host_};
  LoginManagerMixin login_mixin_{&mixin_host_, {}, &fake_gaia_};
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verify that certificate manager dialog opens.
IN_PROC_BROWSER_TEST_P(KioskErrorScreenTest, OpenCertificateConfig) {
  network_state_.SimulateOffline();
  ASSERT_TRUE(LaunchAppManually(TheKioskApp()));
  OobeScreenWaiter(ErrorScreenView::kScreenId).Wait();
  ASSERT_TRUE(LoginScreenTestApi::IsOobeDialogVisible());
  DialogWindowWaiter waiter(
      l10n_util::GetStringUTF16(IDS_CERTIFICATE_MANAGER_TITLE));
  test::OobeJS()
      .CreateVisibilityWaiter(true, kNetworkConfigureScreenCertsButton)
      ->Wait();
  test::OobeJS().ClickOnPath(kNetworkConfigureScreenCertsButton);
  waiter.Wait();
}

// Verify that a file dialog opened from the certificate manager dialog (e.g.
// to import a certificate) runs in the kiosk profile, and is parented and
// system modal to the certificate manager dialog.
IN_PROC_BROWSER_TEST_P(KioskErrorScreenTest,
                       OpenFileDialogFromCertificateConfig) {
  network_state_.SimulateOffline();
  ASSERT_TRUE(LaunchAppManually(TheKioskApp()));
  OobeScreenWaiter(ErrorScreenView::kScreenId).Wait();
  DialogWindowWaiter waiter(
      l10n_util::GetStringUTF16(IDS_CERTIFICATE_MANAGER_TITLE));
  test::OobeJS()
      .CreateVisibilityWaiter(true, kNetworkConfigureScreenCertsButton)
      ->Wait();
  test::OobeJS().ClickOnPath(kNetworkConfigureScreenCertsButton);
  waiter.Wait();

  content::WebContents* cert_manager_contents = FindWebContentsForHost(
      GURL(chrome_urls::kChromeUICertificateManagerDialogURL).host());
  ASSERT_TRUE(cert_manager_contents);
  Profile* kiosk_profile =
      Profile::FromBrowserContext(cert_manager_contents->GetBrowserContext());
  ASSERT_TRUE(kiosk_profile);
  ASSERT_FALSE(ProfileHelper::IsSigninProfile(kiosk_profile));
  gfx::NativeWindow cert_manager_window =
      cert_manager_contents->GetTopLevelNativeWindow();
  ASSERT_EQ(ui::mojom::ModalType::kSystem,
            cert_manager_window->GetProperty(aura::client::kModalKey));

  TestSelectFileDialogListener listener;
  scoped_refptr<ui::SelectFileDialog> dialog =
      ui::SelectFileDialog::Create(&listener, /*policy=*/nullptr);
  dialog->SelectFile(ui::SelectFileDialog::SELECT_OPEN_FILE, std::u16string(),
                     base::FilePath(), /*file_types=*/nullptr,
                     /*file_type_index=*/0, FILE_PATH_LITERAL(""),
                     cert_manager_window);

  content::WebContents* files_app_contents = nullptr;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    files_app_contents =
        FindWebContentsForHost(file_manager::kChromeUIFileManagerHost);
    return !!files_app_contents;
  }));
  EXPECT_EQ(kiosk_profile, files_app_contents->GetBrowserContext());
  aura::Window* files_app_window =
      files_app_contents->GetTopLevelNativeWindow();
  ASSERT_NE(nullptr, files_app_window);
  EXPECT_EQ(cert_manager_window, wm::GetTransientParent(files_app_window));
  EXPECT_EQ(ui::mojom::ModalType::kSystem,
            files_app_window->GetProperty(aura::client::kModalKey));

  // Closing the file dialog cancels the selection.
  views::Widget::GetWidgetForNativeWindow(files_app_window)->CloseNow();
  EXPECT_TRUE(base::test::RunUntil([&]() { return listener.canceled(); }));
  dialog->ListenerDestroyed();
}

// The existence of user pods in the signin screen can influence
// the presence of the back button in the network configuration
// screen. Add a regular user to cover this case.
IN_PROC_BROWSER_TEST_P(KioskErrorScreenTest,
                       PRE_NoBackButtonInNetworkConfigureScreenAfterTimeout) {
  login_mixin_.LoginAsNewRegularUser();
  login_mixin_.SkipPostLoginScreens();
  login_mixin_.WaitForActiveSession();
}

IN_PROC_BROWSER_TEST_P(KioskErrorScreenTest,
                       NoBackButtonInNetworkConfigureScreenAfterTimeout) {
  network_state_.SimulateOffline();
  ASSERT_TRUE(LaunchAppManually(TheKioskApp()));
  ASSERT_TRUE(LoginScreenTestApi::IsOobeDialogVisible());
  OobeScreenWaiter(ErrorScreenView::kScreenId).Wait();
  test::OobeJS().ExpectPathDisplayed(false, kNetworkBackButton);
  test::OobeJS().ExpectPathDisplayed(false,
                                     kNetworkConfigureScreenContinueButton);
}

// The existence of user pods in the signin screen can influence
// the presence of the back button in the network configuration
// screen. Add a regular user to cover this case.
IN_PROC_BROWSER_TEST_P(KioskErrorScreenTest,
                       PRE_NoBackButtonInNetworkConfigureScreenAfterShortcut) {
  login_mixin_.LoginAsNewRegularUser();
  login_mixin_.SkipPostLoginScreens();
  login_mixin_.WaitForActiveSession();
}

IN_PROC_BROWSER_TEST_P(KioskErrorScreenTest,
                       NoBackButtonInNetworkConfigureScreenAfterShortcut) {
  network_state_.SimulateOnline();
  ASSERT_TRUE(LaunchAppManually(TheKioskApp()));
  auto scoped_launch_blocker = BlockKioskLaunch();
  OobeScreenWaiter(AppLaunchSplashScreenView::kScreenId).Wait();
  ASSERT_TRUE(LoginScreenTestApi::PressAccelerator(
      ui::Accelerator(ui::VKEY_N, ui::EF_CONTROL_DOWN | ui::EF_ALT_DOWN)));
  OobeScreenWaiter(ErrorScreenView::kScreenId).Wait();
  EXPECT_TRUE(LoginScreenTestApi::IsOobeDialogVisible());
  test::OobeJS().ExpectPathDisplayed(false, kNetworkBackButton);
  test::OobeJS().ExpectPathDisplayed(true,
                                     kNetworkConfigureScreenContinueButton);
}

// It shouldn't be possible to login as an existing user from the network
// configuration screen (ErrorScreen) in kiosk mode. Verify that this option
// is not available.
IN_PROC_BROWSER_TEST_P(KioskErrorScreenTest,
                       PRE_NoOfflineLoginInNetworkConfigureScreen) {
  login_mixin_.LoginAsNewRegularUser();
  login_mixin_.SkipPostLoginScreens();
  login_mixin_.WaitForActiveSession();
}

IN_PROC_BROWSER_TEST_P(KioskErrorScreenTest,
                       NoOfflineLoginInNetworkConfigureScreen) {
  // Make ErrorScreen to appear first to verify that the state of the
  // ErrorScreen is properly updated when it is shown from the kiosk mode.
  network_state_.SimulateOffline();
  ASSERT_TRUE(LoginScreenTestApi::ClickAddUserButton());
  OobeScreenWaiter(ErrorScreenView::kScreenId).Wait();
  ASSERT_TRUE(LoginScreenTestApi::IsOobeDialogVisible());
  test::OobeJS().ExpectPathDisplayed(true, kErrorMessageOfflineLoginLink);
  test::OobeJS().ClickOnPath(kNetworkBackButton);

  // Now start an app.
  network_state_.SimulateOnline();
  ASSERT_TRUE(LaunchAppManually(TheKioskApp()));
  auto scoped_launch_blocker = BlockKioskLaunch();
  OobeScreenWaiter(AppLaunchSplashScreenView::kScreenId).Wait();
  ASSERT_TRUE(LoginScreenTestApi::PressAccelerator(
      ui::Accelerator(ui::VKEY_N, ui::EF_CONTROL_DOWN | ui::EF_ALT_DOWN)));
  OobeScreenWaiter(ErrorScreenView::kScreenId).Wait();
  EXPECT_TRUE(LoginScreenTestApi::IsOobeDialogVisible());
  test::OobeJS().ExpectPathDisplayed(false, kNetworkBackButton);
  test::OobeJS().ExpectPathDisplayed(false, kErrorMessageOfflineLoginLink);
}

INSTANTIATE_TEST_SUITE_P(All,
                         KioskErrorScreenTest,
                         testing::ValuesIn(KioskErrorScreenTestConfigs()),
                         KioskMixin::ConfigName);

}  // namespace ash
