// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "ash/constants/ash_pref_names.h"
#include "base/functional/callback_helpers.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/ash/login/existing_user_controller.h"
#include "chrome/browser/ash/login/lock/screen_locker_tester.h"
#include "chrome/browser/ash/login/test/logged_in_user_mixin.h"
#include "chrome/browser/ash/login/test/session_manager_state_waiter.h"
#include "chrome/browser/ash/policy/test_support/embedded_policy_test_server_mixin.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/chromeos/extensions/login_screen/login/login_api.h"
#include "chrome/browser/chromeos/extensions/login_screen/login/shared_session_handler.h"
#include "chrome/browser/chromeos/extensions/login_screen/login_screen_apitest_base.h"
#include "chrome/browser/lifetime/termination_notification.h"
#include "chrome/browser/policy/extension_force_install_mixin.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/fake_gaia_mixin.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/cryptohome/cryptohome_parameters.h"
#include "chromeos/ash/components/dbus/cryptohome/rpc.pb.h"
#include "chromeos/ash/components/dbus/login_manager/policy_descriptor.pb.h"
#include "chromeos/ash/components/dbus/session_manager/fake_session_manager_client.h"
#include "chromeos/ash/components/dbus/userdataauth/fake_userdataauth_client.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/test/policy_builder.h"
#include "components/policy/core/common/policy_service.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/session_manager_types.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_type.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/browser_main_parts.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_utils.h"
#include "extensions/browser/api/test/test_api.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/common/extension.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/result_catcher.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"

namespace {

constexpr char kAccountId[] = "public-session@test";
constexpr char kPassword[] = "password";
constexpr char kWrongPassword[] = "wrong password";
constexpr char kData[] = "some data";
constexpr char kInSessionExtensionId[] = "ofcpkomnogjenhfajfjadjmjppbegnad";
constexpr char kInSessionExtensionCrxPath[] =
    "extensions/api_test/login_screen_apis/in_session_extension.crx";

// launchManagedGuestSession tests.
constexpr char kLaunchManagedGuestSession[] = "LoginLaunchManagedGuestSession";
constexpr char kLaunchManagedGuestSessionWithPassword[] =
    "LoginLaunchManagedGuestSessionWithPassword";
constexpr char kLaunchManagedGuestSessionNoAccounts[] =
    "LoginLaunchManagedGuestSessionNoAccounts";
constexpr char kLaunchManagedGuestSessionAlreadyExistsActiveSession[] =
    "LoginLaunchManagedGuestSessionAlreadyExistsActiveSession";
// exitCurrentSession tests.
constexpr char kExitCurrentSession[] = "LoginExitCurrentSession";
// fetchDataForNextLoginAttempt tests.
constexpr char kFetchDataForNextLoginAttempt[] =
    "LoginFetchDataForNextLoginAttempt";
// lockManagedGuestSession tests.
constexpr char kLockManagedGuestSessionNotActive[] =
    "LoginLockManagedGuestSessionNotActive";
// onExternalLogoutDone tests.
constexpr char kLoginOnExternalLogoutDone[] = "LoginOnExternalLogoutDone";
constexpr char kInSessionLoginNotifyExternalLogoutDone[] =
    "InSessionLoginNotifyExternalLogoutDone";
// onRequestExternalLogout tests.
constexpr char kLoginRequestExternalLogout[] = "LoginRequestExternalLogout";
constexpr char kInSessionLoginOnRequestExternalLogout[] =
    "InSessionLoginOnRequestExternalLogout";
// unlockManagedGuestSession tests.
constexpr char kUnlockManagedGuestSession[] = "LoginUnlockManagedGuestSession";
constexpr char kUnlockManagedGuestSessionWrongPassword[] =
    "LoginUnlockManagedGuestSessionWrongPassword";
constexpr char kUnlockManagedGuestSessionNotLocked[] =
    "LoginUnlockManagedGuestSessionNotLocked";
// In-session extension tests.
constexpr char kInSessionLoginLockManagedGuestSession[] =
    "InSessionLoginLockManagedGuestSession";

// External logout listener set up messages.
constexpr char kOnExternalLogoutDoneLoginScreenMessage[] =
    "onExternalLogoutDoneLoginScreenMessage";
constexpr char kOnRequestExternalLogoutInSessionMessage[] =
    "onRequestExternalLogoutInSessionMessage";

}  // namespace

namespace chromeos {

class LoginApitest : public LoginScreenApitestBase {
 public:
  LoginApitest() : LoginScreenApitestBase(version_info::Channel::CANARY) {}

  LoginApitest(const LoginApitest&) = delete;

  LoginApitest& operator=(const LoginApitest&) = delete;

  ~LoginApitest() override = default;

  void SetUpOnMainThread() override {
    LoginScreenApitestBase::SetUpOnMainThread();

    scoped_request_lock_screen_override_.emplace();
  }

  void TearDownOnMainThread() override {
    scoped_request_lock_screen_override_.reset();

    LoginScreenApitestBase::TearDownOnMainThread();
  }

  void SetUpDeviceLocalAccountPolicy() {
    enterprise_management::ChromeDeviceSettingsProto& proto(
        device_policy()->payload());
    enterprise_management::DeviceLocalAccountsProto* device_local_accounts =
        proto.mutable_device_local_accounts();
    enterprise_management::DeviceLocalAccountInfoProto* const account =
        device_local_accounts->add_account();
    account->set_account_id(kAccountId);
    account->set_type(enterprise_management::DeviceLocalAccountInfoProto::
                          ACCOUNT_TYPE_PUBLIC_SESSION);
    RefreshDevicePolicy();
    policy_test_server_mixin_.UpdateDevicePolicy(proto);
  }

  void SetUpSessionExtensionUserPolicyBuilder() {
    user_policy_builder_ = std::make_unique<policy::UserPolicyBuilder>();
    enterprise_management::PolicyData& policy_data =
        user_policy_builder_->policy_data();
    policy_data.set_public_key_version(1);
    user_policy_builder_->SetDefaultSigningKey();
  }

  void RefreshPolicies() {
    base::RunLoop run_loop;
    g_browser_process->policy_service()->RefreshPolicies(
        run_loop.QuitClosure(), policy::PolicyFetchReason::kTest);
    run_loop.Run();
  }

  std::unique_ptr<extensions::TestExtensionRegistryObserver>
  GetTestExtensionRegistryObserver(const std::string& extension_id) {
    const session_manager::Session* active_session =
        session_manager::SessionManager::Get()->GetActiveSession();
    CHECK(active_session);
    Profile* profile = Profile::FromBrowserContext(
        ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
            active_session->account_id()));
    return std::make_unique<extensions::TestExtensionRegistryObserver>(
        extensions::ExtensionRegistry::Get(profile), extension_id);
  }

  virtual void SetUpInSessionExtension() {
    SetUpSessionExtensionUserPolicyBuilder();

    const session_manager::Session* active_session =
        session_manager::SessionManager::Get()->GetActiveSession();
    CHECK(active_session);
    Profile* profile = Profile::FromBrowserContext(
        ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
            active_session->account_id()));

    extension_force_install_mixin_.InitWithEmbeddedPolicyMixin(
        profile, &policy_test_server_mixin_, user_policy_builder_.get(),
        kAccountId, policy::dm_protocol::kChromePublicAccountPolicyType);

    extensions::ExtensionId extension_id;
    EXPECT_TRUE(extension_force_install_mixin_.ForceInstallFromCrx(
        base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
            .AppendASCII(kInSessionExtensionCrxPath),
        ExtensionForceInstallMixin::WaitMode::kLoad, &extension_id));

    const extensions::Extension* extension =
        extension_force_install_mixin_.GetEnabledExtension(extension_id);
    ASSERT_TRUE(extension);
    ASSERT_EQ(extension_id, kInSessionExtensionId);
  }

  void SetTestCustomArg(const std::string custom_arg) {
    config_.Set("customArg", base::Value(custom_arg));
    extensions::TestGetConfigFunction::set_test_config_state(&config_);
  }

  void LogInWithPassword() {
    ash::SessionStateWaiter waiter(session_manager::SessionState::ACTIVE);
    SetTestCustomArg(kPassword);
    SetUpLoginScreenExtensionAndRunTest(kLaunchManagedGuestSessionWithPassword);
    waiter.Wait();
  }

  void SetSessionState(session_manager::SessionState session_state) {
    session_manager::SessionManager::Get()->SetSessionState(session_state);
  }

  // Also checks that session is locked.
  void LockScreen() { ash::ScreenLockerTester().Lock(); }

 protected:
  std::unique_ptr<policy::UserPolicyBuilder> user_policy_builder_;

 private:
  std::optional<ash::ScreenLockerTester::ScopedRequestLockScreenOverride>
      scoped_request_lock_screen_override_;
  ash::EmbeddedPolicyTestServerMixin policy_test_server_mixin_{&mixin_host_};
  ExtensionForceInstallMixin extension_force_install_mixin_{&mixin_host_};
  base::DictValue config_;
};

IN_PROC_BROWSER_TEST_F(LoginApitest, LaunchManagedGuestSession) {
  SetUpDeviceLocalAccountPolicy();
  ash::SessionStateWaiter waiter(session_manager::SessionState::ACTIVE);
  SetUpLoginScreenExtensionAndRunTest(kLaunchManagedGuestSession);
  waiter.Wait();

  // Check that the active user is of type |USER_TYPE_PUBLIC_ACCOUNT|.
  // We cannot use the email as an identifier as a different email is generated
  // for managed guest sessions.
  const session_manager::Session* active_session =
      session_manager::SessionManager::Get()->GetActiveSession();
  ASSERT_TRUE(active_session);
  const user_manager::User* active_user =
      user_manager::UserManager::Get()->FindUser(active_session->account_id());
  ASSERT_TRUE(active_user);
  EXPECT_EQ(user_manager::UserType::kPublicAccount, active_user->GetType());
  EXPECT_FALSE(active_user->CanLock());
}

IN_PROC_BROWSER_TEST_F(LoginApitest, LaunchManagedGuestSessionWithPassword) {
  SetUpDeviceLocalAccountPolicy();
  LogInWithPassword();

  const session_manager::Session* active_session =
      session_manager::SessionManager::Get()->GetActiveSession();
  ASSERT_TRUE(active_session);
  const user_manager::User* active_user =
      user_manager::UserManager::Get()->FindUser(active_session->account_id());
  ASSERT_TRUE(active_user);
  EXPECT_TRUE(active_user->CanLock());
}

IN_PROC_BROWSER_TEST_F(LoginApitest, LaunchManagedGuestSessionNoAccounts) {
  SetUpLoginScreenExtensionAndRunTest(kLaunchManagedGuestSessionNoAccounts);
}

IN_PROC_BROWSER_TEST_F(LoginApitest, ExitCurrentSession) {
  SetUpDeviceLocalAccountPolicy();
  SetTestCustomArg(kData);

  base::RunLoop exit_waiter;
  auto subscription =
      browser_shutdown::AddAppTerminatingCallback(exit_waiter.QuitClosure());
  SetUpLoginScreenExtensionAndRunTest(kExitCurrentSession,
                                      /*assert_test_succeed=*/false);
  exit_waiter.Run();

  PrefService* local_state = g_browser_process->local_state();
  EXPECT_EQ(kData, local_state->GetString(
                       ash::prefs::kLoginExtensionApiDataForNextLoginAttempt));
}

IN_PROC_BROWSER_TEST_F(LoginApitest, FetchDataForNextLoginAttempt) {
  SetTestCustomArg(kData);
  PrefService* local_state = g_browser_process->local_state();
  local_state->SetString(ash::prefs::kLoginExtensionApiDataForNextLoginAttempt,
                         kData);
  SetUpLoginScreenExtensionAndRunTest(kFetchDataForNextLoginAttempt);

  EXPECT_EQ("", local_state->GetString(
                    ash::prefs::kLoginExtensionApiDataForNextLoginAttempt));
}

IN_PROC_BROWSER_TEST_F(LoginApitest, LockManagedGuestSession) {
  SetUpDeviceLocalAccountPolicy();
  LogInWithPassword();

  SetUpTestListeners();
  SetUpInSessionExtension();
  ash::SessionStateWaiter waiter(session_manager::SessionState::LOCKED);
  RunTest(kInSessionLoginLockManagedGuestSession);
  waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(LoginApitest, LockManagedGuestSessionNotActive) {
  SetUpDeviceLocalAccountPolicy();
  LogInWithPassword();

  // Login screen extensions stop when the session becomes active and start
  // again when the session is locked. The test extension will be waiting for a
  // new test after the session is locked.
  SetUpTestListeners();
  LockScreen();
  RunTest(kLockManagedGuestSessionNotActive);
}

IN_PROC_BROWSER_TEST_F(LoginApitest, UnlockManagedGuestSession) {
  SetUpDeviceLocalAccountPolicy();
  LogInWithPassword();
  ASSERT_EQ(session_manager::SessionManager::Get()->session_state(),
            session_manager::SessionState::ACTIVE);

  ash::SessionStateWaiter locked_waiter(session_manager::SessionState::LOCKED);
  SetUpTestListeners();
  LockScreen();
  locked_waiter.Wait();
  ASSERT_EQ(session_manager::SessionManager::Get()->session_state(),
            session_manager::SessionState::LOCKED);

  // The test extension running on the login screen does not call test.succeed()
  // since the extension itself will be disabled and stopped as a result of the
  // login.unlockManagedGuestSession() API call. Instead, verify the session
  // state here.
  ash::SessionStateWaiter active_waiter(session_manager::SessionState::ACTIVE);
  RunTest(kUnlockManagedGuestSession, /*assert_test_succeed=*/false);
  active_waiter.Wait();
  ASSERT_EQ(session_manager::SessionManager::Get()->session_state(),
            session_manager::SessionState::ACTIVE);
}

IN_PROC_BROWSER_TEST_F(LoginApitest, UnlockManagedGuestSessionLockedWithApi) {
  SetUpDeviceLocalAccountPolicy();
  LogInWithPassword();

  // |RunTest()| has to be handled by the test as it requires multiple
  // listeners. Using one listener at a time would result in race conditions.
  ClearTestListeners();
  extensions::ResultCatcher catcher;
  ExtensionTestMessageListener login_screen_listener(listener_message(),
                                                     ReplyBehavior::kWillReply);
  login_screen_listener.set_extension_id(extension_id());
  ExtensionTestMessageListener in_session_listener(listener_message(),
                                                   ReplyBehavior::kWillReply);
  in_session_listener.set_extension_id(kInSessionExtensionId);

  SetUpInSessionExtension();
  ash::SessionStateWaiter locked_waiter(session_manager::SessionState::LOCKED);
  ASSERT_TRUE(in_session_listener.WaitUntilSatisfied());
  in_session_listener.Reply(kInSessionLoginLockManagedGuestSession);
  ASSERT_TRUE(catcher.GetNextResult());
  locked_waiter.Wait();

  ash::SessionStateWaiter active_waiter(session_manager::SessionState::ACTIVE);
  ASSERT_TRUE(login_screen_listener.WaitUntilSatisfied());
  login_screen_listener.Reply(kUnlockManagedGuestSession);
  active_waiter.Wait();
}

IN_PROC_BROWSER_TEST_F(LoginApitest, UnlockManagedGuestSessionWrongPassword) {
  // Note: the password check will fail even if the correct password is used as
  // |FakeUserDataAuthClient::CheckKeyEx()| does not check the user session's
  // cipher blob.
  ash::FakeUserDataAuthClient::TestApi::Get()->set_enable_auth_check(true);
  SetUpDeviceLocalAccountPolicy();
  LogInWithPassword();

  SetTestCustomArg(kWrongPassword);
  SetUpTestListeners();
  LockScreen();
  RunTest(kUnlockManagedGuestSessionWrongPassword);
}

// This test checks that the case where the profile has been created (which
// sets the |kLoginExtensionApiCanLockManagedGuestSession| pref), but the
// session is not yet active.
IN_PROC_BROWSER_TEST_F(LoginApitest, UnlockManagedGuestSessionNotLocked) {
  SetUpDeviceLocalAccountPolicy();
  LogInWithPassword();

  SetUpTestListeners();
  // Manually setting |LOGGED_IN_NOT_ACTIVE| state here as it is difficult to
  // remain in this state during the login process.
  SetSessionState(session_manager::SessionState::LOGGED_IN_NOT_ACTIVE);
  RunTest(kUnlockManagedGuestSessionNotLocked);
}

IN_PROC_BROWSER_TEST_F(LoginApitest, ExternalLogoutRequestExternalLogout) {
  SetUpDeviceLocalAccountPolicy();
  LogInWithPassword();
  ClearTestListeners();

  ExtensionTestMessageListener in_session_listener(listener_message(),
                                                   ReplyBehavior::kWillReply);
  in_session_listener.set_extension_id(kInSessionExtensionId);

  SetUpInSessionExtension();

  ExtensionTestMessageListener login_screen_listener(listener_message(),
                                                     ReplyBehavior::kWillReply);
  login_screen_listener.set_extension_id(extension_id());

  LockScreen();

  extensions::ResultCatcher catcher;
  // Set up a `login.onRequestExternalLogout` listener on the in-session
  // extension.
  ExtensionTestMessageListener in_session_message_listener(
      kOnRequestExternalLogoutInSessionMessage);
  in_session_message_listener.set_extension_id(kInSessionExtensionId);
  ASSERT_TRUE(in_session_listener.WaitUntilSatisfied());
  in_session_listener.Reply(kInSessionLoginOnRequestExternalLogout);
  // Confirm the in-session listener was set up.
  ASSERT_TRUE(in_session_message_listener.WaitUntilSatisfied());

  // Request external logout from the login screen extension.
  ASSERT_TRUE(login_screen_listener.WaitUntilSatisfied());
  login_screen_listener.Reply(kLoginRequestExternalLogout);
  // Request and listener trigger succeeded.
  ASSERT_TRUE(catcher.GetNextResult());
  ASSERT_TRUE(catcher.GetNextResult());
}

IN_PROC_BROWSER_TEST_F(LoginApitest, ExternalLogoutNotifyExternalLogoutDone) {
  SetUpDeviceLocalAccountPolicy();
  LogInWithPassword();
  ClearTestListeners();

  ExtensionTestMessageListener in_session_listener(listener_message(),
                                                   ReplyBehavior::kWillReply);
  in_session_listener.set_extension_id(kInSessionExtensionId);

  SetUpInSessionExtension();

  ExtensionTestMessageListener login_screen_listener(listener_message(),
                                                     ReplyBehavior::kWillReply);
  login_screen_listener.set_extension_id(extension_id());

  LockScreen();

  extensions::ResultCatcher catcher;
  // Set up a `login.onExternalLogoutDone` listener on the login screen
  // extension.
  ExtensionTestMessageListener login_screen_message_listener(
      kOnExternalLogoutDoneLoginScreenMessage);
  login_screen_message_listener.set_extension_id(extension_id());
  ASSERT_TRUE(login_screen_listener.WaitUntilSatisfied());
  login_screen_listener.Reply(kLoginOnExternalLogoutDone);
  // Confirm the login screen listener was set up.
  ASSERT_TRUE(login_screen_message_listener.WaitUntilSatisfied());

  // Notify the external logout is done from the in-session extension.
  ASSERT_TRUE(in_session_listener.WaitUntilSatisfied());
  in_session_listener.Reply(kInSessionLoginNotifyExternalLogoutDone);
  // Notify and listener trigger succeeded.
  ASSERT_TRUE(catcher.GetNextResult());
  ASSERT_TRUE(catcher.GetNextResult());
}

class LoginSharedSessionClipboardApitest : public LoginApitest {
 public:
  LoginSharedSessionClipboardApitest() {
    // `EndSharedSession()` closes all browser windows of the departing user.
    // Keep the browser process alive without windows, matching ChromeOS.
    set_exit_when_last_browser_closes(false);
  }

  LoginSharedSessionClipboardApitest(
      const LoginSharedSessionClipboardApitest&) = delete;
  LoginSharedSessionClipboardApitest& operator=(
      const LoginSharedSessionClipboardApitest&) = delete;
  ~LoginSharedSessionClipboardApitest() override = default;

 protected:
  void LaunchSharedSession(const std::string& password) {
    device_policy()
        ->payload()
        .mutable_device_restricted_managed_guest_session_enabled()
        ->set_enabled(true);
    SetUpDeviceLocalAccountPolicy();
    // Wait for the force-installed login screen extension so device policy has
    // propagated and `UserManager` knows about the public-account user. Use a
    // local `kWontReply` listener instead of `SetUpTestListeners()`, which
    // expects `RunTest()` to send a reply before teardown.
    ExtensionTestMessageListener listener(listener_message(),
                                          ReplyBehavior::kWontReply);
    listener.set_extension_id(extension_id());
    AddExtensionForForceInstallation(extension_id_,
                                     extension_update_manifest_path_);
    ASSERT_TRUE(listener.WaitUntilSatisfied());

    ash::SessionStateWaiter waiter(session_manager::SessionState::ACTIVE);
    ASSERT_EQ(
        std::nullopt,
        SharedSessionHandler::Get()->LaunchSharedManagedGuestSession(password));
    waiter.Wait();
  }

  void WriteClipboardText(std::string_view text) {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    writer.WriteText(base::UTF8ToUTF16(text));
  }

  std::string ReadClipboardText() {
    return base::UTF16ToUTF8(ui::clipboard_test_util::ReadText(
        ui::Clipboard::GetForCurrentThread(), ui::ClipboardBuffer::kCopyPaste,
        /*data_dst=*/nullptr));
  }

  void EndSharedSession() {
    base::test::TestFuture<std::optional<std::string>> future;
    SharedSessionHandler::Get()->EndSharedSession(
        future.GetCallback<const std::optional<std::string>&>());
    ASSERT_EQ(std::nullopt, future.Get());
  }

  void EnterSharedSession(const std::string& password) {
    base::test::TestFuture<std::optional<std::string>> future;
    SharedSessionHandler::Get()->EnterSharedSession(
        password, future.GetCallback<const std::optional<std::string>&>());
    ASSERT_EQ(std::nullopt, future.Get());
    ash::ScreenLockerTester().WaitForUnlock();
  }

  void UnlockSharedSession(const std::string& password) {
    base::test::TestFuture<std::optional<std::string>> future;
    SharedSessionHandler::Get()->UnlockSharedSession(
        password, future.GetCallback<const std::optional<std::string>&>());
    ASSERT_EQ(std::nullopt, future.Get());
    ash::ScreenLockerTester().WaitForUnlock();
  }
};

IN_PROC_BROWSER_TEST_F(LoginSharedSessionClipboardApitest,
                       EndSharedSessionWhileLockedClearsClipboard) {
  ASSERT_NO_FATAL_FAILURE(LaunchSharedSession("user1-password"));
  WriteClipboardText("user1-secret");
  ASSERT_EQ("user1-secret", ReadClipboardText());

  LockScreen();
  ASSERT_EQ("", ReadClipboardText());
  WriteClipboardText("lock-screen-text");
  ASSERT_EQ("lock-screen-text", ReadClipboardText());

  ASSERT_NO_FATAL_FAILURE(EndSharedSession());
  EXPECT_EQ("", ReadClipboardText());

  ASSERT_NO_FATAL_FAILURE(EnterSharedSession("user2-password"));
  EXPECT_EQ("", ReadClipboardText());
}

IN_PROC_BROWSER_TEST_F(LoginSharedSessionClipboardApitest,
                       EndSharedSessionWhileActiveClearsLateClipboardWrite) {
  ASSERT_NO_FATAL_FAILURE(LaunchSharedSession("user1-password"));
  WriteClipboardText("user1-initial-secret");
  ASSERT_EQ("user1-initial-secret", ReadClipboardText());

  // Defer locking to simulate an async `RequestLockScreen()` round-trip so we
  // can write to the active clipboard before `LockScreen` detaches it.
  bool lock_requested = false;
  ash::FakeSessionManagerClient* fake_session_manager_client =
      ash::FakeSessionManagerClient::Get();
  base::ScopedClosureRunner reset_lock_callback(
      base::BindLambdaForTesting([fake_session_manager_client] {
        fake_session_manager_client->set_on_request_lock_screen_callback(
            base::NullCallback());
      }));
  fake_session_manager_client->set_on_request_lock_screen_callback(
      base::BindLambdaForTesting([&] { lock_requested = true; }));

  base::test::TestFuture<std::optional<std::string>> end_future;
  SharedSessionHandler::Get()->EndSharedSession(
      end_future.GetCallback<const std::optional<std::string>&>());
  reset_lock_callback.RunAndReset();

  ASSERT_TRUE(lock_requested);
  ASSERT_EQ(session_manager::SessionState::ACTIVE,
            session_manager::SessionManager::Get()->session_state());
  EXPECT_FALSE(end_future.IsReady());
  EXPECT_EQ("user1-initial-secret", ReadClipboardText());

  // A write landing before `LockScreen` detaches the session clipboard must be
  // cleared once locking finishes and cleanup runs.
  WriteClipboardText("user1-late-secret");
  ASSERT_EQ("user1-late-secret", ReadClipboardText());

  LockScreen();
  ASSERT_EQ(std::nullopt, end_future.Get());
  EXPECT_EQ("", ReadClipboardText());

  ASSERT_NO_FATAL_FAILURE(EnterSharedSession("user2-password"));
  EXPECT_EQ("", ReadClipboardText());
}

IN_PROC_BROWSER_TEST_F(LoginSharedSessionClipboardApitest,
                       UnlockSharedSessionPreservesClipboard) {
  ASSERT_NO_FATAL_FAILURE(LaunchSharedSession("user1-password"));
  WriteClipboardText("user1-secret");
  ASSERT_EQ("user1-secret", ReadClipboardText());

  LockScreen();
  ASSERT_EQ("", ReadClipboardText());

  ASSERT_NO_FATAL_FAILURE(UnlockSharedSession("user1-password"));
  EXPECT_EQ("user1-secret", ReadClipboardText());
}

class LoginApitestWithEnterpriseUser : public LoginApitest {
 public:
  LoginApitestWithEnterpriseUser() = default;

  LoginApitestWithEnterpriseUser(const LoginApitestWithEnterpriseUser&) =
      delete;

  LoginApitestWithEnterpriseUser& operator=(
      const LoginApitestWithEnterpriseUser&) = delete;

  ~LoginApitestWithEnterpriseUser() override = default;

  void LoginUser() { logged_in_user_mixin_.LogInUser(); }

  void SetUpInSessionExtension() override {
    AccountId account_id = logged_in_user_mixin_.GetAccountId();
    SetUpSessionExtensionUserPolicyBuilder();
    enterprise_management::PolicyData& policy_data =
        user_policy_builder_->policy_data();
    policy_data.set_policy_type(policy::dm_protocol::GetChromeUserPolicyType());
    policy_data.set_username(account_id.GetUserEmail());
    policy_data.set_gaia_id(account_id.GetGaiaId().ToString());
    user_policy_builder_->Build();

    auto registry_observer =
        GetTestExtensionRegistryObserver(kInSessionExtensionId);

    logged_in_user_mixin_.GetEmbeddedPolicyTestServerMixin()->UpdateUserPolicy(
        user_policy_builder_->payload(), account_id.GetUserEmail());
    session_manager_client()->set_user_policy(
        cryptohome::CreateAccountIdentifierFromAccountId(account_id),
        login_manager::POLICY_DOMAIN_CHROME, user_policy_builder_->GetBlob());
    RefreshPolicies();

    registry_observer->WaitForExtensionReady();
  }

 private:
  // Use a different test server as |LoginApitest| uses the one from
  // |embedded_test_server()|.
  net::EmbeddedTestServer test_server_;
  ash::LoggedInUserMixin logged_in_user_mixin_{
      &mixin_host_, /*test_base=*/this, embedded_test_server(),
      ash::LoggedInUserMixin::LogInType::kManaged};
};

IN_PROC_BROWSER_TEST_F(LoginApitestWithEnterpriseUser,
                       LaunchManagedGuestSessionAlreadyExistsActiveSession) {
  LoginUser();
  LockScreen();
  SetUpLoginScreenExtensionAndRunTest(
      kLaunchManagedGuestSessionAlreadyExistsActiveSession);
}

// TODO(b/214555030): Re-add
// LoginUnlockManagedGuestSessionNotManagedGuestSession API test with the
// correct error message when crrev.com/c/3284871 is landed.

}  // namespace chromeos
