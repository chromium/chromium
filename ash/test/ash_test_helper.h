// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_TEST_ASH_TEST_HELPER_H_
#define ASH_TEST_ASH_TEST_HELPER_H_

#include <stdint.h>

#include <concepts>
#include <memory>
#include <optional>
#include <vector>

#include "ash/shell_delegate.h"
#include "ash/test/login_info.h"
#include "base/check_deref.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/types/pass_key.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "ui/aura/test/aura_test_helper.h"

class AccountId;
class BrowserWithTestWindowTest;
class PrefService;

namespace aura {
class Window;
}  // namespace aura

namespace base {
class SystemMonitor;
namespace test {
class ScopedCommandLine;
}  // namespace test
}  // namespace base

namespace display {
class Display;
}  // namespace display

namespace session_manager {
class SessionManager;
}  // namespace session_manager

namespace ui {
class ContextFactory;
}  // namespace ui

namespace views {
class TestViewsDelegate;
}  // namespace views

namespace ash {

class AmbientAshTestHelper;
class AppListTestHelper;
class AshTestBase;
class FakeDlcserviceClient;
class FakeFaviconServiceProvider;
class FakeFwupdDownloadClient;
class FakeSyncServiceProvider;
class SavedDeskTestHelper;
class TestKeyboardControllerObserver;
class TestNewWindowDelegate;
class TestPrefServiceProvider;
class TestSessionControllerClient;
class TestSystemTrayClient;
class TestWallpaperControllerClient;

namespace bluetooth_config {
class ScopedBluetoothConfigTestHelper;
}  // namespace bluetooth_config

namespace floating_workspace {
class FloatingWorkspaceServiceTest;
}  // namespace floating_workspace

namespace hotspot_config {
class CrosHotspotConfigTestHelper;
}  // namespace hotspot_config

namespace input_method {
class MockInputMethodManagerImpl;
}  // namespace input_method

namespace quick_pair {
class QuickPairBrowserDelegate;
}  // namespace quick_pair

namespace system {
class ScopedFakeStatisticsProvider;
}  // namespace system

// A helper class that does common initialization required for Ash. Creates a
// root window and an ash::Shell instance with a test delegate.
class AshTestHelper {
 public:
  // Parameters for `SetUp()`. This is an aggregate, so designated initializers
  // can be used, e.g.:
  //   SetUp({.users = InitParams::DefaultUsers(), .local_state = ...});
  struct InitParams {
    // Returns the users to log in by default, i.e., a single regular user
    // with an AccountId with a GaiaId. See `users` below.
    static std::vector<LoginInfo> DefaultUsers();

    // Users to be registered to UserManager and logged in during `SetUp()`.
    // All the users are registered to UserManager, i.e., they are existing
    // users. Then, users with `LoginInfo::initial_login == true` are logged in
    // by `LogIn()` sequentially in the order they appear in `users` (i.e., the
    // first such user becomes the primary user), and the last such user
    // becomes the active session at the end of `SetUp()`. The other users can
    // be logged in by `LogIn()` later.
    // `LoginInfo::account_id` must be specified. For regular and child users,
    // the AccountId must have a GaiaId.
    // Empty by default, i.e. no user session is started during `SetUp()`.
    // Use `DefaultUsers()` to log in a single default user. When adding
    // multiple users, explicitly specifying a distinct `LoginInfo::account_id`
    // for each user is required, as multiple users cannot share the same
    // `AccountId`.
    // See also `use_legacy_login`.
    std::vector<LoginInfo> users;

    // Deprecated. If true, `users` are not registered to UserManager, and the
    // users with `LoginInfo::initial_login == true` are logged in only to
    // ash's SessionController via `SimulateUserLogin()`, i.e., the behavior
    // before `LogIn()` was introduced. This is only for backward
    // compatibility of the existing tests, which do not work with `LogIn()`
    // yet.
    // TODO(crbug.com/473653626): Remove this after migrating all the tests.
    bool use_legacy_login = false;

    // True if the signin pref services should be created.
    bool create_signin_pref_service = true;

    // If this is not set, a TestShellDelegate will be used automatically.
    std::unique_ptr<ShellDelegate> delegate;

    // LocalState to be used. Must not be nullptr, and must outlive this
    // instance. Typically, tests under //chrome should use the one of
    // TestingBrowserProcess, and tests under //ash (e.g. via AshTestBase) or
    // //components need to create and own it.
    raw_ptr<PrefService> local_state = nullptr;

    // ContextFactory for the compositor. If null, a default one is created.
    raw_ptr<ui::ContextFactory> context_factory = nullptr;

    // Passed to `UserSessionTestEnvironment` created during `SetUp()`, e.g. to
    // integrate with ProfileManager. Must not be set if
    // `UserSessionTestEnvironment` is not created by `AshTestHelper`, i.e.,
    // when UserManager or SessionManager is already initialized before
    // `SetUp()`.
    std::unique_ptr<ash::test::UserSessionTestEnvironment::Delegate>
        user_session_test_environment_delegate;

    // True if a fake global `CrasAudioHandler` should be created.
    bool create_global_cras_audio_handler = true;

    // True if a global `QuickPairMediator` should be created.
    bool create_quick_pair_mediator = true;

    // True to auto create prefs services.
    bool auto_create_prefs_services = true;

    // Whether or not to destroy the screen in the destructor.
    bool destroy_screen = true;

    // True if a default pinned app shortcut should be added to the Shelf.
    bool add_default_shelf_icon = true;

    // Callback invoked during TearDown() after Ash subsystems are torn down
    // (Phase 3) and before low-level environment teardown (Phase 4).
    // Test harnesses can use this to tear down higher-level dependencies
    // at the same lifecycle point as in production
    // (BrowserProcessImpl::StartTearDown() before PostDestroyThreads()).
    base::OnceClosure post_subsystems_teardown_callback;
  };

  // Instantiates/destroys an AshTestHelper. This can happen in a
  // single-threaded phase without a backing task environment or ViewsDelegate,
  // and must not create those lest the caller wish to do so.
  AshTestHelper();

  AshTestHelper(const AshTestHelper&) = delete;
  AshTestHelper& operator=(const AshTestHelper&) = delete;

  ~AshTestHelper();

  aura::Window* GetContext();
  aura::WindowTreeHost* GetHost();

  // Tears down everything but the Screen instance, which some tests access
  // after this point.
  void TearDown();

  // Creates the ash::Shell and performs associated initialization according
  // to |init_params|.  When this function returns it guarantees a task
  // environment and ViewsDelegate will exist, the shell will be started, and a
  // window will be showing.
  void SetUp(InitParams init_params);

  display::Display GetSecondaryDisplay() const;

  // Logs in the user specified by `account_id`, which must be registered to
  // UserManager in advance, e.g. via `InitParams::users` with
  // `LoginInfo::initial_login == false`, or
  // `user_session_test_environment().Add*User()`. The user is logged in as an
  // existing user, i.e., not a new user.
  // As in production, users can be registered only before the first login, so
  // secondary users also need to be registered before the primary user logs
  // in.
  // This logs in the user to UserManager / SessionManager via
  // `UserSessionTestEnvironment::LogIn()`, then to ash's SessionController
  // via `TestSessionControllerClient::AddUserSession()`, and activates the
  // user's session.
  // As in production, a guest user is created on login, i.e.,
  // `user_manager::GuestAccountId()` must be passed without registration.
  // As in production, logging out is not supported, so
  // `AshTestBase::ClearLogin()` cannot be used after this.
  // `UserSessionTestEnvironment` must be created by `AshTestHelper`.
  void LogIn(const AccountId& account_id);

  // Adds a new user from `login_info`, then logs in the user as a new user,
  // i.e., the first login of the user. `login_info.account_id` must be
  // specified, and must not be registered to UserManager yet. For regular and
  // child users, it must have a GaiaId. `login_info.initial_login` is not
  // used. As users can be added to UserManager only before the first login,
  // this works only when there is no user session, both in SessionManager and
  // in ash's SessionController (e.g. logged in via `SimulateUserLogin()`).
  // CHECKed.
  // As in production, logging out is not supported, so
  // `AshTestBase::ClearLogin()` cannot be used after this.
  // `UserSessionTestEnvironment` must be created by `AshTestHelper`.
  void AddNewUserThenLogIn(const LoginInfo& login_info);

  // Returns true if a user has been logged in via `LogIn()` or
  // `AddNewUserThenLogIn()`.
  bool IsLoggedInViaLogIn() const { return logged_in_via_log_in_; }

  // Simulates a user sign-in. It creates and adds a new session based on the
  // information provided in `login_info`, switches the active user, then may
  // enter to the active session state if `activate_session` is true. It returns
  // AccountId for the new session. Please see
  // `TestSessionControllerClient::AddUserSession` for more details.
  // Note that this logs in the user only to ash's SessionController, but not
  // to UserManager / SessionManager.
  // Deprecated: use `LogIn()` or `AddNewUserThenLogIn()` instead.
  AccountId SimulateUserLogin(const LoginInfo& login_info,
                              bool activate_session = true);

  // Similar to `SimulateUserLogin()`, but the user is logged in as a new user.
  // Deprecated: use `AddNewUserThenLogIn()` instead.
  AccountId SimulateNewUserFirstLogin(const LoginInfo& login_info,
                                      bool activate_session = true);

  // Stabilizes the variable UI components (such as the battery view).
  void StabilizeUIForPixelTest();

  TestSystemTrayClient* system_tray_client() {
    return system_tray_client_.get();
  }
  TestPrefServiceProvider* prefs_provider() { return prefs_provider_.get(); }

  AppListTestHelper* app_list_test_helper() {
    return app_list_test_helper_.get();
  }

  TestKeyboardControllerObserver* test_keyboard_controller_observer() {
    return test_keyboard_controller_observer_.get();
  }

  AmbientAshTestHelper* ambient_ash_test_helper() {
    return ambient_ash_test_helper_.get();
  }

  bluetooth_config::ScopedBluetoothConfigTestHelper*
  bluetooth_config_test_helper() {
    return scoped_bluetooth_config_test_helper_.get();
  }

  SavedDeskTestHelper* saved_desk_test_helper() {
    return saved_desk_test_helper_.get();
  }

  FakeSyncServiceProvider* sync_service_provider() {
    return sync_service_provider_.get();
  }

  // Returns null if the test installed its own InputMethodManager before
  // SetUp().
  input_method::MockInputMethodManagerImpl* input_method_manager();

  hotspot_config::CrosHotspotConfigTestHelper*
  cros_hotspot_config_test_helper() {
    return cros_hotspot_config_test_helper_.get();
  }

  FakeDlcserviceClient* dlc_service_client() {
    return dlc_service_client_.get();
  }

  ash::test::UserSessionTestEnvironment& user_session_test_environment() {
    return CHECK_DEREF(user_session_test_environment_.get());
  }

  template <typename T>
    requires std::same_as<T, ::BrowserWithTestWindowTest> ||
             std::same_as<T, AshTestBase> ||
             std::same_as<T, floating_workspace::FloatingWorkspaceServiceTest>
  TestSessionControllerClient* test_session_controller_client(
      base::PassKey<T>) {
    return session_controller_client_.get();
  }

 private:
  // Scoping objects to manage init/teardown of services.
  class BluezDBusManagerInitializer;
  class FlossDBusManagerInitializer;
  class PowerPolicyControllerInitializer;
  class ScopedInputMethodManagerHolder;

  // Registers the user specified by `login_info` to UserManager via
  // `user_session_test_environment_`. `login_info.account_id` must be set.
  void RegisterUser(const LoginInfo& login_info);

  // Implementation of `LogIn()` and `AddNewUserThenLogIn()`. `new_user`
  // indicates whether the user is logged in as a new user.
  // `given_login_info` is the information of the user given via
  // `InitParams::users` or `AddNewUserThenLogIn()`, or nullptr if not
  // available.
  void LogInInternal(const AccountId& account_id,
                     bool new_user,
                     const LoginInfo* given_login_info);

  // Logs in to ash's SessionController. Implementation of
  // `SimulateUserLogin()` and `SimulateNewUserFirstLogin()`.
  AccountId LogInAsh(const LoginInfo& login_info,
                     bool activate_session,
                     bool is_new_profile);

  // Returns `LoginInfo` given via `InitParams::users` for `account_id`, or
  // nullptr if not found.
  const LoginInfo* FindLoginInfo(const AccountId& account_id) const;

  // Provides `aura::Env`, `ui::ContextFactory` and `wm::WMState`. As in
  // production, they are created before `Shell` (in `SetUp()`) and destroyed
  // after it (in `TearDown()`).
  std::optional<aura::test::AuraTestHelper> aura_test_helper_;

  // Must be constructed so that `base::SystemMonitor::Get()` returns a valid
  // instance.
  std::unique_ptr<base::SystemMonitor> system_monitor_;

  std::unique_ptr<base::test::ScopedCommandLine> command_line_;
  std::unique_ptr<system::ScopedFakeStatisticsProvider> statistics_provider_;

  // Set up both UserManager and SessionManager. If UserManager already exists
  // but SessionManager does not yet, user_session_test_environment_ is not used
  // but session_manager_ is. This is for the workaround during the migration,
  // and user_session_test_environment_ should be always used after the
  // completion.
  std::unique_ptr<ash::test::UserSessionTestEnvironment>
      user_session_test_environment_;
  // TODO(crbug.com/278643115): Remove this after migration.
  std::unique_ptr<session_manager::SessionManager> session_manager_;

  std::unique_ptr<TestPrefServiceProvider> prefs_provider_;
  std::unique_ptr<TestSystemTrayClient> system_tray_client_;
  std::unique_ptr<AppListTestHelper> app_list_test_helper_;
  std::unique_ptr<BluezDBusManagerInitializer> bluez_dbus_manager_initializer_;
  std::unique_ptr<FlossDBusManagerInitializer> floss_dbus_manager_initializer_;
  std::unique_ptr<PowerPolicyControllerInitializer>
      power_policy_controller_initializer_;
  std::unique_ptr<TestNewWindowDelegate> new_window_delegate_;
  std::unique_ptr<views::TestViewsDelegate> test_views_delegate_;
  std::unique_ptr<FakeDlcserviceClient> dlc_service_client_;
  std::unique_ptr<TestSessionControllerClient> session_controller_client_;
  std::unique_ptr<TestKeyboardControllerObserver>
      test_keyboard_controller_observer_;
  std::unique_ptr<AmbientAshTestHelper> ambient_ash_test_helper_;
  std::unique_ptr<TestWallpaperControllerClient> wallpaper_controller_client_;
  std::unique_ptr<FakeFaviconServiceProvider> favicon_service_provider_;
  std::unique_ptr<FakeSyncServiceProvider> sync_service_provider_;
  std::unique_ptr<SavedDeskTestHelper> saved_desk_test_helper_;
  std::unique_ptr<FakeFwupdDownloadClient> fwupd_download_client_;
  std::unique_ptr<quick_pair::QuickPairBrowserDelegate>
      quick_pair_browser_delegate_;
  std::unique_ptr<hotspot_config::CrosHotspotConfigTestHelper>
      cros_hotspot_config_test_helper_;
  std::unique_ptr<bluetooth_config::ScopedBluetoothConfigTestHelper>
      scoped_bluetooth_config_test_helper_;

  // Owns the global InputMethodManager, but only if SetUp() installed it.
  // Empty if the test installed its own instance before SetUp().
  std::unique_ptr<ScopedInputMethodManagerHolder> scoped_input_method_manager_;

  // True if a fake global `CrasAudioHandler` should be created.
  bool create_global_cras_audio_handler_ = true;
  // True if a fake `QuickPairMediator` should be created.
  bool create_quick_pair_mediator_ = true;
  // True if a screen instance should be destroyed.
  bool destroy_screen_ = true;

  base::OnceClosure post_subsystems_teardown_callback_;

  // Users given via `InitParams::users`. `LoginInfo::account_id` is always
  // set. Empty if `InitParams::use_legacy_login` is true.
  std::vector<LoginInfo> users_;

  // True if a user has been logged in via `LogIn()`.
  bool logged_in_via_log_in_ = false;

  bool is_set_up_ = false;
};

}  // namespace ash

#endif  // ASH_TEST_ASH_TEST_HELPER_H_
