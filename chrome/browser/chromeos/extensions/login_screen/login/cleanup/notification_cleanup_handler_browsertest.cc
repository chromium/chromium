// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "ash/constants/ash_switches.h"
#include "ash/constants/notifier_catalogs.h"
#include "ash/public/cpp/test/shell_test_api.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "chrome/browser/ash/login/lock/screen_locker_tester.h"
#include "chrome/browser/ash/login/test/session_manager_state_waiter.h"
#include "chrome/browser/ash/policy/core/device_policy_cros_browser_test.h"
#include "chrome/browser/ash/policy/test_support/embedded_policy_test_server_mixin.h"
#include "chrome/browser/chromeos/extensions/login_screen/login/shared_session_handler.h"
#include "chrome/browser/notifications/notification_display_service.h"
#include "chrome/browser/notifications/notification_display_service_factory.h"
#include "chrome/browser/notifications/notification_handler.h"
#include "chrome/browser/notifications/notification_permission_context.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/settings/cros_settings_names.h"
#include "components/account_id/account_id.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/policy/proto/chrome_device_policy.pb.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/session_manager_types.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/image_model.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/message_center/message_center.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_types.h"
#include "ui/message_center/public/cpp/notifier_id.h"
#include "url/gurl.h"

namespace chromeos {

namespace {

constexpr char kUser1Password[] = "user1_password";
constexpr char kUser2Password[] = "user2_password";
constexpr char kSystemNotificationId[] = "test-system-notification";

}  // namespace

class NotificationCleanupHandlerBrowserTest
    : public policy::DevicePolicyCrosBrowserTest {
 public:
  NotificationCleanupHandlerBrowserTest() {
    // Closing User A's browser windows during `EndSharedSession()` must not
    // trigger browser shutdown before User B enters the shared session.
    set_exit_when_last_browser_closes(false);
  }
  NotificationCleanupHandlerBrowserTest(
      const NotificationCleanupHandlerBrowserTest&) = delete;
  NotificationCleanupHandlerBrowserTest& operator=(
      const NotificationCleanupHandlerBrowserTest&) = delete;
  ~NotificationCleanupHandlerBrowserTest() override = default;

 protected:
  // policy::DevicePolicyCrosBrowserTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    DevicePolicyCrosBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(ash::switches::kLoginManager);
    command_line->AppendSwitch(ash::switches::kForceLoginManagerInTests);
    command_line->AppendSwitch(ash::switches::kOobeSkipPostLogin);
  }

  void SetUpInProcessBrowserTestFixture() override {
    DevicePolicyCrosBrowserTest::SetUpInProcessBrowserTestFixture();
    // Disable the 6-second post-login notification delay so notifications
    // immediately appear in `GetVisibleNotifications()` during the test.
    ash::ShellTestApi::SetUseLoginNotificationDelayForTest(false);
    // Disable lock/unlock compositor animations so rapid lock-then-unlock
    // transitions complete deterministically under software rendering
    // (matching `ScreenLockerTest` and `ShutdownPolicyLockerTest`).
    zero_duration_mode_.emplace(
        gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION);
  }

  void TearDownInProcessBrowserTestFixture() override {
    zero_duration_mode_.reset();
    ash::ShellTestApi::SetUseLoginNotificationDelayForTest(true);
    DevicePolicyCrosBrowserTest::TearDownInProcessBrowserTestFixture();
  }

  void SetUpOnMainThread() override {
    DevicePolicyCrosBrowserTest::SetUpOnMainThread();
    scoped_request_lock_screen_override_.emplace();
    ASSERT_TRUE(embedded_test_server()->Start());

    SetUpRestrictedMgsPolicy();
  }

  void TearDownOnMainThread() override {
    SharedSessionHandler::Get()->ResetStateForTesting();
    scoped_request_lock_screen_override_.reset();
    DevicePolicyCrosBrowserTest::TearDownOnMainThread();
  }

  void SetUpRestrictedMgsPolicy() {
    static constexpr char kAccountId[] = "public-session@test";
    enterprise_management::ChromeDeviceSettingsProto& proto(
        device_policy()->payload());
    enterprise_management::DeviceLocalAccountsProto* device_local_accounts =
        proto.mutable_device_local_accounts();
    enterprise_management::DeviceLocalAccountInfoProto* const account =
        device_local_accounts->add_account();
    account->set_account_id(kAccountId);
    account->set_type(enterprise_management::DeviceLocalAccountInfoProto::
                          ACCOUNT_TYPE_PUBLIC_SESSION);
    proto.mutable_device_restricted_managed_guest_session_enabled()
        ->set_enabled(true);
    policy_test_server_mixin_.UpdateDevicePolicy(proto);
    policy_helper()->RefreshPolicyAndWaitUntilDeviceSettingsUpdated(
        {ash::kDeviceRestrictedManagedGuestSessionEnabled,
         ash::kAccountsPrefDeviceLocalAccounts});
  }

  void LaunchSharedSession(const std::string& password) {
    ash::SessionStateWaiter waiter(session_manager::SessionState::ACTIVE);
    ASSERT_EQ(
        std::nullopt,
        SharedSessionHandler::Get()->LaunchSharedManagedGuestSession(password));
    waiter.Wait();
  }

  void EndSharedSession() {
    base::test::TestFuture<const std::optional<std::string>&> future;
    SharedSessionHandler::Get()->EndSharedSession(future.GetCallback());
    ASSERT_EQ(std::nullopt, future.Get());
  }

  void EnterSharedSession(const std::string& password) {
    ash::SessionStateWaiter waiter(session_manager::SessionState::ACTIVE);
    base::test::TestFuture<const std::optional<std::string>&> future;
    SharedSessionHandler::Get()->EnterSharedSession(password,
                                                    future.GetCallback());
    ASSERT_EQ(std::nullopt, future.Get());
    waiter.Wait();
  }

  void UnlockSharedSession(const std::string& password) {
    ash::SessionStateWaiter waiter(session_manager::SessionState::ACTIVE);
    base::test::TestFuture<const std::optional<std::string>&> future;
    SharedSessionHandler::Get()->UnlockSharedSession(password,
                                                     future.GetCallback());
    ASSERT_EQ(std::nullopt, future.Get());
    waiter.Wait();
  }

  Profile* GetActiveUserProfile() {
    const session_manager::Session* active_session =
        session_manager::SessionManager::Get()->GetActiveSession();
    CHECK(active_session);
    return Profile::FromBrowserContext(
        ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
            active_session->account_id()));
  }

  const AccountId& GetActiveAccountId() const {
    const session_manager::Session* active_session =
        session_manager::SessionManager::Get()->GetActiveSession();
    CHECK(active_session);
    return active_session->account_id();
  }

  void ShowWebNotification(BrowserWindowInterface* browser,
                           const std::string& title,
                           const std::string& body) {
    content::WebContents* web_contents =
        browser->GetTabStripModel()->GetActiveWebContents();
    ASSERT_TRUE(web_contents);
    std::string script = content::JsReplace(
        R"(new Promise((resolve) => {
             const n = new Notification($1, {body: $2});
             n.onshow = () => resolve(true);
           });)",
        title, body);
    EXPECT_EQ(true, content::EvalJs(web_contents, script));
  }

  void AddSystemNotification() {
    message_center::NotifierId system_notifier(
        message_center::NotifierType::SYSTEM_COMPONENT, "test.system",
        ash::NotificationCatalogName::kTestCatalogName);
    auto notification = std::make_unique<message_center::Notification>(
        message_center::NOTIFICATION_TYPE_SIMPLE, kSystemNotificationId,
        u"System Title", u"System Body", ui::ImageModel(), std::u16string(),
        GURL(), system_notifier, message_center::RichNotificationData(),
        /*delegate=*/nullptr);
    message_center::MessageCenter::Get()->AddNotification(
        std::move(notification));
  }

  bool HasNotificationForAccount(const AccountId& account_id) const {
    const std::string& profile_id = account_id.GetUserEmail();
    for (const message_center::Notification* notification :
         message_center::MessageCenter::Get()->GetNotifications()) {
      if (notification->notifier_id().profile_id == profile_id) {
        return true;
      }
    }
    return false;
  }

  bool HasNotificationWithTitle(const std::u16string& title) const {
    for (const message_center::Notification* notification :
         message_center::MessageCenter::Get()->GetNotifications()) {
      if (notification->title() == title) {
        return true;
      }
    }
    return false;
  }

  std::optional<gfx::ScopedAnimationDurationScaleMode> zero_duration_mode_;
  std::optional<ash::ScreenLockerTester::ScopedRequestLockScreenOverride>
      scoped_request_lock_screen_override_;
  ash::EmbeddedPolicyTestServerMixin policy_test_server_mixin_{&mixin_host_};
};

// Regression test for crbug.com/595962657: verifies that Web Notifications
// (including grouped notifications from the same origin) and extension
// notifications displayed during User A's session are removed when
// `EndSharedSession()` runs from the lock screen, while system notifications
// remain intact.
IN_PROC_BROWSER_TEST_F(NotificationCleanupHandlerBrowserTest,
                       ClearsProfileNotificationsWhenEndingFromLockScreen) {
  ASSERT_NO_FATAL_FAILURE(LaunchSharedSession(kUser1Password));

  Profile* profile = GetActiveUserProfile();
  const AccountId account_id = GetActiveAccountId();
  BrowserWindowInterface* browser = CreateBrowser(profile);
  const GURL page_url = embedded_test_server()->GetURL("/simple.html");

  NotificationPermissionContext::UpdatePermission(
      profile, page_url.DeprecatedGetOriginAsURL(), CONTENT_SETTING_ALLOW);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, page_url));

  // Show two Web Notifications from the same origin to exercise both single
  // and grouped notification cleanup paths.
  ShowWebNotification(browser, "Clinical Portal Alert",
                      "Patient 2FA OTP: 849201");
  ShowWebNotification(browser, "Clinical Portal Alert 2", "Second secret body");

  // Also display an extension notification via NotificationDisplayService.
  // ExtensionNotificationHandler expects IDs scoped as "<ext_id>-<notif_id>".
  constexpr char kFakeExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  message_center::Notification ext_notification(
      message_center::NOTIFICATION_TYPE_SIMPLE,
      std::string(kFakeExtensionId) + "-notif-1", u"Extension Alert",
      u"Extension Secret", ui::ImageModel(), u"Extension",
      GURL("chrome-extension://" + std::string(kFakeExtensionId) + "/"),
      message_center::NotifierId(message_center::NotifierType::APPLICATION,
                                 kFakeExtensionId),
      message_center::RichNotificationData(), /*delegate=*/nullptr);
  NotificationDisplayServiceFactory::GetForProfile(profile)->Display(
      NotificationHandler::Type::EXTENSION, ext_notification,
      /*metadata=*/nullptr);

  // Add a system notification (empty profile_id) that must survive cleanup.
  AddSystemNotification();

  ASSERT_TRUE(HasNotificationWithTitle(u"Clinical Portal Alert"));
  ASSERT_TRUE(HasNotificationWithTitle(u"Clinical Portal Alert 2"));
  ASSERT_TRUE(HasNotificationWithTitle(u"Extension Alert"));
  ASSERT_NE(nullptr, message_center::MessageCenter::Get()->FindNotificationById(
                         kSystemNotificationId));

  // Lock screen: SessionStateNotificationBlocker hides User A's notifications.
  ash::ScreenLockerTester().Lock();
  ASSERT_EQ(session_manager::SessionState::LOCKED,
            session_manager::SessionManager::Get()->session_state());
  for (const message_center::Notification* visible :
       message_center::MessageCenter::Get()->GetVisibleNotifications()) {
    EXPECT_NE(visible->notifier_id().profile_id, account_id.GetUserEmail());
  }

  // End User A's shared session while locked.
  base::HistogramTester histogram_tester;
  EndSharedSession();
  histogram_tester.ExpectUniqueSample(
      "Enterprise.LoginApiCleanup.Notification.Success", true, 1);

  // User B enters the shared session.
  EnterSharedSession(kUser2Password);

  // All of User A's notifications (including grouped parents/children and
  // extension notifications) must be gone, while the system notification stays.
  EXPECT_FALSE(HasNotificationForAccount(account_id));
  EXPECT_FALSE(HasNotificationWithTitle(u"Clinical Portal Alert"));
  EXPECT_FALSE(HasNotificationWithTitle(u"Clinical Portal Alert 2"));
  EXPECT_FALSE(HasNotificationWithTitle(u"Extension Alert"));
  EXPECT_NE(nullptr, message_center::MessageCenter::Get()->FindNotificationById(
                         kSystemNotificationId));
}

// Verifies that notifications are also cleared when `EndSharedSession()` is
// called directly from an active (unlocked) shared session.
IN_PROC_BROWSER_TEST_F(NotificationCleanupHandlerBrowserTest,
                       ClearsProfileNotificationsWhenEndingFromActiveSession) {
  ASSERT_NO_FATAL_FAILURE(LaunchSharedSession(kUser1Password));

  Profile* profile = GetActiveUserProfile();
  const AccountId account_id = GetActiveAccountId();
  BrowserWindowInterface* browser = CreateBrowser(profile);
  const GURL page_url = embedded_test_server()->GetURL("/simple.html");

  NotificationPermissionContext::UpdatePermission(
      profile, page_url.DeprecatedGetOriginAsURL(), CONTENT_SETTING_ALLOW);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, page_url));

  ShowWebNotification(browser, "Active Session Alert", "Secret body");
  ASSERT_TRUE(HasNotificationWithTitle(u"Active Session Alert"));

  ash::SessionStateWaiter locked_waiter(session_manager::SessionState::LOCKED);
  EndSharedSession();
  locked_waiter.Wait();

  EnterSharedSession(kUser2Password);

  EXPECT_FALSE(HasNotificationForAccount(account_id));
  EXPECT_FALSE(HasNotificationWithTitle(u"Active Session Alert"));
}

// Verifies that locking and unlocking as the same user does not clear
// notifications.
IN_PROC_BROWSER_TEST_F(NotificationCleanupHandlerBrowserTest,
                       PreservesNotificationsOnSameUserUnlock) {
  ASSERT_NO_FATAL_FAILURE(LaunchSharedSession(kUser1Password));

  Profile* profile = GetActiveUserProfile();
  BrowserWindowInterface* browser = CreateBrowser(profile);
  const GURL page_url = embedded_test_server()->GetURL("/simple.html");

  NotificationPermissionContext::UpdatePermission(
      profile, page_url.DeprecatedGetOriginAsURL(), CONTENT_SETTING_ALLOW);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser, page_url));

  ShowWebNotification(browser, "Same User Alert", "Should stay after unlock");
  ASSERT_TRUE(HasNotificationWithTitle(u"Same User Alert"));

  ash::ScreenLockerTester().Lock();
  UnlockSharedSession(kUser1Password);

  EXPECT_TRUE(HasNotificationWithTitle(u"Same User Alert"));
}

}  // namespace chromeos
